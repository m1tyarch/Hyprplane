#pragma once

#include "grid.hpp"

#include <string>

namespace hyprplane {

    // The plane's layout as the user configured it. One per plugin instance.
    struct SSettings {
        Scheme scheme;
        Bounds bounds;
        bool        deadEndGlow = true; // light the edge you cannot move past
        bool        crossHint   = true; // arrow-to-check when a swipe crosses monitors
        std::string swipeCurve;         // hl.curve a swipe settles with; empty = Hyprland's
    };

    SSettings& settings();

}
