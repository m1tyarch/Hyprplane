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
    // left through the opposite side. `from` may already be gone. `swipe`
    // picks the swipe_curve setting over Hyprland's workspace curve.
    void settle(const PHLWORKSPACE& from, Hyprutils::Math::Vector2D fromOffset, const PHLWORKSPACE& to, Hyprutils::Math::Vector2D toOffset,
                Hyprutils::Math::Vector2D side, bool swipe = false);

    // Slides `workspace` from where it is drawn to `offset`, on the
    // swipe_curve setting if `swipe` and it names a curve (a spring or bezier
    // from hl.curve), else on Hyprland's workspace curve. Hyprland's curve
    // comes back when the slide ends.
    void slideTo(const PHLWORKSPACE& workspace, Hyprutils::Math::Vector2D offset, bool swipe);

    // How far a workspace gives when pulled against the edge of the plane by
    // `pull` (finger travel, same units as `span`): it follows at first, then
    // resists harder the further it is pulled, never passing about a tenth of
    // `span`. Like a scroll view's rubber band.
    double rubberBand(double pull, double span);

    // Hands every workspace still on the swipe curve back to Hyprland's,
    // before the plugin is unloaded.
    void shutdown();

}
