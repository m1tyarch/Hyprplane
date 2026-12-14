// hyprplane: numbered workspaces as one plane of rows and columns, with 1:1
// touchpad swipes along both axes.
//
// Lua API (available once the plugin is loaded):
//   hl.plugin.hyprplane.gesture({ fingers = 3, axis = "horizontal" | "vertical" })

#include "debug.hpp"
#include "settings.hpp"
#include "swipe.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/config/lua/bindings/LuaBindingsInternal.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/input/trackpad/TrackpadGestures.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>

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
        if (!AXIS || (*AXIS != "horizontal" && *AXIS != "vertical"))
            return Internal::configError(L, "hyprplane.gesture: \"axis\" must be \"horizontal\" or \"vertical\"");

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

    HyprlandAPI::addLuaFunction(g_handle, "hyprplane", "gesture", luaGesture);

    hyprplane::registerDebugCommands(g_handle);

    // A reload empties Hyprland's gesture registry before the config runs again.
    static auto PRERELOAD = Event::bus()->m_events.config.preReload.listen([] { g_registrations.clear(); });

    // The config ran before this function existed; run it again so its
    // hl.plugin.hyprplane calls take effect.
    HyprlandAPI::reloadConfig();

    return {"hyprplane", "Workspaces as a plane, with 1:1 swipes along both axes", "m1tya", "0.1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    for (const auto& r : g_registrations)
        (void)g_pTrackpadGestures->removeGesture(r.fingers, r.direction, Input::HL_MODIFIER_NONE, 1.F, false);
    g_registrations.clear();
}
