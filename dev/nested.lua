-- Config for a nested Hyprland session used to test hyprplane.
-- Run via dev/nested.sh, never as the main session config.

hl.monitor({ output = "WAYLAND-1", mode = "1280x720", position = "0x0", scale = 1 })
-- A second output, right above the first like an external monitor over a
-- laptop, for crossing between monitors: hyprctl -i <instance> output create wayland
hl.monitor({ output = "WAYLAND-2", mode = "1280x720", position = "auto-up", scale = 1 })
hl.monitor({ output = "", mode = "1280x720", position = "auto", scale = 1 })

hl.config({
    general = { gaps_in = 0, gaps_out = 0, border_size = 0, col = { active_border = "rgba(33ccffee)" } },
    decoration = { rounding = 0 },
    gestures = {
        workspace_swipe_distance = 300,
        workspace_swipe_invert = true,
        workspace_swipe_min_speed_to_force = 30,
        workspace_swipe_cancel_ratio = 0.5,
        workspace_swipe_direction_lock = true,
        workspace_swipe_direction_lock_threshold = 10,
    },
    misc = { disable_hyprland_logo = true, disable_splash_rendering = true },
})

-- Same fade timing as the main config, so the edge glow looks the same.
hl.curve("easeOutExpo", { type = "bezier", points = { {0.16, 1}, {0.3, 1} } })
hl.animation({ leaf = "fadeIn",  enabled = true, speed = 1.5, bezier = "easeOutExpo" })
hl.animation({ leaf = "fadeOut", enabled = true, speed = 1.2, bezier = "easeOutExpo" })

hl.curve("wsSwipe", { type = "spring", stiffness = 700, damping = 45, mass = 1 })

hl.plugin.load(os.getenv("HYPRPLANE_SO"))

if hl.plugin.hyprplane then
    hl.plugin.hyprplane.setup({ max_rows = 4, max_cols = 10, swipe_curve = "wsSwipe" })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "horizontal" })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "vertical" })
    hl.plugin.hyprplane.gesture({ fingers = 4, axis = "pinch" })
    hl.plugin.hyprplane.gesture({ fingers = 4, axis = "peek" })
    for _, dir in ipairs({ "left", "right", "up", "down" }) do
        hl.bind("SUPER + " .. dir, function() hl.plugin.hyprplane.move(dir) end)
    end
end
