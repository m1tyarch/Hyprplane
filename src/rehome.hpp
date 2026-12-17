#pragma once

// When the external monitor is unplugged, its row (row 0) has nowhere to be
// shown: Hyprland moves those workspaces onto the remaining monitor, where
// they are off the plane's main matrix and out of reach. So their windows
// move into free workspaces of row 1 instead, and a monitor left on a row-0
// workspace goes to where its windows went (or to workspace 1).

namespace hyprplane::rehome {

    void init();
    void shutdown();

    // Does it now, whatever monitors there are (debug).
    void now();

}
