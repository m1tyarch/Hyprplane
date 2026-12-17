#pragma once

// The overview's layout: every workspace of the plane as a small tile in a
// matrix of rows and columns, the external monitor's row set apart above.
// Pure logic with no Hyprland dependency, so it can be tested on its own.

#include "grid.hpp"
#include "navigate.hpp"

#include <array>
#include <optional>
#include <vector>

namespace hyprplane {

    struct Size {
        double w = 0, h = 0;
    };

    struct OverviewWorkspace {
        WorkspaceNumber id  = 0;
        int             row = 1;
        int             col = 1;
    };

    struct OverviewInput {
        Rect                           screen;   // where the overview is drawn
        Size                           main;     // the monitor rows 1.. live on
        std::optional<Size>            external; // the monitor row 0 lives on, if any
        std::vector<OverviewWorkspace> workspaces;
    };

    struct OverviewTile {
        WorkspaceNumber id     = 0; // meaningful only if exists
        int             row    = 0;
        int             col    = 0;
        bool            exists = false;
        Rect            box;
    };

    // Tiles for every cell of the matrix the existing workspaces span:
    // columns 1..the rightmost one in any row, rows 1..the lowest, and row 0
    // above with extra room if any workspace is there. Cells with no
    // workspace get a tile too (exists = false), so the matrix keeps its
    // shape. Each tile has its monitor's proportions; the whole is centred.
    std::vector<OverviewTile>      layoutOverview(const OverviewInput& input);

    // The existing workspace a step away from `from` on screen, or nothing.
    std::optional<WorkspaceNumber> neighbourTile(const std::vector<OverviewTile>& tiles, WorkspaceNumber from, Direction direction);

    // The existing workspace whose tile contains a point, or nothing.
    struct Point2 {
        double x = 0, y = 0;
    };
    std::optional<WorkspaceNumber> tileAt(const std::vector<OverviewTile>& tiles, Point2 at);

    // Where a box of the matrix is while zooming: at zoom 0 the matrix is
    // magnified so that `focus` covers `screen` (the workspace you are on,
    // its neighbours just past the edges), at 1 it is as laid out.
    Rect                           zoomed(const Rect& box, const Rect& focus, const Rect& screen, double zoom);

    // A box as its four corners: top left, top right, bottom right, bottom left.
    using Corners = std::array<Point2, 4>;
    Corners                        cornersOf(const Rect& box);

    // The selection's corners gliding from one box to another, a little
    // like jelly: each corner on its own clock, those leading the way there
    // first, those trailing up to the whole time later, so the shape
    // stretches along the move and settles. `clock` runs 0..1 over the
    // whole glide.
    constexpr double               JELLY_LEAD = 0.55; // the leading corners' share of the time
    Corners                        jellyCorners(const Corners& from, const Corners& to, double clock);

    // A pinch drives the zoom 1:1. `scale` is the fingers' spread against
    // where they started (libinput's, 1 at the start). Bringing them in to
    // PINCH_OUT_FULL zooms all the way out; spreading them to PINCH_IN_FULL
    // all the way back in.
    constexpr double               PINCH_OUT_FULL = 0.75;
    constexpr double               PINCH_IN_FULL  = 1.35;
    double                         pinchZoom(bool fromOpen, double scale);

    // Where the zoom goes when the fingers lift: a quick flick by its
    // direction (zoom per second), otherwise whichever end is nearer.
    constexpr double               PINCH_FLICK = 2.0;
    bool                           pinchSettlesOpen(double zoom, double velocity);

}
