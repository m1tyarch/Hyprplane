#include "rehome.hpp"
#include "settings.hpp"
#include "workspaces.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/GlobalWindowController.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/MonitorState.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>

#include <algorithm>
#include <chrono>
#include <map>

namespace hyprplane {

    namespace {

        // After Hyprland has moved the unplugged monitor's workspaces.
        constexpr auto DELAY = std::chrono::milliseconds(250);

        struct SState {
            SP<CEventLoopTimer> timer;
            CHyprSignalListener removed;
        };

        SState& state() {
            static SState s;
            return s;
        }

        bool inRowZero(const PHLWORKSPACE& ws) {
            const auto ID   = ws ? ws->numberedID() : std::nullopt;
            const auto CELL = ID ? cellOf(*ID, settings().scheme) : std::nullopt;
            return CELL && CELL->row == 0;
        }

        PHLWORKSPACE findOrCreate(WorkspaceNumber id, const PHLMONITOR& monitor) {
            if (auto ws = findWorkspace(id, monitor))
                return ws;
            return State::Workspace::state()->create(targetOf(id, monitor), monitor);
        }

    }

    void rehome::now() {
        const auto& SETTINGS = settings();

        // Row 0's workspaces with windows, by number, and row 1's taken cells.
        std::map<WorkspaceNumber, PHLWORKSPACE> homeless;
        std::vector<WorkspaceNumber>            taken;
        for (const auto& ref : State::Workspace::state()->workspaces()) {
            const auto WS   = ref.lock();
            const auto ID   = WS ? WS->numberedID() : std::nullopt;
            const auto CELL = ID ? cellOf(*ID, SETTINGS.scheme) : std::nullopt;
            if (!CELL)
                continue;
            if (CELL->row == 0 && WS->getWindowCount() > 0)
                homeless[*ID] = WS;
            else if (CELL->row == 1 && WS->getWindowCount() > 0)
                taken.push_back(*ID);
        }

        std::vector<WorkspaceNumber> ids;
        for (const auto& [id, ws] : homeless)
            ids.push_back(id);
        const auto TARGETS = hyprplane::rowOneHomes(ids, taken, SETTINGS.scheme, SETTINGS.bounds);

        size_t i = 0;
        for (const auto& [id, from] : homeless) {
            const auto TARGET  = TARGETS[i++];
            const auto MONITOR = from->m_monitor.lock();
            if (!TARGET || !MONITOR)
                continue;
            const auto TO = findOrCreate(*TARGET, MONITOR);
            if (!TO)
                continue;
            std::vector<PHLWINDOW> windows;
            for (const auto& w : Desktop::windowState()->windows())
                if (w && w->m_workspace == from)
                    windows.push_back(w);
            for (const auto& w : windows)
                Desktop::globalWindowController()->moveWindowToWorkspace(w, TO);
            if (MONITOR->m_activeWorkspace == from)
                MONITOR->changeWorkspace(TO);
        }

        // A monitor still on row 0 (an empty workspace there): back to 1.
        for (const auto& m : State::monitorState()->monitors()) {
            if (!m || !m->m_enabled || !inRowZero(m->m_activeWorkspace))
                continue;
            if (const auto HOME = findOrCreate(idOf({.row = 1, .col = 1}, SETTINGS.scheme), m))
                m->changeWorkspace(HOME);
        }
    }

    void rehome::init() {
        auto& s = state();
        s.timer = makeShared<CEventLoopTimer>(std::nullopt, [](SP<CEventLoopTimer>, void*) { rehome::now(); }, nullptr);
        g_pEventLoopManager->addTimer(s.timer);

        // Only for the monitor that showed row 0: unplugging the laptop's
        // own screen (lid shut, external on) must leave row 0 be.
        s.removed = Event::bus()->m_events.monitor.preRemoved.listen([](PHLMONITOR monitor) {
            if (!monitor || !inRowZero(monitor->m_activeWorkspace))
                return;
            if (state().timer)
                state().timer->updateTimeout(DELAY);
        });
    }

    void rehome::shutdown() {
        auto& s = state();
        s.removed.reset();
        if (s.timer) {
            g_pEventLoopManager->removeTimer(s.timer);
            s.timer.reset();
        }
    }

}
