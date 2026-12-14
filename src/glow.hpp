#pragma once

// A soft glow along one edge of a monitor: the plane's way of saying there is
// nothing further in that direction. Moving the workspace itself would say it
// only when it has windows; an empty workspace shows just the wallpaper, which
// never moves.

#include "grid.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>

namespace hyprplane {

    enum class Edge {
        Left,
        Right,
        Top,
        Bottom,
    };

    // The edge a move one step along an axis heads toward.
    Edge edgeOf(Axis axis, int step);

    namespace glow {

        void init();
        void shutdown();

        // Follow a swipe pulling into a dead end: strength 0..1 tracks the fingers.
        void hold(const PHLMONITOR& monitor, Edge edge, float strength);

        // Let a held glow fade out.
        void release();

        // A key or wheel step into a dead end. A key keeps the glow lit until
        // it is released; a wheel step gets a short pulse.
        void press(const PHLMONITOR& monitor, Edge edge);

    }

}
