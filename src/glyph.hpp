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

    // How much of the ring around the glyph is drawn for a pull `progress`
    // (1 = letting go would cross): it closes exactly at the threshold.
    double ringFill(double progress);

    // Whether the hint shows the check: exactly when letting go would cross.
    bool   armedAt(double progress);

    // The little bump in size when the check appears, over t = 0..1 of its
    // run: 1 at both ends, POP_PEAK halfway.
    inline constexpr double POP_PEAK = 1.10;
    double popScale(double t);

    // A kick and its spring back, for the workspace arrived at on another
    // monitor: 0 at the start, 1 at KICK_PEAK seconds, then dying away
    // (t/p * e^(1 - t/p)), next to nothing by KICK_LENGTH.
    inline constexpr double KICK_PEAK   = 0.055;
    inline constexpr double KICK_LENGTH = 0.42;
    double kickAt(double seconds);

    // Whether a colour is light enough that a glyph on it should be dark.
    bool   isLight(double r, double g, double b);

    // How visible the hint is: fades in over the first quarter of the pull.
    double hintOpacity(double progress);

}
