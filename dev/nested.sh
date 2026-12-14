#!/usr/bin/env bash
# Starts a nested Hyprland in a window with the freshly built plugin loaded
# and the synthetic touchpad enabled. Close the window to stop it.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export HYPRPLANE_SO="$ROOT/build/libhyprplane.so"
export HYPRPLANE_DEBUG=1
exec Hyprland --config "$ROOT/dev/nested.lua"
