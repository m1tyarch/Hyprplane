#include "grid.hpp"

#include <algorithm>
#include <cmath>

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

    std::optional<size_t> adjacentRect(const Rect& from, const std::vector<Rect>& others, Axis axis, int step) {
        constexpr double TOLERANCE = 1.0;
        const bool       VERTICAL  = axis == Axis::Vertical;

        for (size_t i = 0; i < others.size(); i++) {
            const auto& o = others[i];
            const double FROM_EDGE  = VERTICAL ? (step < 0 ? from.y : from.y + from.h) : (step < 0 ? from.x : from.x + from.w);
            const double OTHER_EDGE = VERTICAL ? (step < 0 ? o.y + o.h : o.y) : (step < 0 ? o.x + o.w : o.x);
            if (std::abs(FROM_EDGE - OTHER_EDGE) > TOLERANCE)
                continue;

            const double OVERLAP = VERTICAL ? std::min(from.x + from.w, o.x + o.w) - std::max(from.x, o.x) : std::min(from.y + from.h, o.y + o.h) - std::max(from.y, o.y);
            if (OVERLAP > TOLERANCE)
                return i;
        }
        return std::nullopt;
    }

    Edge edgeOf(Axis axis, int step) {
        if (axis == Axis::Horizontal)
            return step < 0 ? Edge::Left : Edge::Right;
        return step < 0 ? Edge::Top : Edge::Bottom;
    }

    std::vector<std::optional<WorkspaceNumber>> rowOneHomes(const std::vector<WorkspaceNumber>& homeless, const std::vector<WorkspaceNumber>& taken, const Scheme& scheme,
                                                       const Bounds& bounds) {
        std::vector<WorkspaceNumber>                used = taken;
        std::vector<std::optional<WorkspaceNumber>> out;
        int                                         col = 1;
        for (size_t i = 0; i < homeless.size(); i++) {
            while (col <= bounds.maxCols && std::ranges::find(used, idOf({.row = 1, .col = col}, scheme)) != used.end())
                col++;
            if (col > bounds.maxCols) {
                out.emplace_back(std::nullopt);
                continue;
            }
            const auto ID = idOf({.row = 1, .col = col}, scheme);
            used.push_back(ID);
            out.emplace_back(ID);
        }
        return out;
    }

}
