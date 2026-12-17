#include "swipe.hpp"
#include "kick.hpp"
#include "glow.hpp"
#include "hint.hpp"
#include "overview.hpp"
#include "settings.hpp"
#include "slide.hpp"
#include "workspaces.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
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

    CPlaneSwipeGesture::CPlaneSwipeGesture(Axis axis) : m_axis(axis) {}

    CPlaneSwipeGesture::~CPlaneSwipeGesture() {
        cancel();
    }

    bool CPlaneSwipeGesture::isDirectionSensitive() {
        return true;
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
        if (m_glowing)
            glow::release();
        m_glowing = false;
        hint::release();
        m_active  = false;
        m_origin.reset();
        m_monitor.reset();
        m_previousId.reset();
        m_nextId.reset();
        m_previousMonitor.reset();
        m_nextMonitor.reset();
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

        if (g_pSessionLockManager->isSessionLocked() || g_pUnifiedWorkspaceSwipe->isGestureInProgress() || overview::isOpen())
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

        // Past the edge of the plane (not just a growth limit) may lie another
        // monitor, as the external one above the laptop.
        if (!neighbor(*ID, m_axis, -1, SETTINGS.scheme, SETTINGS.bounds))
            m_previousMonitor = monitorBeyond(MONITOR, m_axis, -1);
        if (!neighbor(*ID, m_axis, +1, SETTINGS.scheme, SETTINGS.bounds))
            m_nextMonitor = monitorBeyond(MONITOR, m_axis, +1);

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
        static auto PCANCELRATIO    = CConfigValue<Config::FLOAT>("gestures:workspace_swipe_cancel_ratio");

        const double DISTANCE = std::max<int64_t>(*PDISTANCE, 1);
        const double STEP     = distance(e);
        const double PREVIOUS = m_delta;

        // Toward a neighbour the fingers can pull it fully in, no further.
        // Toward a dead end they may keep pulling: the rubber band slows the
        // workspace down instead of a hard stop.
        const double LEFT_LIMIT  = m_previousId ? DISTANCE : DISTANCE * 4;
        const double RIGHT_LIMIT = m_nextId ? DISTANCE : DISTANCE * 4;
        m_delta                  = std::clamp(m_delta + (*PINVERT ? -STEP : STEP), -LEFT_LIMIT, RIGHT_LIMIT);

        if (*PDIRLOCK) {
            if (m_initialDirection != 0 && m_initialDirection != (m_delta < 0 ? -1 : 1))
                m_delta = 0;
            else if (m_initialDirection == 0 && std::abs(m_delta) > *PDIRLOCKTHRESHO)
                m_initialDirection = m_delta < 0 ? -1 : 1;
        }

        // The edge of the plane: nothing to pull in from that side. The
        // workspace gives a little, like rubber, and springs back on release;
        // the edge glows (if enabled) as hard as the fingers pull.
        const bool DEAD_END = (m_delta < 0 && !m_previousId) || (m_delta > 0 && !m_nextId);
        if (DEAD_END) {
            glow::hold(m_monitor.lock(), edgeOf(m_axis, m_delta < 0 ? -1 : +1), float(std::abs(m_delta) / (DISTANCE * 0.5)));
            m_glowing = true;
        } else if (m_glowing) {
            glow::release();
            m_glowing = false;
        }
        const double SHOWN = DEAD_END ? rubberBand(m_delta, DISTANCE) : m_delta;

        // Pulling off the plane toward another monitor: say where letting go
        // will take you, and when it would.
        const auto BEYOND = DEAD_END ? (m_delta < 0 ? m_previousMonitor : m_nextMonitor).lock() : nullptr;
        if (BEYOND) {
            const double THRESHOLD = std::max(DISTANCE * *PCANCELRATIO, 1.0);
            hint::show(m_monitor.lock(), edgeOf(m_axis, m_delta < 0 ? -1 : +1), std::abs(SHOWN) / DISTANCE, std::abs(m_delta) / THRESHOLD);
        } else
            hint::release();

        m_averageSpeed = (m_averageSpeed * m_speedSamples + std::abs(m_delta - PREVIOUS)) / (m_speedSamples + 1);
        m_speedSamples++;

        const auto MONITOR = m_monitor.lock();
        const auto TOWARD  = SHOWN < 0 ? m_previousId : m_nextId;
        const auto AWAY    = SHOWN < 0 ? m_nextId : m_previousId;

        // Only the neighbour on the side being pulled in stays on screen.
        if (const auto OTHER = findWorkspace(AWAY, MONITOR); OTHER && OTHER != m_origin)
            letGo(OTHER, true);

        take(m_origin);
        // Fingers moved by m_delta out of DISTANCE: the origin moves by that
        // share of a screen away from the neighbour coming in.
        const auto ORIGIN_OFFSET = sideOf(MONITOR, m_axis, +1) * (-SHOWN / DISTANCE);
        m_origin->m_renderOffset->setValueAndWarp(ORIGIN_OFFSET);
        m_origin->updateWindowDecos();

        if (SHOWN != 0 && !DEAD_END) {
            if (const auto NEIGHBOR = findWorkspace(TOWARD, MONITOR); NEIGHBOR && NEIGHBOR != m_origin) {
                take(NEIGHBOR);
                NEIGHBOR->m_alpha->setValueAndWarp(1.F);
                NEIGHBOR->m_renderOffset->setValueAndWarp(ORIGIN_OFFSET + sideOf(MONITOR, m_axis, SHOWN < 0 ? -1 : +1));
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
        const auto   TOWARD_ID     = m_delta < 0 ? m_previousId : m_nextId;
        auto         neighbor      = findWorkspace(TOWARD_ID, MONITOR);
        const auto   ORIGIN_OFFSET = ORIGIN->m_renderOffset->value();
        const auto   SIDE          = sideOf(MONITOR, m_axis, m_delta < 0 ? -1 : +1);

        const bool   FAST_ENOUGH = *PFORCESPEED != 0 && m_averageSpeed >= *PFORCESPEED;
        const bool   FAR_ENOUGH  = std::abs(m_delta) >= DISTANCE * *PCANCELRATIO;
        const bool   COMMIT      = TOWARD_ID && std::abs(m_delta) >= 2 && (FAR_ENOUGH || FAST_ENOUGH);

        if (!COMMIT) {
            // Spring back: the origin returns to rest, the neighbour slides out.
            if (neighbor && neighbor != ORIGIN)
                slideTo(neighbor, SIDE, true);
            slideTo(ORIGIN, Vector2D{}, true);
            g_pHyprRenderer->damageMonitor(MONITOR);

            // A swipe off the edge of the plane, hard enough to have committed,
            // toward another monitor: go there, as the arrow keys do.
            const auto BEYOND = (m_delta < 0 ? m_previousMonitor : m_nextMonitor).lock();
            const bool CROSS  = !TOWARD_ID && BEYOND && BEYOND->m_enabled && std::abs(m_delta) >= 2 && (FAR_ENOUGH || FAST_ENOUGH);

            letGoAll();
            reset();
            if (CROSS) {
                (void)Config::Actions::focusMonitor(BEYOND);
                // The swipe's impulse, handed on: from this monitor toward that one.
                const auto WAY = (BEYOND->m_position + BEYOND->m_size / 2) - (MONITOR->m_position + MONITOR->m_size / 2);
                const auto LEN = std::hypot(WAY.x, WAY.y);
                if (LEN > 0)
                    kick::give(BEYOND, WAY / LEN);
            }
            return;
        }

        const auto NEIGHBOR_OFFSET = neighbor ? neighbor->m_renderOffset->value() : ORIGIN_OFFSET + SIDE;

        if (!neighbor) {
            neighbor = State::Workspace::state()->create(targetOf(*TOWARD_ID, MONITOR), MONITOR);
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

        // Continue from where the fingers left both workspaces.
        settle(ORIGIN, ORIGIN_OFFSET, neighbor, NEIGHBOR_OFFSET, SIDE, true);
        g_pInputManager->unconstrainMouse();

        letGoAll();
        reset();
        g_pInputManager->refocus();
    }

}
