#include <algorithm>
// Tests for the plane model. No framework: each check prints its failure and
// the process exits non-zero if any failed.

#include "../src/grid.hpp"

#include <cstdio>
#include <optional>
#include <vector>

using namespace hyprplane;

static int g_failures = 0;

#define CHECK(expr)                                                                                                                                                                \
    do {                                                                                                                                                                           \
        if (!(expr)) {                                                                                                                                                             \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #expr);                                                                                                            \
            g_failures++;                                                                                                                                                          \
        }                                                                                                                                                                          \
    } while (0)

static void testCellOf() {
    CHECK(cellOf(1) == (Cell{1, 1}));
    CHECK(cellOf(7) == (Cell{1, 7}));
    CHECK(cellOf(101) == (Cell{2, 1}));
    CHECK(cellOf(110) == (Cell{2, 10}));
    CHECK(cellOf(305) == (Cell{4, 5}));
    CHECK(cellOf(1001) == (Cell{0, 1}));
    CHECK(cellOf(1010) == (Cell{0, 10}));

    CHECK(!cellOf(0));
    CHECK(!cellOf(-98)); // special workspaces have negative IDs
    CHECK(!cellOf(100));
    CHECK(!cellOf(200));
}

static void testRoundTrip() {
    for (int row = 0; row <= 4; row++)
        for (int col = 1; col <= 10; col++)
            CHECK(cellOf(idOf({row, col})) == (Cell{row, col}));
}

static void testHorizontal() {
    CHECK(neighbor(2, Axis::Horizontal, +1) == 3);
    CHECK(neighbor(2, Axis::Horizontal, -1) == 1);
    CHECK(neighbor(101, Axis::Horizontal, +1) == 102);

    // The bug that started this project: the end of row 1 must not spill into row 2.
    CHECK(neighbor(10, Axis::Horizontal, +1) == std::nullopt);
    CHECK(neighbor(101, Axis::Horizontal, -1) == std::nullopt);
    CHECK(neighbor(1, Axis::Horizontal, -1) == std::nullopt);

    CHECK(neighbor(1001, Axis::Horizontal, +1) == 1002);
    CHECK(neighbor(1001, Axis::Horizontal, -1) == std::nullopt);
}

static void testVertical() {
    CHECK(neighbor(2, Axis::Vertical, +1) == 102);
    CHECK(neighbor(102, Axis::Vertical, -1) == 2);
    CHECK(neighbor(102, Axis::Vertical, +1) == 202);
    CHECK(neighbor(302, Axis::Vertical, +1) == std::nullopt); // row 4 is the last
    CHECK(neighbor(2, Axis::Vertical, -1) == std::nullopt);   // row 0 is another monitor
    CHECK(neighbor(1002, Axis::Vertical, +1) == std::nullopt);
    CHECK(neighbor(1002, Axis::Vertical, -1) == std::nullopt);
}

static void testNotACell() {
    CHECK(neighbor(-98, Axis::Vertical, +1) == std::nullopt);
    CHECK(neighbor(100, Axis::Horizontal, +1) == std::nullopt);
}

static void testCustomScheme() {
    const Scheme scheme{.rowStride = 10, .externalBase = 500};
    const Bounds bounds{.maxRows = 3, .maxCols = 9};
    CHECK(cellOf(13, scheme) == (Cell{2, 3}));
    CHECK(neighbor(3, Axis::Vertical, +1, scheme, bounds) == 13);
    CHECK(neighbor(23, Axis::Vertical, +1, scheme, bounds) == std::nullopt);
    CHECK(neighbor(9, Axis::Horizontal, +1, scheme, bounds) == std::nullopt);
    CHECK(cellOf(503, scheme) == (Cell{0, 3}));
}


// Growth rules: from a workspace with windows the plane may open one empty
// step in any direction; from an empty workspace only a workspace with
// windows can be reached, so you never wander from one empty workspace to
// another. Carrying a window ignores this but not the bounds.
static void testGrowth() {
    // `occupied`: the workspaces that have windows.
    const auto go = [](WorkspaceNumber from, Axis axis, int dir, std::vector<WorkspaceNumber> occupied, bool carrying = false) {
        const bool HAS_WINDOWS = std::ranges::find(occupied, from) != occupied.end();
        return travel(from, axis, dir, Occupancy{.occupied = std::move(occupied), .originHasWindows = HAS_WINDOWS}, carrying);
    };

    // From a workspace with windows: one empty step anywhere.
    CHECK(go(1, Axis::Horizontal, +1, {1}) == 2);
    CHECK(go(2, Axis::Horizontal, -1, {2}) == 1);
    CHECK(go(2, Axis::Vertical, +1, {2}) == 102);
    CHECK(go(102, Axis::Vertical, -1, {102}) == 2);

    // From an empty workspace: only to one with windows.
    CHECK(go(2, Axis::Horizontal, +1, {1}) == std::nullopt);
    CHECK(go(2, Axis::Horizontal, -1, {1}) == 1);
    CHECK(go(2, Axis::Horizontal, +1, {1, 3}) == 3);
    CHECK(go(102, Axis::Horizontal, -1, {2}) == std::nullopt); // the corner case: down to empty, then left
    CHECK(go(102, Axis::Vertical, -1, {2}) == 2);
    CHECK(go(102, Axis::Vertical, +1, {2}) == std::nullopt);
    CHECK(go(102, Axis::Vertical, +1, {2, 202}) == 202);
    CHECK(go(1, Axis::Horizontal, +1, {}) == std::nullopt);    // an empty plane goes nowhere

    // Carrying a window: anywhere within the bounds.
    CHECK(go(2, Axis::Horizontal, +1, {}, true) == 3);
    CHECK(go(102, Axis::Horizontal, -1, {}, true) == 101);
    CHECK(go(10, Axis::Horizontal, +1, {10}, true) == std::nullopt);
    CHECK(go(302, Axis::Vertical, +1, {302}, true) == std::nullopt);
    CHECK(go(1002, Axis::Vertical, +1, {1002}, true) == std::nullopt);

    // Growth can be switched off: then only the bounds apply.
    const Bounds open{.maxRows = 4, .maxCols = 10, .growOneStep = false};
    CHECK(travel(3, Axis::Horizontal, +1, Occupancy{}, false, {}, open) == 4);
    CHECK(travel(102, Axis::Vertical, +1, Occupancy{}, false, {}, open) == 202);
}

static void testAdjacentRect() {
    // The user's setup: laptop at 0,0, external monitor right above it.
    const Rect LAPTOP{0, 0, 1920, 1080};
    const Rect ABOVE{0, -1080, 1920, 1080};
    const std::vector<Rect> BOTH{LAPTOP, ABOVE};

    CHECK(adjacentRect(LAPTOP, BOTH, Axis::Vertical, -1) == std::optional<size_t>{1});
    CHECK(adjacentRect(ABOVE, BOTH, Axis::Vertical, +1) == std::optional<size_t>{0});
    CHECK(!adjacentRect(LAPTOP, BOTH, Axis::Vertical, +1));
    CHECK(!adjacentRect(ABOVE, BOTH, Axis::Vertical, -1));
    CHECK(!adjacentRect(LAPTOP, BOTH, Axis::Horizontal, -1));
    CHECK(!adjacentRect(LAPTOP, BOTH, Axis::Horizontal, +1));

    // Side by side, a smaller one offset down; sizes may differ.
    const Rect RIGHT{1920, 300, 1280, 720};
    CHECK(adjacentRect(LAPTOP, {LAPTOP, RIGHT}, Axis::Horizontal, +1) == std::optional<size_t>{1});
    CHECK(adjacentRect(RIGHT, {LAPTOP, RIGHT}, Axis::Horizontal, -1) == std::optional<size_t>{0});

    // Touching only at a corner is not a neighbour.
    const Rect CORNER{1920, -1080, 1920, 1080};
    CHECK(!adjacentRect(LAPTOP, {LAPTOP, CORNER}, Axis::Vertical, -1));
    CHECK(!adjacentRect(LAPTOP, {LAPTOP, CORNER}, Axis::Horizontal, +1));

    // A gap of a pixel from rounding still counts.
    const Rect NEARLY{0, -1081, 1920, 1080};
    CHECK(adjacentRect(LAPTOP, {LAPTOP, NEARLY}, Axis::Vertical, -1) == std::optional<size_t>{1});
}

static void testRehome() {
    // Columns 1 and 3 taken: the first goes to 2, the next to 4.
    const auto A = rowOneHomes({1001, 1002}, {1, 3});
    CHECK(A.size() == 2 && A[0] == 2 && A[1] == 4);
    // Nothing taken: from column 1.
    CHECK(rowOneHomes({1005}, {})[0] == 1);
    // A full row: nowhere.
    std::vector<WorkspaceNumber> full;
    for (int c = 1; c <= Bounds{}.maxCols; c++)
        full.push_back(c);
    CHECK(!rowOneHomes({1001}, full)[0]);
}

int main() {
    testRehome();
    testCellOf();
    testRoundTrip();
    testHorizontal();
    testVertical();
    testNotACell();
    testCustomScheme();
    testGrowth();
    testAdjacentRect();

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("grid: all checks passed\n");
    return 0;
}
