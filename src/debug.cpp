// A synthetic touchpad for testing without fingers, for example in a nested
// Hyprland session, whose backend does not forward touchpad gestures.
// It feeds the same events a real swipe produces into Hyprland's gesture
// registry, so routing by finger count and axis is exercised too.
//
// Enabled only when Hyprland starts with HYPRPLANE_DEBUG=1:
//   hyprctl hyprplane-swipe begin 3
//   hyprctl hyprplane-swipe move 0 -150 30     (dx dy [steps])
//   hyprctl hyprplane-swipe end

#include "debug.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/managers/input/trackpad/TrackpadGestures.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>

#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace {

    uint32_t g_fingers = 0;

    std::string run(const std::string& command) {
        std::istringstream       in(command);
        std::vector<std::string> words;
        for (std::string w; in >> w;)
            words.push_back(w);

        // words[0] is the command name itself.
        if (words.size() >= 3 && words[1] == "begin") {
            g_fingers = uint32_t(std::stoul(words[2]));
            g_pTrackpadGestures->gestureBegin(IPointer::SSwipeBeginEvent{.timeMs = 0, .fingers = g_fingers});
            return "ok";
        }

        if (words.size() >= 4 && words[1] == "move") {
            const double DX    = std::stod(words[2]);
            const double DY    = std::stod(words[3]);
            const int    STEPS = words.size() >= 5 ? std::max(1, std::stoi(words[4])) : 1;
            for (int i = 0; i < STEPS; i++)
                g_pTrackpadGestures->gestureUpdate(IPointer::SSwipeUpdateEvent{.timeMs = 0, .fingers = g_fingers, .delta = {DX / STEPS, DY / STEPS}});
            return "ok";
        }

        if (words.size() >= 2 && words[1] == "end") {
            g_pTrackpadGestures->gestureEnd(IPointer::SSwipeEndEvent{.timeMs = 0, .cancelled = false});
            return "ok";
        }

        return "usage: hyprplane-swipe begin <fingers> | move <dx> <dy> [steps] | end";
    }

}

void hyprplane::registerDebugCommands(HANDLE handle) {
    const char* FLAG = std::getenv("HYPRPLANE_DEBUG");
    if (!FLAG || std::string{FLAG} != "1")
        return;

    HyprlandAPI::registerHyprCtlCommand(handle,
                                        IPC::Socket1::SCommand{
                                            .name    = "hyprplane-swipe",
                                            .match   = IPC::Socket1::COMMAND_MATCH_PREFIX,
                                            .handler =
                                                [](const IPC::Socket1::SRequest& r) {
                                                    // An exception here would take the compositor down with it.
                                                    try {
                                                        return IPC::Socket1::SResponse{run(r.command)};
                                                    } catch (const std::exception& e) { return IPC::Socket1::SResponse{std::string{"error: "} + e.what()}; }
                                                },
                                        });
}
