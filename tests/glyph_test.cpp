// Tests for the arrow-to-check glyph shown while a swipe crosses monitors.

#include "../src/glyph.hpp"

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

static bool near(Point a, Point b) {
    return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9;
}

static double length(Point a, Point b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

static bool inside(const Glyph& g) {
    for (const auto& p : {g.left, g.joint, g.right, g.tail})
        if (std::abs(p.x) > 0.5 || std::abs(p.y) > 0.5)
            return false;
    return true;
}

static void testArrowPointsTheWay() {
    // y grows downward, as on screen. The tip is the joint, the tail is
    // across from it, the head's wings lean back toward the tail.
    const auto UP = glyphAt(0.0, Edge::Top);
    CHECK(UP.joint.y < UP.tail.y);
    CHECK(std::abs(UP.joint.x) < 1e-9 && std::abs(UP.tail.x) < 1e-9);
    CHECK(UP.left.y > UP.joint.y && UP.right.y > UP.joint.y);

    const auto DOWN = glyphAt(0.0, Edge::Bottom);
    CHECK(DOWN.joint.y > DOWN.tail.y);
    CHECK(DOWN.left.y < DOWN.joint.y && DOWN.right.y < DOWN.joint.y);

    const auto LEFT = glyphAt(0.0, Edge::Left);
    CHECK(LEFT.joint.x < LEFT.tail.x);

    const auto RIGHT = glyphAt(0.0, Edge::Right);
    CHECK(RIGHT.joint.x > RIGHT.tail.x);

    CHECK(length(UP.joint, UP.tail) > 0.5); // a real shaft
}

static void testCheckIsUprightWhateverTheDirection() {
    const auto CHECKED = glyphAt(1.0, Edge::Top);
    for (const auto EDGE : {Edge::Bottom, Edge::Left, Edge::Right}) {
        const auto G = glyphAt(1.0, EDGE);
        CHECK(near(G.left, CHECKED.left));
        CHECK(near(G.joint, CHECKED.joint));
        CHECK(near(G.right, CHECKED.right));
    }
    // A check: the joint is the lowest point, the short stroke on the left,
    // the long one rising to the right.
    CHECK(CHECKED.joint.y > CHECKED.left.y && CHECKED.joint.y > CHECKED.right.y);
    CHECK(CHECKED.left.x < CHECKED.joint.x && CHECKED.joint.x < CHECKED.right.x);
    CHECK(length(CHECKED.left, CHECKED.joint) < length(CHECKED.joint, CHECKED.right));
    // The shaft is gone.
    CHECK(length(CHECKED.joint, CHECKED.tail) < 1e-9);
}

static void testMorphIsContinuousAndContained() {
    for (const auto EDGE : {Edge::Top, Edge::Bottom, Edge::Left, Edge::Right}) {
        auto previous = glyphAt(0.0, EDGE);
        for (int i = 1; i <= 100; i++) {
            const auto G = glyphAt(i / 100.0, EDGE);
            CHECK(inside(G));
            CHECK(length(G.joint, previous.joint) < 0.05);
            CHECK(length(G.left, previous.left) < 0.05);
            CHECK(length(G.right, previous.right) < 0.05);
            CHECK(length(G.tail, previous.tail) < 0.05);
            previous = G;
        }
    }
    // Out-of-range input is clamped.
    CHECK(near(glyphAt(-1.0, Edge::Top).joint, glyphAt(0.0, Edge::Top).joint));
    CHECK(near(glyphAt(2.0, Edge::Top).joint, glyphAt(1.0, Edge::Top).joint));
}

static void testProgressCurves() {
    // The ring fills with the pull and is full exactly at the threshold.
    CHECK(ringFill(0.0) == 0.0);
    CHECK(ringFill(0.5) == 0.5);
    CHECK(ringFill(1.0) == 1.0);
    CHECK(ringFill(1.7) == 1.0);
    CHECK(ringFill(-0.2) == 0.0);

    // Armed (shows the check) exactly when letting go would cross: the same
    // test the swipe uses, so the check never lies.
    CHECK(!armedAt(0.0));
    CHECK(!armedAt(0.999));
    CHECK(armedAt(1.0));
    CHECK(armedAt(2.0));

    // Visible almost at once, fully by a quarter of the way.
    CHECK(hintOpacity(0.0) == 0.0);
    CHECK(hintOpacity(0.25) == 1.0);
    CHECK(hintOpacity(5.0) == 1.0);
    double o = 0;
    for (int i = 0; i <= 120; i++) {
        CHECK(hintOpacity(i / 100.0) >= o);
        o = hintOpacity(i / 100.0);
    }
}

static void testPop() {
    // A bump: at rest before and after, biggest halfway, never smaller.
    CHECK(popScale(0.0) == 1.0);
    CHECK(std::abs(popScale(1.0) - 1.0) < 1e-9);
    CHECK(popScale(0.5) > 1.05 && popScale(0.5) <= POP_PEAK + 1e-9);
    for (int i = 0; i <= 100; i++)
        CHECK(popScale(i / 100.0) >= 1.0 - 1e-9 && popScale(i / 100.0) <= POP_PEAK + 1e-9);
    CHECK(popScale(-1.0) == 1.0);
    CHECK(std::abs(popScale(3.0) - 1.0) < 1e-9);
}

static void testLightColour() {
    CHECK(isLight(1, 1, 1));
    CHECK(!isLight(0, 0, 0));
    CHECK(isLight(1, 1, 0));       // yellow is light
    CHECK(!isLight(0.2, 0.3, 0.9)); // saturated blue is not
}

static void testKick() {
    CHECK(kickAt(0) == 0);
    CHECK(std::abs(kickAt(KICK_PEAK) - 1) < 1e-9);         // the peak
    CHECK(kickAt(KICK_PEAK / 2) < 1 && kickAt(KICK_PEAK / 2) > 0.5); // quick out
    CHECK(kickAt(KICK_PEAK * 3) < 0.5);                     // springs back
    CHECK(kickAt(KICK_LENGTH) < 0.02);                      // all but gone
}

int main() {
    testKick();
    testArrowPointsTheWay();
    testCheckIsUprightWhateverTheDirection();
    testMorphIsContinuousAndContained();
    testProgressCurves();
    testPop();
    testLightColour();

    if (g_failures) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("glyph: all checks passed\n");
    return 0;
}
