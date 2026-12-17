#include "navigate.hpp"
#include "glow.hpp"
#include "kick.hpp"
#include "settings.hpp"
#include "slide.hpp"
#include "workspaces.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>

#include <string>

using Hyprutils::Math::Vector2D;

namespace hyprplane {

    std::optional<Direction> directionFrom(std::string_view name) {
        if (name == "left")
            return Direction::Left;
        if (name == "right")
            return Direction::Right;
        if (name == "up")
            return Direction::Up;
        if (name == "down")
            return Direction::Down;
        return std::nullopt;
    }

    void navigate(Direction direction, bool carryWindow) {
        const auto MONITOR = Desktop::focusState()->monitor();
        if (!MONITOR || !MONITOR->m_activeWorkspace)
            return;

        if (const auto SPECIAL = MONITOR->m_activeSpecialWorkspace) {
            (void)Config::Actions::toggleSpecial(SPECIAL);
            return;
        }

        const auto ORIGIN = MONITOR->m_activeWorkspace;
        const auto ID     = ORIGIN->numberedID();
        if (!ID)
            return;

        const auto AXIS = direction == Direction::Left || direction == Direction::Right ? Axis::Horizontal : Axis::Vertical;
        const int  STEP = direction == Direction::Left || direction == Direction::Up ? -1 : +1;

        const auto& SETTINGS = settings();
        const auto  TARGET   = travel(*ID, AXIS, STEP, occupancyOf(MONITOR), carryWindow, SETTINGS.scheme, SETTINGS.bounds);
        if (!TARGET) {
            glow::press(MONITOR, edgeOf(AXIS, STEP));
            // The workspace gives toward where it could not go, and comes back.
            const auto WAY = AXIS == Axis::Horizontal ? Vector2D{double(STEP), 0.0} : Vector2D{0.0, double(STEP)};
            kick::give(MONITOR, WAY * -1, kick::BUMP);
            return;
        }

        const auto NAME = std::to_string(*TARGET);
        if (carryWindow && Desktop::focusState()->window())
            (void)Config::Actions::moveToWorkspace(NAME, false);
        else
            (void)Config::Actions::changeWorkspace(NAME);

        const auto ARRIVED = MONITOR->m_activeWorkspace;
        if (ARRIVED && ARRIVED != ORIGIN) {
            const auto SIDE = sideOf(MONITOR, AXIS, STEP);
            settle(ORIGIN, {}, ARRIVED, SIDE, SIDE);
        }
    }

}
