#pragma once

#include "grid.hpp"

namespace hyprplane {

    // The plane's layout as the user configured it. One per plugin instance.
    struct SSettings {
        Scheme scheme;
        Bounds bounds;
        bool   deadEndGlow = true; // light the edge you cannot move past
    };

    SSettings& settings();

}
