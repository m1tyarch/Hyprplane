#!/usr/bin/env bash
# Builds hyprplane, runs the tests, installs the plugin and swaps it into the
# running Hyprland. Rerun after every Hyprland update: plugins are tied to the exact
# Hyprland build they were compiled against.
#
# The library is copied under a new name and renamed into place, so a running
# Hyprland that has the old file mapped keeps working until it reloads.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
DEST="$HOME/.local/lib/hyprplane"

cmake -S "$ROOT" -B "$ROOT/build" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo >/dev/null
ninja -C "$ROOT/build" >/dev/null
ctest --test-dir "$ROOT/build" --output-on-failure >/dev/null

mkdir -p "$DEST"
cp "$ROOT/build/libhyprplane.so" "$DEST/.libhyprplane.so.new"
mv -f "$DEST/.libhyprplane.so.new" "$DEST/libhyprplane.so"

echo "installed $DEST/libhyprplane.so"

# Hyprland never reloads a plugin it already has loaded, and the config may
# already call functions only the new build has. Swap it in now.
if [ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]; then
    if hyprctl plugin list | grep -q '^Plugin hyprplane'; then
        hyprctl plugin unload "$DEST/libhyprplane.so" >/dev/null
    fi
    hyprctl plugin load "$DEST/libhyprplane.so" >/dev/null
    echo "reloaded in the running Hyprland"
fi
