#include "swipe.hpp"
#include "settings.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/managers/input/UnifiedWorkspaceSwipeGesture.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/state/workspace/Resolver.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    namespace {

        State::Workspace::STarget targetFor(WorkspaceNumber id, const PHLMONITOR& monitor) {
            return State::Workspace::resolver()->getWorkspaceTargetFromString(std::to_string(id), monitor);
        }

        PHLWORKSPACE existing(std::optional<WorkspaceNumber> id, const PHLMONITOR& monitor) {
            if (!id)
                return nullptr;
            const auto target = targetFor(*id, monitor);
            return target.valid() ? State::Workspace::state()->find(target) : nullptr;
        }

        Occupancy occupancyOf(const PHLMONITOR& monitor) {
            Occupancy occupancy;
            for (const auto& ws : State::Workspace::state()->workspaces()) {
                if (ws->m_monitor != monitor || ws->type() == Workspace::eWorkspaceType::SPECIAL)
                    continue;
                if (const auto ID = ws->numberedID())
                    occupancy.existing.push_back(*ID);
            }
            if (const auto ACTIVE = monitor->m_activeWorkspace)
                occupancy.originHasWindows = ACTIVE->getWindowCount() > 0;
            return occupancy;
        }

    }

    CPlaneSwipeGesture::CPlaneSwipeGesture(Axis axis) : m_axis(axis) {}

    CPlaneSwipeGesture::~CPlaneSwipeGesture() {
        cancel();
    }

    bool CPlaneSwipeGesture::isDirectionSensitive() {
        return true;
    }

    Vector2D CPlaneSwipeGesture::along(double distance) const {
        return m_axis == Axis::Horizontal ? Vector2D{distance, 0.0} : Vector2D{0.0, distance};
    }

    double CPlaneSwipeGesture::span() const {
        static auto PGAP    = CConfigValue<Config::INTEGER>("general:gaps_workspaces");
        const auto  MONITOR = m_monitor.lock();
        if (!MONITOR)
            return 0;
        return (m_axis == Axis::Horizontal ? MONITOR->m_size.x : MONITOR->m_size.y) + *PGAP;
    }

    bool CPlaneSwipeGesture::originStillValid() const {
        const auto MONITOR = m_monitor.lock();
        return m_active && MONITOR && MONITOR->m_enabled && m_origin && m_origin->m_monitor == MONITOR && MONITOR->m_activeWorkspace == m_origin;
    }

    void CPlaneSwipeGesture::take(const PHLWORKSPACE& workspace) {
        if (!workspace)
            return;
        const bool KNOWN = std::ranges::any_of(m_participants, [&](const auto& p) { return p.workspace == workspace; });
        if (!KNOWN)
            m_participants.push_back({.workspace = workspace, .wasForced = workspace->m_forceRendering});
        workspace->m_forceRendering = true;
    }

    void CPlaneSwipeGesture::letGo(const PHLWORKSPACE& workspace, bool resetOffset) {
        const auto IT = std::ranges::find_if(m_participants, [&](const auto& p) { return p.workspace == workspace; });
        if (IT == m_participants.end())
            return;
        if (resetOffset)
            workspace->m_renderOffset->setValueAndWarp(Vector2D{});
        workspace->m_forceRendering = IT->wasForced;
        m_participants.erase(IT);
    }

    void CPlaneSwipeGesture::letGoAll() {
        for (const auto& p : m_participants) {
            if (const auto WORKSPACE = p.workspace.lock())
                WORKSPACE->m_forceRendering = p.wasForced;
        }
        m_participants.clear();
    }

    void CPlaneSwipeGesture::reset() {
        m_active = false;
        m_origin.reset();
        m_monitor.reset();
        m_previousId.reset();
        m_nextId.reset();
        m_delta            = 0;
        m_initialDirection = 0;
        m_averageSpeed     = 0;
        m_speedSamples     = 0;
    }

    void CPlaneSwipeGesture::cancel() {
        if (!m_active)
            return;
        for (const auto& p : m_participants) {
            const auto WORKSPACE = p.workspace.lock();
            if (!WORKSPACE)
                continue;
            if (WORKSPACE == m_origin || !WORKSPACE->visible())
                WORKSPACE->m_renderOffset->setValueAndWarp(Vector2D{});
            WORKSPACE->m_forceRendering = p.wasForced;
        }
        m_participants.clear();
        if (const auto MONITOR = m_monitor.lock())
            g_pHyprRenderer->damageMonitor(MONITOR);
        reset();
    }

    void CPlaneSwipeGesture::begin(const STrackpadGestureBegin& e) {
        cancel();
        ITrackpadGesture::begin(e);

        if (g_pSessionLockManager->isSessionLocked() || g_pUnifiedWorkspaceSwipe->isGestureInProgress())
            return;

        const auto MONITOR = Desktop::focusState()->monitor();
        if (!MONITOR || !MONITOR->m_enabled || !MONITOR->m_activeWorkspace)
            return;

        const auto ORIGIN = MONITOR->m_activeWorkspace;
        const auto ID     = ORIGIN->numberedID();
        if (!ID)
            return; // special or named workspaces are not on the plane

        const auto& SETTINGS  = settings();
        const auto  OCCUPANCY = occupancyOf(MONITOR);
        m_previousId          = travel(*ID, m_axis, -1, OCCUPANCY, false, SETTINGS.scheme, SETTINGS.bounds);
        m_nextId              = travel(*ID, m_axis, +1, OCCUPANCY, false, SETTINGS.scheme, SETTINGS.bounds);
        if (!m_previousId && !m_nextId)
            return;

        m_active  = true;
        m_origin  = ORIGIN;
        m_monitor = MONITOR;
    }

    void CPlaneSwipeGesture::update(const STrackpadGestureUpdate& e) {
        if (!m_active)
            return;
        if (!originStillValid()) {
            cancel();
            return;
        }

        static auto PINVERT         = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_invert");
        static auto PDISTANCE       = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_distance");
        static auto PDIRLOCK        = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_direction_lock");
        static auto PDIRLOCKTHRESHO = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_direction_lock_threshold");

        const double DISTANCE = std::max<int64_t>(*PDISTANCE, 1);
        const double STEP     = distance(e);
        const double PREVIOUS = m_delta;

        m_delta = std::clamp(m_delta + (*PINVERT ? -STEP : STEP), -DISTANCE, DISTANCE);

        // The edge of the plane: nothing to pull in from that side.
        if ((m_delta < 0 && !m_previousId) || (m_delta > 0 && !m_nextId))
            m_delta = 0;

        if (*PDIRLOCK) {
            if (m_initialDirection != 0 && m_initialDirection != (m_delta < 0 ? -1 : 1))
                m_delta = 0;
            else if (m_initialDirection == 0 && std::abs(m_delta) > *PDIRLOCKTHRESHO)
                m_initialDirection = m_delta < 0 ? -1 : 1;
        }

        m_averageSpeed = (m_averageSpeed * m_speedSamples + std::abs(m_delta - PREVIOUS)) / (m_speedSamples + 1);
        m_speedSamples++;

        const auto MONITOR = m_monitor.lock();
        const auto SPAN    = span();
        const auto TOWARD  = m_delta < 0 ? m_previousId : m_nextId;
        const auto AWAY    = m_delta < 0 ? m_nextId : m_previousId;

        // Only the neighbour on the side being pulled in stays on screen.
        if (const auto OTHER = existing(AWAY, MONITOR); OTHER && OTHER != m_origin)
            letGo(OTHER, true);

        take(m_origin);
        const auto ORIGIN_OFFSET = along(-m_delta / DISTANCE * SPAN);
        m_origin->m_renderOffset->setValueAndWarp(ORIGIN_OFFSET);
        m_origin->updateWindowDecos();

        if (m_delta != 0) {
            if (const auto NEIGHBOR = existing(TOWARD, MONITOR); NEIGHBOR && NEIGHBOR != m_origin) {
                take(NEIGHBOR);
                NEIGHBOR->m_alpha->setValueAndWarp(1.F);
                NEIGHBOR->m_renderOffset->setValueAndWarp(ORIGIN_OFFSET + along(m_delta < 0 ? -SPAN : SPAN));
                NEIGHBOR->updateWindowDecos();
            }
        }

        g_pHyprRenderer->damageMonitor(MONITOR);
    }

    void CPlaneSwipeGesture::end(const STrackpadGestureEnd& e) {
        if (!m_active)
            return;
        if (!originStillValid()) {
            cancel();
            return;
        }

        static auto PDISTANCE    = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_distance");
        static auto PCANCELRATIO = CConfigValue<Config::FLOAT>("gestures:workspace_swipe_cancel_ratio");
        static auto PFORCESPEED  = CConfigValue<Config::INTEGER>("gestures:workspace_swipe_min_speed_to_force");

        const double DISTANCE      = std::max<int64_t>(*PDISTANCE, 1);
        const auto   MONITOR       = m_monitor.lock();
        const auto   ORIGIN        = m_origin;
        const auto   SPAN          = span();
        const auto   TOWARD_ID     = m_delta < 0 ? m_previousId : m_nextId;
        auto         neighbor      = existing(TOWARD_ID, MONITOR);
        const auto   ORIGIN_OFFSET = ORIGIN->m_renderOffset->value();
        const auto   SIDE          = along(m_delta < 0 ? -SPAN : SPAN);

        const bool   FAST_ENOUGH = *PFORCESPEED != 0 && m_averageSpeed >= *PFORCESPEED;
        const bool   FAR_ENOUGH  = std::abs(m_delta) >= DISTANCE * *PCANCELRATIO;
        const bool   COMMIT      = TOWARD_ID && std::abs(m_delta) >= 2 && (FAR_ENOUGH || FAST_ENOUGH);

        if (!COMMIT) {
            // Spring back: the origin returns to rest, the neighbour slides out.
            if (neighbor && neighbor != ORIGIN)
                *neighbor->m_renderOffset = SIDE;
            *ORIGIN->m_renderOffset = Vector2D{};
            g_pHyprRenderer->damageMonitor(MONITOR);
            letGoAll();
            reset();
            return;
        }

        const auto NEIGHBOR_OFFSET = neighbor ? neighbor->m_renderOffset->value() : ORIGIN_OFFSET + SIDE;

        if (!neighbor) {
            neighbor = State::Workspace::state()->create(targetFor(*TOWARD_ID, MONITOR), MONITOR);
            if (!neighbor || !originStillValid()) {
                cancel();
                return;
            }
        }

        MONITOR->changeWorkspace(neighbor);
        neighbor->ready();
        if (MONITOR->m_activeWorkspace != neighbor) {
            cancel();
            return;
        }

        // changeWorkspace started its own slide along the global animation
        // style. Replace it: continue from where the fingers left both
        // workspaces, along this gesture's axis.
        neighbor->m_renderOffset->setValue(NEIGHBOR_OFFSET);
        *neighbor->m_renderOffset = Vector2D{};
        neighbor->m_alpha->setValueAndWarp(1.F);

        ORIGIN->m_renderOffset->setValue(ORIGIN_OFFSET);
        *ORIGIN->m_renderOffset = Vector2D{} - SIDE;
        ORIGIN->m_alpha->setValueAndWarp(1.F);

        g_pInputManager->unconstrainMouse();
        g_pHyprRenderer->damageMonitor(MONITOR);

        letGoAll();
        reset();
        g_pInputManager->refocus();
    }

}
