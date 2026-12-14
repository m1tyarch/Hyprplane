#pragma once

// One step across the plane from the keyboard or mouse, with the same rules
// and the same slide as a swipe.

#include <optional>
#include <string_view>

namespace hyprplane {

    enum class Direction {
        Left,
        Right,
        Up,
        Down,
    };

    std::optional<Direction> directionFrom(std::string_view name);

    // Moves to the neighbouring workspace. With carryWindow the focused window
    // comes along, and the plane may grow past its usual one empty step.
    // While a special workspace is open, any move just closes it.
    void                     navigate(Direction direction, bool carryWindow);

}
