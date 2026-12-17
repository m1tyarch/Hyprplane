// A synthetic touchpad for testing without fingers, for example in a nested
// Hyprland session, whose backend does not forward touchpad gestures.
// It feeds the same events a real swipe produces into Hyprland's gesture
// registry, so routing by finger count and axis is exercised too.
//
// Enabled only when Hyprland starts with HYPRPLANE_DEBUG=1:
//   hyprctl hyprplane-swipe begin 3
//   hyprctl hyprplane-swipe move 0 -150 30     (dx dy [steps])
//   hyprctl hyprplane-swipe end
//   hyprctl hyprplane-swipe key left           (a key press whose bind moves left)
//   hyprctl hyprplane-swipe keyup              (its release)
//   hyprctl hyprplane-swipe curve              (curves of the workspaces' slides)
//   hyprctl hyprplane-swipe pinch 4 1 0.8 0.6  (a pinch: fingers, then its scales; "end" or "cancel" last to lift)

#include "debug.hpp"
#include "navigate.hpp"
#include "overview.hpp"
#include "rehome.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/input/trackpad/TrackpadGestures.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/state/WorkspaceState.hpp>

#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace {

    uint32_t g_fingers = 0;

    constexpr uint32_t FAKE_KEYCODE = 105; // KEY_LEFT; any code works

    void emitKey(wl_keyboard_key_state state) {
        Event::SCallbackInfo info;
        Event::bus()->m_events.input.keyboard.key.emit(IKeyboard::SKeyEvent{.timeMs = 0, .keycode = FAKE_KEYCODE, .updateMods = false, .state = state}, info);
    }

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

        // The order Hyprland uses for a real key: the key event first, then the bind.
        if (words.size() >= 3 && words[1] == "key") {
            const auto DIRECTION = hyprplane::directionFrom(words[2]);
            if (!DIRECTION)
                return "unknown direction";
            emitKey(WL_KEYBOARD_KEY_STATE_PRESSED);
            hyprplane::navigate(*DIRECTION, false);
            return "ok";
        }

        if (words.size() >= 2 && words[1] == "keyup") {
            emitKey(WL_KEYBOARD_KEY_STATE_RELEASED);
            return "ok";
        }

        // A pinch through Hyprland's registry, as libinput would send it.
        if (words.size() >= 4 && words[1] == "pinch") {
            const auto FINGERS = uint32_t(std::stoul(words[2]));
            g_pTrackpadGestures->gestureBegin(IPointer::SPinchBeginEvent{.timeMs = 0, .fingers = FINGERS});
            for (size_t i = 3; i < words.size(); i++) {
                if (words[i] == "end" || words[i] == "cancel") {
                    g_pTrackpadGestures->gestureEnd(IPointer::SPinchEndEvent{.timeMs = 0, .cancelled = words[i] == "cancel"});
                    break;
                }
                g_pTrackpadGestures->gestureUpdate(IPointer::SPinchUpdateEvent{.timeMs = 0, .fingers = FINGERS, .delta = {}, .scale = std::stod(words[i]), .rotation = 0});
            }
            return hyprplane::overview::isOpen() ? "open" : "closed";
        }

        if (words.size() >= 2 && words[1] == "overview") {
            hyprplane::overview::toggle();
            return hyprplane::overview::isOpen() ? "open" : "closed";
        }

        if (words.size() >= 2 && words[1] == "tiles")
            return hyprplane::overview::describe();

        // A key as the overview would take it: an evdev code, e.g. 105 left, 28 enter, 1 esc; "ctrl" after it holds Ctrl.
        if (words.size() >= 3 && words[1] == "press") {
            hyprplane::overview::press(uint32_t(std::stoul(words[2])), words.size() >= 4 && words[3] == "ctrl");
            return hyprplane::overview::isOpen() ? "open" : "closed";
        }

        // What unplugging the external monitor does to its row's windows.
        if (words.size() >= 2 && words[1] == "rehome") {
            hyprplane::rehome::now();
            return "ok";
        }

        // A left click at a global point, as the overview would take it.
        if (words.size() >= 4 && words[1] == "click") {
            hyprplane::overview::clickAt({std::stod(words[2]), std::stod(words[3])});
            return hyprplane::overview::isOpen() ? "open" : "closed";
        }

        if (words.size() >= 2 && words[1] == "curve") {
            std::string out;
            for (const auto& workspace : State::Workspace::state()->workspaces()) {
                if (const auto WORKSPACE = workspace.lock())
                    out += std::to_string(WORKSPACE->numberedID().value_or(-1)) + " " + WORKSPACE->m_renderOffset->getBezierName() + " x=" + std::to_string(WORKSPACE->m_renderOffset->value().x) + (WORKSPACE->m_renderOffset->isBeingAnimated() ? " animating" : "") + "\n";
            }
            return out;
        }

        return "usage: hyprplane-swipe begin <fingers> | move <dx> <dy> [steps] | end | key <direction> | keyup | overview | press <keycode> | click <x> <y> | curve | pinch <fingers> <scale>... [end|cancel]";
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
