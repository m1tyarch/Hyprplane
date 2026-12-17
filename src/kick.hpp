#pragma once

// The kick: a swipe that crosses to another monitor hands its impulse on.
// The workspace arrived at gives a short jolt the way the swipe went and
// springs back, so you see where you have landed.

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprutils/math/Vector2D.hpp>

namespace hyprplane::kick {

    void init();
    void shutdown();

    // At a dead end, a smaller one: the workspace gives toward where it
    // could not go and comes back.
    inline constexpr double FULL = 34, BUMP = 18; // logical px at the peak

    // `direction`: a unit vector on screen, the way the workspace moves.
    void give(const PHLMONITOR& monitor, Hyprutils::Math::Vector2D direction, double amplitude = FULL);

}
