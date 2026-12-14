-- Config for a nested Hyprland session used to test hyprplane.
-- Run via dev/nested.sh, never as the main session config.

hl.monitor({ output = "", mode = "1280x720", position = "auto", scale = 1 })

hl.config({
    general = { gaps_in = 0, gaps_out = 0, border_size = 0 },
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

hl.plugin.load(os.getenv("HYPRPLANE_SO"))

if hl.plugin.hyprplane then
    hl.plugin.hyprplane.setup({ max_rows = 4, max_cols = 10 })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "horizontal" })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "vertical" })
end
