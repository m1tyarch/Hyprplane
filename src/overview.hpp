#pragma once

// The overview: on a shortcut, every workspace of the plane shown at once as
// a matrix of small tiles with their windows in them, the external monitor's
// row set apart above. On the monitor it opens on, the wallpaper behind is
// dimmed; any other monitor shows just its wallpaper while it is open.
//
// Arrow keys move the selection; Ctrl+arrows move the selected workspace,
// trading places with the one there (all their windows); Delete closes
// every window of the selected workspace and takes it away. Enter goes there, Escape (or the shortcut
// again) closes; a click on a tile goes there, a click elsewhere closes.

#include "grid.hpp"

#include <hyprutils/math/Vector2D.hpp>

#include <cstdint>
#include <optional>
#include <string>

namespace hyprplane::overview {

    void init();
    void shutdown();

    void toggle();
    bool isOpen();

    // A pinch driving the zoom 1:1: fingers together open it, apart (while
    // open) go into the selected workspace. pinchBegin says whether this
    // pinch has the overview; `scale` is the fingers' spread, 1 at the start.
    bool pinchBegin();
    void pinchUpdate(double scale);
    void pinchEnd(bool cancelled);

    // True while a workspace's windows are drawn into a tile. Hyprland's
    // render events fire again inside that; anything drawing on them should
    // stay out.
    bool drawingTile();

    // For the synthetic input of debug builds: what a key press or a click
    // at a global point would do.
    void press(uint32_t keycode, bool ctrl = false);
    void clickAt(const Hyprutils::Math::Vector2D& global);

    // The tiles, one per line: "row,col id x y w h" in the monitor's logical
    // coordinates (id "-" for an empty cell).
    std::string describe();

}
