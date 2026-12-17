#include "kick.hpp"
#include "glyph.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include <chrono>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    namespace {

        constexpr auto FRAME = std::chrono::milliseconds(7);
        // The same kick again this soon (a wheel ticking against the edge)
        // lets the one under way go on rather than start it over.
        constexpr double REPEAT = 0.15;

        struct SState {
            PHLWORKSPACEREF                       workspace;
            PHLMONITORREF                         monitor;
            Vector2D                              direction;
            double                                amplitude = 0;
            std::chrono::steady_clock::time_point start;
            SP<CEventLoopTimer>                   timer;
        };

        SState& state() {
            static SState s;
            return s;
        }

        void stop() {
            auto& s = state();
            if (const auto WS = s.workspace.lock())
                WS->m_renderOffset->setValueAndWarp(Vector2D{});
            if (const auto MONITOR = s.monitor.lock())
                g_pHyprRenderer->damageMonitor(MONITOR);
            s.workspace.reset();
            s.monitor.reset();
            if (s.timer)
                s.timer->updateTimeout(std::nullopt);
        }

        void step(SP<CEventLoopTimer> self) {
            auto&      s       = state();
            const auto WS      = s.workspace.lock();
            const auto MONITOR = s.monitor.lock();
            // Gone, or no longer the one on screen (switched away mid-kick).
            if (!WS || !MONITOR || MONITOR->m_activeWorkspace != WS) {
                s.workspace.reset();
                stop();
                return;
            }
            const double T = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
            if (T >= KICK_LENGTH) {
                stop();
                return;
            }
            WS->m_renderOffset->setValueAndWarp(s.direction * (s.amplitude * kickAt(T)));
            g_pHyprRenderer->damageMonitor(MONITOR);
            self->updateTimeout(FRAME);
        }

    }

    void kick::init() {
        auto& s = state();
        s.timer = makeShared<CEventLoopTimer>(std::nullopt, [](SP<CEventLoopTimer> self, void*) { step(self); }, nullptr);
        g_pEventLoopManager->addTimer(s.timer);
    }

    void kick::shutdown() {
        auto& s = state();
        stop();
        if (s.timer) {
            g_pEventLoopManager->removeTimer(s.timer);
            s.timer.reset();
        }
    }

    void kick::give(const PHLMONITOR& monitor, Vector2D direction, double amplitude) {
        auto& s = state();
        if (!s.timer || !monitor || !monitor->m_activeWorkspace)
            return;
        // Busy sliding (Hyprland's own animation): leave it be.
        if (monitor->m_activeWorkspace->m_renderOffset->isBeingAnimated())
            return;
        const double SINCE = std::chrono::duration<double>(std::chrono::steady_clock::now() - s.start).count();
        if (s.workspace.lock() == monitor->m_activeWorkspace && s.direction == direction && SINCE < REPEAT)
            return;
        stop();
        s.amplitude = amplitude;
        s.workspace = monitor->m_activeWorkspace;
        s.monitor   = monitor;
        s.direction = direction;
        s.start     = std::chrono::steady_clock::now();
        s.timer->updateTimeout(FRAME);
    }

}
