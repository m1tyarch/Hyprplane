#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>

namespace hyprplane {

    // Registers the synthetic-touchpad hyprctl command if HYPRPLANE_DEBUG=1.
    void registerDebugCommands(HANDLE handle);

}
