#pragma once

// The bridge between the plane model and Hyprland's workspaces.

#include "grid.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/state/workspace/Resolver.hpp>

#include <optional>

namespace hyprplane {

    // Hyprland's address for a numbered workspace on a monitor.
    State::Workspace::STarget targetOf(WorkspaceNumber id, const PHLMONITOR& monitor);

    // The workspace with that number, if it exists right now.
    PHLWORKSPACE              findWorkspace(std::optional<WorkspaceNumber> id, const PHLMONITOR& monitor);

    // The numbered workspaces on a monitor, and whether its active one has windows.
    Occupancy                 occupancyOf(const PHLMONITOR& monitor);

}
