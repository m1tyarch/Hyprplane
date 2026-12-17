#pragma once

// The plane model: how numbered workspace IDs map onto a grid of rows and
// columns, and which workspace lies next to another. Pure logic with no
// Hyprland dependency, so it can be tested on its own.

#include <cstdint>
#include <optional>
#include <vector>

namespace hyprplane {

    using WorkspaceNumber = int64_t;

    struct Cell {
        int  row = 0;
        int  col = 0;
        bool operator==(const Cell&) const = default;
    };

    // How IDs are laid out. The defaults reproduce the original Lua layout:
    //   row 0 (external monitor): 1001, 1002, ...
    //   row 1:                     1, 2, ...
    //   row 2:                   101, 102, ...
    //   row N (N >= 2):          (N - 1) * rowStride + col
    struct Scheme {
        int rowStride    = 100;
        int externalBase = 1000;
    };

    struct Bounds {
        int  maxRows = 4;
        int  maxCols = 10;

        // Open an empty workspace only next to one with windows; from an
        // empty workspace, only workspaces with windows can be reached. So
        // you never wander from one empty workspace to another.
        bool growOneStep = true;
    };

    // The workspaces with windows on one monitor right now.
    struct Occupancy {
        std::vector<WorkspaceNumber> occupied;
        bool                         originHasWindows = false;
    };

    enum class Axis {
        Horizontal,
        Vertical,
    };

    enum class Edge {
        Left,
        Right,
        Top,
        Bottom,
    };

    // The edge a move one step along an axis heads toward.
    Edge edgeOf(Axis axis, int step);

    // Where a workspace sits on the plane, or nothing if the ID is not a grid
    // cell (non-positive, or a column-0 ID such as 100 or 200).
    std::optional<Cell>            cellOf(WorkspaceNumber id, const Scheme& scheme = {});

    // The workspace ID at a cell. The cell is assumed to be valid.
    WorkspaceNumber                idOf(Cell cell, const Scheme& scheme = {});

    // The workspace one step away along an axis (step is -1 or +1), or nothing
    // at the edge of the plane. Row 0 belongs to another monitor, so vertical
    // moves never enter or leave it.
    std::optional<WorkspaceNumber> neighbor(WorkspaceNumber id, Axis axis, int step, const Scheme& scheme = {}, const Bounds& bounds = {});

    // Where the workspaces of an external monitor's row go when it is
    // unplugged: for each of `homeless` (row 0, in order), the first column
    // of row 1 from the left that is not `taken` and not given out already,
    // so the row stays without gaps. Nothing for one past the bounds.
    std::vector<std::optional<WorkspaceNumber>> rowOneHomes(const std::vector<WorkspaceNumber>& homeless, const std::vector<WorkspaceNumber>& taken, const Scheme& scheme = {},
                                                            const Bounds& bounds = {});

    // Where a move from a workspace may go: neighbor(), further limited by
    // Bounds::growOneStep. A window being carried along may go anywhere within
    // the bounds.
    std::optional<WorkspaceNumber> travel(WorkspaceNumber from, Axis axis, int step, const Occupancy& occupancy, bool carryingWindow, const Scheme& scheme = {},
                                          const Bounds& bounds = {});

    // A monitor's place in the global layout.
    struct Rect {
        double x = 0, y = 0, w = 0, h = 0;
    };

    // Which of `others` sits right next to `from` along an axis (step -1 is
    // up or left, +1 down or right): its near edge touches from's far edge,
    // within a pixel, and they overlap along the other axis. `from` itself
    // may be in the list.
    std::optional<size_t> adjacentRect(const Rect& from, const std::vector<Rect>& others, Axis axis, int step);

}
