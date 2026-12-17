#pragma once

// The kick: a swipe that crosses to another monitor hands its impulse on.
// The workspace arrived at gives a short jolt the way the swipe went and
// springs back, so you see where you have landed.

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprutils/math/Vector2D.hpp>

namespace hyprplane::kick {

    void init();
    void shutdown();

    // `direction`: a unit vector on screen, the way the swipe went.
    void give(const PHLMONITOR& monitor, Hyprutils::Math::Vector2D direction);

}
