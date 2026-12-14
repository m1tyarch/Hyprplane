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


// The rules of the original Lua grid_navigate: the plane grows by at most one
// empty column (row) beyond what is in use, and only from a workspace that has
// windows; column 2 and row 2 are always reachable. Carrying a window ignores
// the growth limit but not the bounds.
static void testGrowth() {
    const auto go = [](WorkspaceNumber from, Axis axis, int dir, std::vector<WorkspaceNumber> existing, bool hasWindows, bool carrying = false) {
        return travel(from, axis, dir, Occupancy{.existing = std::move(existing), .originHasWindows = hasWindows}, carrying);
    };

    // Horizontal.
    CHECK(go(1, Axis::Horizontal, +1, {1}, false) == 2);          // column 2 is always open
    CHECK(go(2, Axis::Horizontal, +1, {1, 2}, true) == 3);        // one step past a busy workspace
    CHECK(go(2, Axis::Horizontal, +1, {1, 2}, false) == std::nullopt); // but not from an empty one
    CHECK(go(3, Axis::Horizontal, +1, {1, 2, 3}, false) == std::nullopt);
    CHECK(go(2, Axis::Horizontal, +1, {1, 2, 5}, false) == 3);    // a busy column further right keeps the gap open
    CHECK(go(2, Axis::Horizontal, +1, {1, 2, 105}, false) == std::nullopt); // other rows do not count
    CHECK(go(2, Axis::Horizontal, +1, {1, 2}, false, true) == 3); // carrying a window
    CHECK(go(10, Axis::Horizontal, +1, {10}, true, true) == std::nullopt);
    CHECK(go(3, Axis::Horizontal, -1, {3}, false) == 2);          // going back is always allowed

    // Vertical.
    CHECK(go(2, Axis::Vertical, +1, {2}, false) == 102);          // row 2 is always open
    CHECK(go(102, Axis::Vertical, +1, {2, 102}, false) == std::nullopt);
    CHECK(go(102, Axis::Vertical, +1, {2, 102}, true) == 202);
    CHECK(go(102, Axis::Vertical, +1, {2, 102, 305}, false) == 202); // any busy row below keeps the gap open
    CHECK(go(102, Axis::Vertical, +1, {2, 102}, false, true) == 202);
    CHECK(go(302, Axis::Vertical, +1, {302}, true, true) == std::nullopt);
    CHECK(go(202, Axis::Vertical, -1, {202}, false) == 102);
    CHECK(go(1002, Axis::Vertical, +1, {1002}, true, true) == std::nullopt);

    // Growth can be switched off: then only the bounds apply.
    const Bounds open{.maxRows = 4, .maxCols = 10, .growOneStep = false};
    CHECK(travel(3, Axis::Horizontal, +1, Occupancy{.existing = {3}}, false, {}, open) == 4);
    CHECK(travel(102, Axis::Vertical, +1, Occupancy{.existing = {102}}, false, {}, open) == 202);
}

int main() {
    testCellOf();
    testRoundTrip();
    testHorizontal();
    testVertical();
    testNotACell();
    testCustomScheme();
    testGrowth();

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("grid: all checks passed\n");
    return 0;
}
