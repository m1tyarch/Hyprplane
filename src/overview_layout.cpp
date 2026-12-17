#include "overview_layout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace hyprplane {

    namespace {
        // Proportions, as shares of a tile's height.
        constexpr double GAP          = 0.12; // between neighbouring tiles
        constexpr double EXTERNAL_GAP = 0.45; // between row 0 and row 1
        // How much of the screen the matrix may take, and how big a tile may get.
        constexpr double FIT_W    = 0.90;
        constexpr double FIT_H    = 0.84;
        constexpr double MAX_TILE = 0.30; // of the screen height
    }

    std::vector<OverviewTile> layoutOverview(const OverviewInput& in) {
        if (in.screen.w <= 0 || in.screen.h <= 0 || in.main.w <= 0 || in.main.h <= 0)
            return {};

        int  cols = 1, lastRow = 1;
        bool externalRow = false;
        for (const auto& ws : in.workspaces) {
            cols = std::max(cols, ws.col);
            if (ws.row == 0)
                externalRow = in.external.has_value();
            else
                lastRow = std::max(lastRow, ws.row);
        }

        const double MAIN_ASPECT = in.main.w / in.main.h;
        const double EXT_ASPECT  = externalRow ? in.external->w / in.external->h : MAIN_ASPECT;
        const double WIDEST      = std::max(MAIN_ASPECT, EXT_ASPECT);
        const int    ROWS        = lastRow + (externalRow ? 1 : 0);

        // Tile height th: the matrix is cols * (th * widest + gap) - gap wide
        // and rows * th + gaps (one of them the bigger external gap) high.
        const double WIDTH_UNITS  = cols * WIDEST + (cols - 1) * GAP;
        const double HEIGHT_UNITS = ROWS + (lastRow - 1) * GAP + (externalRow ? EXTERNAL_GAP : 0);
        const double TH           = std::min({in.screen.w * FIT_W / WIDTH_UNITS, in.screen.h * FIT_H / HEIGHT_UNITS, in.screen.h * MAX_TILE});

        const double PITCH   = TH * WIDEST + TH * GAP; // column centre to centre
        const double TOTAL_W = cols * PITCH - TH * GAP;
        const double TOTAL_H = HEIGHT_UNITS * TH;
        const double LEFT    = in.screen.x + (in.screen.w - TOTAL_W) / 2;
        const double TOP     = in.screen.y + (in.screen.h - TOTAL_H) / 2;

        const auto ROW_Y = [&](int row) {
            if (row == 0)
                return TOP;
            const double FIRST = TOP + (externalRow ? TH * (1 + EXTERNAL_GAP) : 0);
            return FIRST + (row - 1) * TH * (1 + GAP);
        };

        std::vector<OverviewTile> tiles;
        for (int row = externalRow ? 0 : 1; row <= lastRow; row++) {
            const double ASPECT = row == 0 ? EXT_ASPECT : MAIN_ASPECT;
            const double TW     = TH * ASPECT;
            for (int col = 1; col <= cols; col++) {
                OverviewTile tile{.row = row, .col = col};
                const double CENTRE_X = LEFT + (col - 1) * PITCH + TH * WIDEST / 2;
                tile.box              = {CENTRE_X - TW / 2, ROW_Y(row), TW, TH};
                for (const auto& ws : in.workspaces) {
                    if (ws.row == row && ws.col == col) {
                        tile.id     = ws.id;
                        tile.exists = true;
                    }
                }
                tiles.push_back(tile);
            }
        }
        return tiles;
    }

    std::optional<WorkspaceNumber> neighbourTile(const std::vector<OverviewTile>& tiles, WorkspaceNumber from, Direction direction) {
        const auto ORIGIN = std::ranges::find_if(tiles, [&](const auto& t) { return t.exists && t.id == from; });
        if (ORIGIN == tiles.end())
            return std::nullopt;

        const auto CENTRE = [](const Rect& r) { return Point2{r.x + r.w / 2, r.y + r.h / 2}; };
        const auto O      = CENTRE(ORIGIN->box);

        std::optional<WorkspaceNumber> best;
        double                         bestScore = std::numeric_limits<double>::max();
        for (const auto& t : tiles) {
            if (!t.exists || t.id == from)
                continue;
            const auto   C = CENTRE(t.box);
            const double DX = C.x - O.x, DY = C.y - O.y;
            double       along = 0, across = 0;
            switch (direction) {
                case Direction::Left: along = -DX, across = DY; break;
                case Direction::Right: along = DX, across = DY; break;
                case Direction::Up: along = -DY, across = DX; break;
                case Direction::Down: along = DY, across = DX; break;
            }
            if (along <= 1.0)
                continue; // not that way
            // Straight ahead wins over off to the side.
            const double SCORE = along + 2.0 * std::abs(across);
            if (SCORE < bestScore) {
                bestScore = SCORE;
                best      = t.id;
            }
        }
        return best;
    }

    std::optional<WorkspaceNumber> tileAt(const std::vector<OverviewTile>& tiles, Point2 at) {
        for (const auto& t : tiles) {
            if (t.exists && at.x >= t.box.x && at.x < t.box.x + t.box.w && at.y >= t.box.y && at.y < t.box.y + t.box.h)
                return t.id;
        }
        return std::nullopt;
    }

    Rect zoomed(const Rect& box, const Rect& focus, const Rect& screen, double zoom) {
        const double K = focus.w > 0 ? screen.w / focus.w : 1;
        const Rect   FAR{screen.x + (box.x - focus.x) * K, screen.y + (box.y - focus.y) * K, box.w * K, box.h * K};
        const auto   MIX = [zoom](double a, double b) { return a + (b - a) * zoom; };
        return {MIX(FAR.x, box.x), MIX(FAR.y, box.y), MIX(FAR.w, box.w), MIX(FAR.h, box.h)};
    }

    Corners cornersOf(const Rect& box) {
        return {Point2{box.x, box.y}, Point2{box.x + box.w, box.y}, Point2{box.x + box.w, box.y + box.h}, Point2{box.x, box.y + box.h}};
    }

    Corners jellyCorners(const Corners& from, const Corners& to, double clock) {
        clock = std::clamp(clock, 0.0, 1.0);
        auto centre = [](const Corners& c) {
            return Point2{(c[0].x + c[1].x + c[2].x + c[3].x) / 4, (c[0].y + c[1].y + c[2].y + c[3].y) / 4};
        };
        const auto A = centre(from), B = centre(to);
        const double MX = B.x - A.x, MY = B.y - A.y, ML = std::hypot(MX, MY);

        Corners out{};
        for (size_t i = 0; i < 4; i++) {
            // How much this corner leads: +1 straight ahead, -1 straight behind.
            double lead = 0;
            const double CX = to[i].x - B.x, CY = to[i].y - B.y, CL = std::hypot(CX, CY);
            if (ML > 1e-9 && CL > 1e-9)
                lead = (CX * MX + CY * MY) / (CL * ML);
            const double DURATION = JELLY_LEAD + (1 - JELLY_LEAD) * (1 - lead) / 2;
            const double T        = std::min(clock / DURATION, 1.0);
            const double E        = 1 - std::pow(1 - T, 3); // ease out
            out[i]                = {from[i].x + (to[i].x - from[i].x) * E, from[i].y + (to[i].y - from[i].y) * E};
        }
        return out;
    }

    double pinchZoom(bool fromOpen, double scale) {
        if (fromOpen)
            return std::clamp(1 - (scale - 1) / (PINCH_IN_FULL - 1), 0.0, 1.0);
        return std::clamp((1 - scale) / (1 - PINCH_OUT_FULL), 0.0, 1.0);
    }

    bool pinchSettlesOpen(double zoom, double velocity) {
        if (std::abs(velocity) >= PINCH_FLICK)
            return velocity > 0;
        return zoom >= 0.5;
    }

}
