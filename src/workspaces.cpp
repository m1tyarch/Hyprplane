#include "workspaces.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>

#include <string>

namespace hyprplane {

    State::Workspace::STarget targetOf(WorkspaceNumber id, const PHLMONITOR& monitor) {
        return State::Workspace::resolver()->getWorkspaceTargetFromString(std::to_string(id), monitor);
    }

    PHLWORKSPACE findWorkspace(std::optional<WorkspaceNumber> id, const PHLMONITOR& monitor) {
        if (!id)
            return nullptr;
        const auto TARGET = targetOf(*id, monitor);
        return TARGET.valid() ? State::Workspace::state()->find(TARGET) : nullptr;
    }

    Occupancy occupancyOf(const PHLMONITOR& monitor) {
        Occupancy occupancy;
        if (!monitor)
            return occupancy;
        for (const auto& ws : State::Workspace::state()->workspaces()) {
            if (ws->m_monitor != monitor || ws->type() == Workspace::eWorkspaceType::SPECIAL)
                continue;
            if (const auto ID = ws->numberedID(); ID && ws->getWindowCount() > 0)
                occupancy.occupied.push_back(*ID);
        }
        if (const auto ACTIVE = monitor->m_activeWorkspace)
            occupancy.originHasWindows = ACTIVE->getWindowCount() > 0;
        return occupancy;
    }

}
