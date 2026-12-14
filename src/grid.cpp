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
        if (!target || step < 0 || carryingWindow || !bounds.growOneStep)
            return target;

        // A workspace with windows may always open one empty step beyond it.
        if (occupancy.originHasWindows)
            return target;

        // From an empty workspace, only toward something in use further on:
        // later columns of this row, or later rows of the monitor. The second
        // column (row) is always open, so an empty plane is never a dead end.
        const auto origin   = cellOf(from, scheme);
        const int  current  = axis == Axis::Horizontal ? origin->col : origin->row;
        int        furthest = 2;
        for (const auto id : occupancy.existing) {
            const auto cell = cellOf(id, scheme);
            if (!cell)
                continue;
            if (axis == Axis::Horizontal && cell->row == origin->row)
                furthest = std::max(furthest, cell->col);
            else if (axis == Axis::Vertical)
                furthest = std::max(furthest, cell->row);
        }

        if (current >= furthest)
            return std::nullopt;

        return target;
    }

}
