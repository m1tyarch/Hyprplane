#include "slide.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include <chrono>
#include <cmath>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    Vector2D sideOf(const PHLMONITOR& monitor, Axis axis, int step) {
        static auto PGAP = CConfigValue<Config::INTEGER>("general:gaps_workspaces");
        if (!monitor)
            return {};
        const double SPAN = (axis == Axis::Horizontal ? monitor->m_size.x : monitor->m_size.y) + *PGAP;
        const double SIGN = step < 0 ? -1.0 : 1.0;
        return axis == Axis::Horizontal ? Vector2D{SIGN * SPAN, 0.0} : Vector2D{0.0, SIGN * SPAN};
    }

    void settle(const PHLWORKSPACE& from, Vector2D fromOffset, const PHLWORKSPACE& to, Vector2D toOffset, Vector2D side) {
        if (to) {
            to->m_renderOffset->setValue(toOffset);
            *to->m_renderOffset = Vector2D{};
            to->m_alpha->setValueAndWarp(1.F);
        }

        if (from && from != to) {
            from->m_renderOffset->setValue(fromOffset);
            *from->m_renderOffset = Vector2D{} - side;
            from->m_alpha->setValueAndWarp(1.F);
        }

        const auto MONITOR = to ? to->m_monitor.lock() : nullptr;
        if (MONITOR)
            g_pHyprRenderer->damageMonitor(MONITOR);
    }

    double rubberBand(double pull, double span) {
        // The curve iOS uses for scroll views: 1 - 1/(x*c/limit + 1).
        constexpr double RESISTANCE = 0.55;
        const double     LIMIT      = span * 0.12;
        if (LIMIT <= 0)
            return 0;
        const double GIVE = (1.0 - 1.0 / (std::abs(pull) * RESISTANCE / LIMIT + 1.0)) * LIMIT;
        return pull < 0 ? -GIVE : GIVE;
    }

    namespace {
        // How long the push lasts before the workspace is let go. The return
        // keeps the push's speed when the curve is a spring, so it bounces.
        constexpr auto NUDGE_HOLD = std::chrono::milliseconds(70);

        struct SNudge {
            PHLWORKSPACEREF     workspace;
            Vector2D            offset;
            SP<CEventLoopTimer> timer;
        };

        SNudge& nudgeState() {
            static SNudge s;
            return s;
        }

        void springBack() {
            auto&      s         = nudgeState();
            const auto WORKSPACE = s.workspace.lock();
            s.workspace.reset();
            if (!WORKSPACE)
                return;
            const auto MONITOR = WORKSPACE->m_monitor.lock();
            // Anything else that moved the workspace since then wins.
            if (!MONITOR || MONITOR->m_activeWorkspace != WORKSPACE || WORKSPACE->m_renderOffset->goal() != s.offset)
                return;
            *WORKSPACE->m_renderOffset = Vector2D{};
            g_pHyprRenderer->damageMonitor(MONITOR);
        }
    }

    void nudge(const PHLWORKSPACE& workspace, Vector2D offset) {
        if (!workspace)
            return;
        auto& s = nudgeState();
        if (!s.timer) {
            s.timer = makeShared<CEventLoopTimer>(std::nullopt, [](SP<CEventLoopTimer>, void*) { springBack(); }, nullptr);
            g_pEventLoopManager->addTimer(s.timer);
        }
        s.workspace                 = workspace;
        s.offset                    = offset;
        *workspace->m_renderOffset = offset;
        s.timer->updateTimeout(NUDGE_HOLD);
        if (const auto MONITOR = workspace->m_monitor.lock())
            g_pHyprRenderer->damageMonitor(MONITOR);
    }

    void shutdown() {
        auto& s = nudgeState();
        if (s.timer) {
            g_pEventLoopManager->removeTimer(s.timer);
            s.timer.reset();
        }
        if (const auto WORKSPACE = s.workspace.lock())
            WORKSPACE->m_renderOffset->setValueAndWarp(Vector2D{});
        s.workspace.reset();
    }

}
