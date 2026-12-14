// Tests for the plane model. No framework: each check prints its failure and
// the process exits non-zero if any failed.

#include "../src/grid.hpp"

#include <cstdio>
#include <optional>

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

int main() {
    testCellOf();
    testRoundTrip();
    testHorizontal();
    testVertical();
    testNotACell();
    testCustomScheme();

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("grid: all checks passed\n");
    return 0;
}
