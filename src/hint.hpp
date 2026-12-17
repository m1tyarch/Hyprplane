#pragma once

// While a swipe pulls the workspace off the edge of the plane toward another
// monitor, an arrow in the gap it opens points there, with a ring filling as
// the pull builds up. Once letting go would cross, the disc fills with the
// border accent, the arrow turns into a check and the disc gives a little
// pop. See glyph.hpp for the shapes and curves.

#include "grid.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>

namespace hyprplane::hint {

    void init();
    void shutdown();

    // Follow the fingers. `gap` is how far the workspace has moved off the
    // edge, as a share of the monitor along that axis; `progress` is the pull
    // so far, 1 where letting go would cross.
    void show(const PHLMONITOR& monitor, Edge toward, double gap, double progress);

    // Fade the hint out where it is.
    void release();

}
