#pragma once

// The one animation of the plane: two workspaces sliding past each other
// along an axis. Hyprland picks a single slide direction for all workspace
// changes from the animation style; this overrides it per change.

#include "grid.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprutils/math/Vector2D.hpp>

namespace hyprplane {

    // Where the neighbour one step along an axis is drawn relative to the
    // current workspace: one monitor size (plus the workspace gap) away.
    Hyprutils::Math::Vector2D sideOf(const PHLMONITOR& monitor, Axis axis, int step);

    // Animates the change that just happened from `from` to `to`: each starts
    // where it is drawn now and slides until `to` is at rest and `from` has
    // left through the opposite side. `from` may already be gone.
    void settle(const PHLWORKSPACE& from, Hyprutils::Math::Vector2D fromOffset, const PHLWORKSPACE& to, Hyprutils::Math::Vector2D toOffset,
                Hyprutils::Math::Vector2D side);

    // How far a workspace gives when pulled against the edge of the plane by
    // `pull` (finger travel, same units as `span`): it follows at first, then
    // resists harder the further it is pulled, never passing about a tenth of
    // `span`. Like a scroll view's rubber band.
    double rubberBand(double pull, double span);

    // A short push of the current workspace against the edge of the plane,
    // by `offset`, after which it springs back to rest.
    void nudge(const PHLWORKSPACE& workspace, Hyprutils::Math::Vector2D offset);

    // Drops the pending return of a nudge, before the plugin is unloaded.
    void shutdown();

}
