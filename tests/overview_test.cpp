// Tests for the overview's layout: where each workspace's tile goes, which
// tile the arrow keys lead to, and which tile a click lands on.

#include "../src/overview_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace hyprplane;

static int g_failures = 0;

#define CHECK(expr)                                                                                                                                                                \
    do {                                                                                                                                                                           \
        if (!(expr)) {                                                                                                                                                             \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #expr);                                                                                                            \
            g_failures++;                                                                                                                                                          \
        }                                                                                                                                                                          \
    } while (0)

static constexpr double W = 1920, H = 1080;

static const OverviewTile* find(const std::vector<OverviewTile>& tiles, int row, int col) {
    const auto IT = std::ranges::find_if(tiles, [&](const auto& t) { return t.row == row && t.col == col; });
    return IT == tiles.end() ? nullptr : &*IT;
}

static const OverviewTile* byId(const std::vector<OverviewTile>& tiles, WorkspaceNumber id) {
    const auto IT = std::ranges::find_if(tiles, [&](const auto& t) { return t.exists && t.id == id; });
    return IT == tiles.end() ? nullptr : &*IT;
}

static bool insideScreen(const Rect& r) {
    return r.x >= 0 && r.y >= 0 && r.x + r.w <= W && r.y + r.h <= H;
}

static bool overlap(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// The user's setup: laptop rows 1..2, external monitor above with row 0.
static OverviewInput userSetup() {
    OverviewInput in;
    in.screen = {0, 0, W, H};
    in.main   = {W, H};
    in.external = Size{W, H};
    in.workspaces = {
        {.id = 1, .row = 1, .col = 1},    {.id = 2, .row = 1, .col = 2}, {.id = 3, .row = 1, .col = 3},
        {.id = 102, .row = 2, .col = 2},  {.id = 1001, .row = 0, .col = 1},
    };
    return in;
}

static void testMatrixShape() {
    const auto TILES = layoutOverview(userSetup());

    // Rows 0..2, columns 1..3: every cell has a tile, existing or not.
    for (int row = 0; row <= 2; row++)
        for (int col = 1; col <= 3; col++)
            CHECK(find(TILES, row, col) != nullptr);
    CHECK(TILES.size() == 9);

    CHECK(byId(TILES, 1) && byId(TILES, 102) && byId(TILES, 1001));
    CHECK(!find(TILES, 2, 1)->exists);
    CHECK(find(TILES, 2, 2)->exists);
    CHECK(!find(TILES, 0, 2)->exists);

    for (const auto& t : TILES) {
        CHECK(insideScreen(t.box));
        // A tile keeps its monitor's shape.
        CHECK(std::abs(t.box.w / t.box.h - W / H) < 0.01);
    }
    for (size_t i = 0; i < TILES.size(); i++)
        for (size_t j = i + 1; j < TILES.size(); j++)
            CHECK(!overlap(TILES[i].box, TILES[j].box));
}

static void testRowsAndColumnsLineUp() {
    const auto TILES = layoutOverview(userSetup());
    const auto A = find(TILES, 1, 1)->box, B = find(TILES, 1, 2)->box, C = find(TILES, 2, 1)->box, E = find(TILES, 0, 1)->box;

    CHECK(std::abs(A.y - B.y) < 1e-6);         // same row, same height
    CHECK(A.x < B.x);                           // columns left to right
    CHECK(std::abs(A.x - C.x) < 1e-6);         // same column lines up
    CHECK(A.y < C.y);                           // row 2 below row 1
    CHECK(E.y + E.h < A.y);                     // external row above
    CHECK(std::abs(E.x - A.x) < 1e-6);         // and aligned by column

    // The external row sits further off than ordinary rows are apart.
    const double ROW_GAP      = C.y - (A.y + A.h);
    const double EXTERNAL_GAP = A.y - (E.y + E.h);
    CHECK(ROW_GAP > 0);
    CHECK(EXTERNAL_GAP > ROW_GAP * 2);
}

static void testCentredAndModest() {
    // One workspace only: one tile, centred, not blown up to the screen.
    OverviewInput in;
    in.screen     = {0, 0, W, H};
    in.main       = {W, H};
    in.workspaces = {{.id = 1, .row = 1, .col = 1}};
    const auto TILES = layoutOverview(in);
    CHECK(TILES.size() == 1);
    const auto B = TILES[0].box;
    CHECK(std::abs((B.x + B.w / 2) - W / 2) < 1);
    CHECK(std::abs((B.y + B.h / 2) - H / 2) < 1);
    CHECK(B.h <= H * 0.30 + 1e-6);

    // Many columns: they shrink to fit, nothing leaves the screen.
    for (int col = 1; col <= 10; col++)
        in.workspaces.push_back({.id = 100 + col, .row = 2, .col = col});
    for (const auto& t : layoutOverview(in))
        CHECK(insideScreen(t.box));
}

static void testNoExternalRowWithoutExternalWorkspaces() {
    auto in = userSetup();
    std::erase_if(in.workspaces, [](const auto& w) { return w.row == 0; });
    const auto TILES = layoutOverview(in);
    CHECK(!find(TILES, 0, 1));
    CHECK(TILES.size() == 6);
}

static void testNavigation() {
    const auto TILES = layoutOverview(userSetup());

    CHECK(neighbourTile(TILES, 1, Direction::Right) == 2);
    CHECK(neighbourTile(TILES, 2, Direction::Left) == 1);
    CHECK(!neighbourTile(TILES, 1, Direction::Left));
    CHECK(neighbourTile(TILES, 1, Direction::Up) == 1001);
    CHECK(neighbourTile(TILES, 1001, Direction::Down) == 1);
    CHECK(!neighbourTile(TILES, 1001, Direction::Up));
    // Down from 1: row 2 has only 102, one column over; it is still the way down.
    CHECK(neighbourTile(TILES, 1, Direction::Down) == 102);
    CHECK(neighbourTile(TILES, 2, Direction::Down) == 102);
    CHECK(neighbourTile(TILES, 102, Direction::Up) == 2);
    // Empty cells are skipped.
    CHECK(neighbourTile(TILES, 102, Direction::Left) != std::optional<WorkspaceNumber>{101});
    CHECK(!neighbourTile(TILES, 999, Direction::Left)); // not in the overview
}

static void testHitTest() {
    const auto TILES = layoutOverview(userSetup());
    const auto B     = byId(TILES, 102)->box;
    CHECK(tileAt(TILES, {B.x + B.w / 2, B.y + B.h / 2}) == 102);
    CHECK(tileAt(TILES, {B.x + 1, B.y + 1}) == 102);
    CHECK(!tileAt(TILES, {1, 1}));
    // An empty cell is not a target.
    const auto E = find(TILES, 2, 1)->box;
    CHECK(!tileAt(TILES, {E.x + E.w / 2, E.y + E.h / 2}));
}

static bool near(const Rect& a, const Rect& b) {
    return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9 && std::abs(a.w - b.w) < 1e-9 && std::abs(a.h - b.h) < 1e-9;
}

static void testZoom() {
    const Rect SCREEN{0, 0, 1920, 1080};
    const Rect FOCUS{600, 400, 320, 180}; // a sixth of the screen
    const Rect RIGHT{940, 400, 320, 180}; // its neighbour, 20 px apart

    // Zoomed in, the focus tile is the screen...
    CHECK(near(zoomed(FOCUS, FOCUS, SCREEN, 0), SCREEN));
    // ...and the neighbour lies just past the right edge, the gap magnified.
    CHECK(near(zoomed(RIGHT, FOCUS, SCREEN, 0), Rect{1920 + 120, 0, 1920, 1080}));
    // Zoomed out, everything is as laid out.
    CHECK(near(zoomed(RIGHT, FOCUS, SCREEN, 1), RIGHT));
    // Halfway is halfway.
    const auto HALF = zoomed(FOCUS, FOCUS, SCREEN, 0.5);
    CHECK(near(HALF, Rect{300, 200, 1120, 630}));
}

static void testJelly() {
    const Rect A{0, 0, 100, 60}, B{300, 0, 100, 60}; // a move to the right
    const auto FROM = cornersOf(A), TO = cornersOf(B);
    const auto START = jellyCorners(FROM, TO, 0), END = jellyCorners(FROM, TO, 1);
    for (size_t i = 0; i < 4; i++) {
        CHECK(std::abs(START[i].x - FROM[i].x) < 1e-9 && std::abs(START[i].y - FROM[i].y) < 1e-9);
        CHECK(std::abs(END[i].x - TO[i].x) < 1e-9 && std::abs(END[i].y - TO[i].y) < 1e-9);
    }
    // Midway the right corners (leading) are further on than the left: stretched.
    const auto MID = jellyCorners(FROM, TO, 0.3);
    CHECK(MID[1].x - FROM[1].x > MID[0].x - FROM[0].x + 20);
    CHECK(MID[1].x - MID[0].x > 100);
    // The leading corners arrive well before the whole time is up, the
    // trailing ones only at the end.
    const auto LED = jellyCorners(FROM, TO, 0.6);
    CHECK(std::abs(LED[1].x - TO[1].x) < 1e-9 && std::abs(LED[2].x - TO[2].x) < 1e-9);
    CHECK(LED[0].x < TO[0].x - 1);
    // Nowhere to go: nothing moves out of place.
    const auto STILL = jellyCorners(FROM, FROM, 0.5);
    CHECK(std::abs(STILL[2].x - FROM[2].x) < 1e-9);
}

static void testPinch() {
    // From closed: fingers together zoom out, 1:1, clamped.
    CHECK(pinchZoom(false, 1.0) == 0.0);
    CHECK(std::abs(pinchZoom(false, 1 - (1 - PINCH_OUT_FULL) / 2) - 0.5) < 1e-9);
    CHECK(pinchZoom(false, 0.2) == 1.0);
    CHECK(pinchZoom(false, 1.4) == 0.0); // spreading does nothing
    // From open: spreading zooms back in.
    CHECK(pinchZoom(true, 1.0) == 1.0);
    CHECK(pinchZoom(true, PINCH_IN_FULL) == 0.0);
    CHECK(pinchZoom(true, 0.7) == 1.0);
    // Letting go.
    CHECK(pinchSettlesOpen(0.6, 0));
    CHECK(!pinchSettlesOpen(0.4, 0));
    CHECK(pinchSettlesOpen(0.2, PINCH_FLICK + 1));   // flicked out
    CHECK(!pinchSettlesOpen(0.8, -PINCH_FLICK - 1)); // flicked in
}

int main() {
    testZoom();
    testPinch();
    testJelly();
    testMatrixShape();
    testRowsAndColumnsLineUp();
    testCentredAndModest();
    testNoExternalRowWithoutExternalWorkspaces();
    testNavigation();
    testHitTest();

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("overview: all checks passed\n");
    return 0;
}
