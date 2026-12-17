// hyprplane: numbered workspaces as one plane of rows and columns, with 1:1
// touchpad swipes along both axes.
//
// Lua API (available once the plugin is loaded):
//   hl.plugin.hyprplane.setup({ row_stride = 100, external_base = 1000,
//                               max_rows = 4, max_cols = 10, grow_one_step = true,
//                               dead_end_glow = true, swipe_curve = "name" })
//   hl.plugin.hyprplane.gesture({ fingers = 3, axis = "horizontal" | "vertical" })
//   hl.plugin.hyprplane.gesture({ fingers = 4, axis = "pinch" })   (the overview)
//   hl.plugin.hyprplane.gesture({ fingers = 4, axis = "peek" })    (the bar, while held)
//   hl.plugin.hyprplane.move("left" | "right" | "up" | "down")
//   hl.plugin.hyprplane.move_window("left" | "right" | "up" | "down")
//   hl.plugin.hyprplane.overview()   -- open or close the overview

#include "debug.hpp"
#include "glow.hpp"
#include "hint.hpp"
#include "navigate.hpp"
#include "overview.hpp"
#include "pinch.hpp"
#include "peek.hpp"
#include "kick.hpp"
#include "rehome.hpp"
#include "settings.hpp"
#include "slide.hpp"
#include "swipe.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/lua/bindings/LuaBindingsInternal.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/input/trackpad/TrackpadGestures.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>

#include <lua.h>

#include <string>
#include <vector>

namespace {

    HANDLE g_handle = nullptr;

    // Every gesture this plugin put in Hyprland's registry. Their code lives
    // in this library, so they must leave the registry before it is unloaded.
    struct SRegistration {
        size_t                    fingers;
        eTrackpadGestureDirection direction;
    };
    std::vector<SRegistration> g_registrations;

    int luaGesture(lua_State* L) {
        namespace Internal = Config::Lua::Bindings::Internal;

        if (!lua_istable(L, 1))
            return Internal::configError(L, "hyprplane.gesture: expected a table { fingers, axis }");

        const auto FINGERS = Internal::tableOptNum(L, 1, "fingers");
        const auto AXIS    = Internal::tableOptStr(L, 1, "axis");

        if (!FINGERS || *FINGERS < 2 || *FINGERS > 5)
            return Internal::configError(L, "hyprplane.gesture: \"fingers\" must be a number from 2 to 5");
        if (!AXIS || (*AXIS != "horizontal" && *AXIS != "vertical" && *AXIS != "pinch" && *AXIS != "peek"))
            return Internal::configError(L, "hyprplane.gesture: \"axis\" must be \"horizontal\", \"vertical\", \"pinch\" or \"peek\"");

        if (*AXIS == "peek") {
            const auto COUNT  = size_t(*FINGERS);
            const auto RESULT = g_pTrackpadGestures->addGesture(makeUnique<hyprplane::CBarPeekGesture>(), COUNT, TRACKPAD_GESTURE_DIR_DOWN, Input::HL_MODIFIER_NONE, 1.F, false);
            if (!RESULT)
                return Internal::configError(L, "hyprplane.gesture: {}", RESULT.error());
            g_registrations.push_back({.fingers = COUNT, .direction = TRACKPAD_GESTURE_DIR_DOWN});
            return 0;
        }

        if (*AXIS == "pinch") {
            const auto COUNT  = size_t(*FINGERS);
            const auto RESULT = g_pTrackpadGestures->addGesture(makeUnique<hyprplane::COverviewPinchGesture>(), COUNT, TRACKPAD_GESTURE_DIR_PINCH, Input::HL_MODIFIER_NONE, 1.F, false);
            if (!RESULT)
                return Internal::configError(L, "hyprplane.gesture: {}", RESULT.error());
            g_registrations.push_back({.fingers = COUNT, .direction = TRACKPAD_GESTURE_DIR_PINCH});
            return 0;
        }

        const auto AXIS_VALUE = *AXIS == "horizontal" ? hyprplane::Axis::Horizontal : hyprplane::Axis::Vertical;
        const auto DIRECTION  = *AXIS == "horizontal" ? TRACKPAD_GESTURE_DIR_HORIZONTAL : TRACKPAD_GESTURE_DIR_VERTICAL;
        const auto COUNT      = size_t(*FINGERS);

        const auto RESULT =
            g_pTrackpadGestures->addGesture(makeUnique<hyprplane::CPlaneSwipeGesture>(AXIS_VALUE), COUNT, DIRECTION, Input::HL_MODIFIER_NONE, 1.F, false);
        if (!RESULT)
            return Internal::configError(L, "hyprplane.gesture: {}", RESULT.error());

        g_registrations.push_back({.fingers = COUNT, .direction = DIRECTION});
        return 0;
    }

    int luaSetup(lua_State* L) {
        namespace Internal = Config::Lua::Bindings::Internal;

        if (!lua_istable(L, 1))
            return Internal::configError(L, "hyprplane.setup: expected a table");

        auto        next   = hyprplane::SSettings{};
        const auto  NUMBER = [&](const char* field, int& into, int min, int max) -> bool {
            const auto VALUE = Internal::tableOptNum(L, 1, field);
            if (!VALUE)
                return true;
            if (*VALUE < min || *VALUE > max)
                return false;
            into = int(*VALUE);
            return true;
        };

        if (!NUMBER("row_stride", next.scheme.rowStride, 10, 100000))
            return Internal::configError(L, "hyprplane.setup: \"row_stride\" must be from 10 to 100000");
        if (!NUMBER("external_base", next.scheme.externalBase, 1, 1000000))
            return Internal::configError(L, "hyprplane.setup: \"external_base\" must be from 1 to 1000000");
        if (!NUMBER("max_rows", next.bounds.maxRows, 1, 100))
            return Internal::configError(L, "hyprplane.setup: \"max_rows\" must be from 1 to 100");
        if (!NUMBER("max_cols", next.bounds.maxCols, 1, next.scheme.rowStride - 1))
            return Internal::configError(L, "hyprplane.setup: \"max_cols\" must be from 1 to row_stride - 1");
        if (const auto GROW = Internal::tableOptBool(L, 1, "grow_one_step"))
            next.bounds.growOneStep = *GROW;
        if (const auto GLOW = Internal::tableOptBool(L, 1, "dead_end_glow"))
            next.deadEndGlow = *GLOW;
        if (const auto HINT = Internal::tableOptBool(L, 1, "cross_hint"))
            next.crossHint = *HINT;
        if (const auto CURVE = Internal::tableOptStr(L, 1, "swipe_curve"))
            next.swipeCurve = *CURVE;

        hyprplane::settings() = next;
        return 0;
    }

    int luaMove(lua_State* L, bool carryWindow) {
        namespace Internal = Config::Lua::Bindings::Internal;

        const char* NAME      = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
        const auto  DIRECTION = NAME ? hyprplane::directionFrom(NAME) : std::nullopt;
        if (!DIRECTION)
            return Internal::configError(L, "hyprplane.move: expected \"left\", \"right\", \"up\" or \"down\"");

        hyprplane::navigate(*DIRECTION, carryWindow);
        return 0;
    }

    // kick("up"): the focused monitor's workspace gets the kick a swipe
    // crossing that way gives; for the config's own monitor switching.
    int luaKick(lua_State* L) {
        namespace Internal = Config::Lua::Bindings::Internal;
        const char* NAME      = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
        const auto  DIRECTION = NAME ? hyprplane::directionFrom(NAME) : std::nullopt;
        if (!DIRECTION)
            return Internal::configError(L, "hyprplane.kick: expected \"left\", \"right\", \"up\" or \"down\"");
        using enum hyprplane::Direction;
        const Vector2D WAY = *DIRECTION == Left ? Vector2D{-1.0, 0.0} : *DIRECTION == Right ? Vector2D{1.0, 0.0} : *DIRECTION == Up ? Vector2D{0.0, -1.0} : Vector2D{0.0, 1.0};
        hyprplane::kick::give(Desktop::focusState()->monitor(), WAY);
        return 0;
    }

    int luaOverview(lua_State* L) {
        hyprplane::overview::toggle();
        return 0;
    }

    int luaMoveFocus(lua_State* L) {
        return luaMove(L, false);
    }

    int luaMoveWindow(lua_State* L) {
        return luaMove(L, true);
    }

}

hyprplane::SSettings& hyprplane::settings() {
    static SSettings instance;
    return instance;
}

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    g_handle = handle;

    const std::string HASH        = __hyprland_api_get_hash();
    const std::string CLIENT_HASH = __hyprland_api_get_client_hash();
    if (HASH != CLIENT_HASH) {
        HyprlandAPI::addNotification(g_handle, "[hyprplane] Built for a different Hyprland. Rebuild the plugin.", CHyprColor{1.0, 0.2, 0.2, 1.0}, 8000);
        throw std::runtime_error("[hyprplane] version mismatch");
    }

    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "setup", luaSetup);
    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "gesture", luaGesture);
    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "move", luaMoveFocus);
    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "move_window", luaMoveWindow);
    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "overview", luaOverview);
    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "kick", luaKick);

    hyprplane::registerDebugCommands(g_handle);
    hyprplane::glow::init();
    hyprplane::hint::init();
    hyprplane::overview::init();
    hyprplane::kick::init();
    hyprplane::rehome::init();

    // A reload empties Hyprland's gesture registry before the config runs again.
    static auto PRERELOAD = Event::bus()->m_events.config.preReload.listen([] {
        g_registrations.clear();
        hyprplane::settings() = {}; // a setup() call removed from the config must not linger
    });

    // The config ran before this function existed; run it again so its
    // hl.plugin.hyprplane calls take effect.
    HyprlandAPI::reloadConfig();

    return {"hyprplane", "Workspaces as a plane, with 1:1 swipes along both axes", "m1tyarch", "0.1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    hyprplane::kick::shutdown();
    hyprplane::rehome::shutdown();
    hyprplane::overview::shutdown();
    hyprplane::glow::shutdown();
    hyprplane::hint::shutdown();
    hyprplane::shutdown();
    for (const auto& r : g_registrations)
        (void)g_pTrackpadGestures->removeGesture(r.fingers, r.direction, Input::HL_MODIFIER_NONE, 1.F, false);
    g_registrations.clear();
}
