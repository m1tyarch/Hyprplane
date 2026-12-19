# Hyprplane

Numbered Hyprland workspaces as one plane of rows and columns, with touchpad
swipes that follow your fingers along both axes.

Hyprland's own workspace swipe moves only along one axis, chosen globally by
the animation style, and only to the workspace whose number is one higher or
lower. On a grid of workspaces that means horizontal swipes spill into the next
row and vertical swipes are not possible at all. hyprplane gives every axis its
own swipe: swipe halfway up and you see half of this row and half of the one
below; let go and it slides on from where your fingers left it.

![Two axes: a swipe right goes from the hills to the sea, a swipe down from day to night](media/axes.webp)

Two axes: sideways changes the place, down changes the time of day.

![A slow swipe stops halfway between day and night, rocks back and forth, then settles on night](media/follow.webp)

Follows your fingers 1:1. Stop halfway and the plane waits.

![A swipe past the last workspace pulls it a little way and it springs back](media/edge.webp)

At the edge the plane gives like rubber and springs back.

![The overview: six workspaces as a matrix of tiles, the selection moving across them](media/overview.webp)

Overview: the whole matrix at once.

The windows in these clips come from [`dev/demo`](dev/demo): painted scenes,
places as columns and times of day as rows.

- 1:1 swipes horizontally and vertically, with the same distance, cancel ratio
  and flick speed as Hyprland's `gestures:workspace_swipe_*` settings
- keyboard and mouse moves with the same rules, sliding along their own axis
- the plane grows on demand: an empty workspace opens only next to one with
  windows, and from an empty workspace you can only reach one with windows
- dead ends give like rubber: a swipe past the edge of the plane moves the
  workspace a little, harder the further you pull, and it springs back on
  release
- swipes can settle on their own curve (`swipe_curve`, e.g. a spring), so they
  feel physical while keys and wheel keep Hyprland's workspace animation
- dead ends can also glow (`dead_end_glow`): that edge of the screen lights up
  in your border accent colour, as hard as you pull, while a key is held, or
  as a short pulse for a wheel step. The glow shows on an empty workspace,
  where the rubber band does not: the wallpaper never moves.
- a separate row for an external monitor; when that monitor is unplugged,
  its row's windows move into free workspaces of row 1 (from the left), so
  nothing is left where you cannot reach it
- a swipe off the edge of the plane toward another monitor (one whose edge
  touches this one's) moves focus there, as hard a swipe as a workspace move
  takes; the workspace springs back like at any dead end. While you pull, an
  arrow in the gap points to that monitor with a ring filling around it; once
  letting go would cross, the disc fills with your border accent, the arrow
  turns into a check and the disc gives a small pop (`cross_hint`). On
  letting go the workspace you land on gives a short kick the way you went,
  so you see where you are; `hl.plugin.hyprplane.kick("up")` gives the same
  kick from your own config (e.g. after a key switches monitors). A key or
  wheel step into a dead end nudges the workspace and springs it back
- an overview (`hl.plugin.hyprplane.overview()`, bind it to a key): every
  workspace at once as a matrix of frosted tiles, each window in them a card
  with its app's icon (from the GTK icon theme) and title,
  the external monitor's row set apart above, over the dimmed wallpaper;
  other monitors show just their wallpaper meanwhile. It zooms out of the
  workspace you are on and back into the one you pick. A pinch
  (`gesture({ fingers = 4, axis = "pinch" })`) drives that zoom 1:1: fingers
  together to open, apart to go into the selected workspace. Arrow keys and Enter, a
  click or hover, Escape or the key again to close. Ctrl+arrows move the
  selected workspace one cell over, trading places (all windows) with the
  one there, the tiles gliding to their new places. Delete takes the selected
  workspace away: its tile sinks and fades, its windows are asked to close,
  and the rest of its row closes up (unless a window stays, asking to save)
- a peek at a status bar that keeps out of sight
  (`gesture({ fingers = 4, axis = "peek" })`): fingers swiping down draw it
  down with them for as long as they stay on the touchpad. The bar is told
  over `$XDG_RUNTIME_DIR/top-bar-vol.fifo`: `peek <0..1>` while pulling,
  `peek end` on letting go; any bar reading those lines can take part
- no hooks into Hyprland internals: it registers an ordinary gesture and drives
  the same workspace render offsets Hyprland's swipe uses

Built for and tested with Hyprland 0.57.2 and its Lua config.

## Layout

| Row | Workspaces | Notes |
| --- | --- | --- |
| 0 | 1001, 1002, ... | external monitor; horizontal only (vertical swipes cross to the other monitor) |
| 1 | 1, 2, ... | |
| 2 | 101, 102, ... | |
| N | (N − 1) × 100 + column | |

The stride (100) and the external base (1000) are configurable.

## Install

Needs the Hyprland headers (shipped with the Arch `hyprland` package), CMake and
Ninja.

```sh
./install.sh
```

It builds the plugin, runs the tests, installs it to
`~/.local/lib/hyprplane/libhyprplane.so` and swaps it into the running
Hyprland. **Run it again after every Hyprland update**: a plugin only loads
into the exact Hyprland build it was compiled against.

## Configure

```lua
-- optional: a spring for swipes (see swipe_curve below)
hl.curve("wsSwipe", { type = "spring", stiffness = 700, damping = 45, mass = 1 })

hl.plugin.load(os.getenv("HOME") .. "/.local/lib/hyprplane/libhyprplane.so")

if hl.plugin.hyprplane then
    hl.plugin.hyprplane.setup({
        row_stride = 100,       -- row N starts at (N - 1) * row_stride + 1
        external_base = 1000,   -- row 0 is external_base + 1, + 2, ...
        max_rows = 4,
        max_cols = 10,
        grow_one_step = true,   -- no moving from one empty workspace to another
        dead_end_glow = true,   -- light the edge you cannot move past
        cross_hint = true,      -- arrow-to-check when a swipe crosses monitors
        swipe_curve = "wsSwipe", -- hl.curve a swipe settles with (default: Hyprland's)
    })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "horizontal" })
    hl.plugin.hyprplane.gesture({ fingers = 3, axis = "vertical" })
    hl.plugin.hyprplane.gesture({ fingers = 4, axis = "pinch" })
    hl.bind("SUPER + TAB", function() hl.plugin.hyprplane.overview() end)

    hl.bind("SUPER + left", function() hl.plugin.hyprplane.move("left") end)
    hl.bind("SUPER + CTRL + left", function() hl.plugin.hyprplane.move_window("left") end)
end
```

The config runs once before the plugin is loaded, so guard the calls with
`if hl.plugin.hyprplane` and keep a fallback in the `else` branch if you want
one. When the plugin loads it reloads the config, and the calls take effect.

`move` and `move_window` take `"left"`, `"right"`, `"up"` or `"down"`. While a
special workspace is open, a move closes it instead. `move_window` takes the
focused window along and may go past the one-empty-step limit.

## How it works

| File | Role |
| --- | --- |
| `src/grid.*` | the plane model: IDs ↔ cells, neighbours, bounds, growth. No Hyprland dependency; tested in `tests/` |
| `src/swipe.*` | the gesture: one instance per axis, registered in Hyprland's trackpad gesture registry |
| `src/navigate.*` | keyboard and mouse moves |
| `src/slide.*` | the one animation: two workspaces sliding past each other along an axis |
| `src/glow.*` | the dead-end glow, drawn after windows and before the bar |
| `src/workspaces.*` | the bridge between the model and Hyprland's workspaces |
| `src/main.cpp` | plugin entry, Lua API |
| `src/debug.*` | a synthetic touchpad for testing |

## Develop

```sh
cmake -S . -B build -G Ninja && ninja -C build && ctest --test-dir build
```

A nested Hyprland does not receive touchpad gestures, so the plugin has a
synthetic touchpad, enabled only when Hyprland starts with `HYPRPLANE_DEBUG=1`:

```sh
dev/nested.sh &                                   # nested Hyprland with build/libhyprplane.so
dev/scene.sh <instance> "2:#a03030" "102:#3050b0" # labelled windows on workspaces
hyprctl -i <instance> hyprplane-swipe begin 3
hyprctl -i <instance> hyprplane-swipe move 0 -150 30   # dx dy [steps]
WAYLAND_DISPLAY=wayland-2 grim halfway.png
hyprctl -i <instance> hyprplane-swipe end
```

Never load a build straight from `build/` into your main session: the linker
rewrites the file in place, under a running Hyprland. `install.sh` installs a
copy atomically.

## Limits

- Hyprland 0.57 with the Lua config. Internal APIs change between releases;
  a new Hyprland may need code changes, not just a rebuild.
- One swipe distance for both axes, although a touchpad is shorter than it is wide.

## License

BSD 3-Clause, see [LICENSE](LICENSE).
