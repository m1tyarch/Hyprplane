#pragma once

// The hint shown while a swipe pulls toward another monitor: an arrow pointing
// there that folds into a check mark as the pull reaches the point where
// letting go would cross. Pure geometry, no Hyprland, so it is tested alone.

#include "grid.hpp"

namespace hyprplane {

    struct Point {
        double x = 0, y = 0;
    };

    // Strokes in a unit square centred on 0,0 (y grows downward): the polyline
    // left -> joint -> right, and a shaft joint -> tail. As an arrow the joint
    // is the tip and the shaft its body; as a check the joint is the bottom
    // vertex and the shaft has shrunk into it.
    struct Glyph {
        Point left, joint, right, tail;
    };

    // The glyph at morph 0 (an arrow pointing toward `toward`) .. 1 (an
    // upright check mark, whatever the direction). Clamped to 0..1.
    Glyph  glyphAt(double morph, Edge toward);

    // From how far the pull has come (1 = letting go would cross, may exceed
    // 1) to how far the arrow has folded into a check: it stays an arrow
    // through the first third, then folds smoothly, done exactly at 1.
    double hintMorph(double progress);

    // How visible the hint is: fades in over the first quarter of the pull.
    double hintOpacity(double progress);

}
