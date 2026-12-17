#include "grid.hpp"

#include <algorithm>

namespace hyprplane {

    std::optional<Cell> cellOf(WorkspaceNumber id, const Scheme& scheme) {
        if (id <= 0)
            return std::nullopt;

        if (id > scheme.externalBase && id < scheme.externalBase + scheme.rowStride)
            return Cell{.row = 0, .col = int(id - scheme.externalBase)};

        if (id < scheme.rowStride)
            return Cell{.row = 1, .col = int(id)};

        const int col = int(id % scheme.rowStride);
        if (col == 0)
            return std::nullopt;

        return Cell{.row = int(id / scheme.rowStride) + 1, .col = col};
    }

    WorkspaceNumber idOf(Cell cell, const Scheme& scheme) {
        if (cell.row == 0)
            return scheme.externalBase + cell.col;
        return WorkspaceNumber(cell.row - 1) * scheme.rowStride + cell.col;
    }

    std::optional<WorkspaceNumber> neighbor(WorkspaceNumber id, Axis axis, int step, const Scheme& scheme, const Bounds& bounds) {
        const auto from = cellOf(id, scheme);
        if (!from)
            return std::nullopt;

        Cell to = *from;
        if (axis == Axis::Horizontal) {
            to.col += step;
            if (to.col < 1 || to.col > bounds.maxCols)
                return std::nullopt;
        } else {
            if (from->row == 0)
                return std::nullopt;
            to.row += step;
            if (to.row < 1 || to.row > bounds.maxRows)
                return std::nullopt;
        }

        return idOf(to, scheme);
    }

    std::optional<WorkspaceNumber> travel(WorkspaceNumber from, Axis axis, int step, const Occupancy& occupancy, bool carryingWindow, const Scheme& scheme,
                                          const Bounds& bounds) {
        const auto target = neighbor(from, axis, step, scheme, bounds);
        if (!target || carryingWindow || !bounds.growOneStep)
            return target;

        // A workspace with windows may open one empty step beyond it.
        if (occupancy.originHasWindows)
            return target;

        // From an empty workspace, only to one with windows.
        if (std::ranges::find(occupancy.occupied, *target) != occupancy.occupied.end())
            return target;
        return std::nullopt;
    }

}
