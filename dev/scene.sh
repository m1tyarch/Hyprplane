#!/usr/bin/env bash
# Fills the nested session with labelled windows so screenshots show which
# workspace is where. Usage: dev/scene.sh <instance> <ws>:<colour> ...
set -euo pipefail
I="$1"; shift
LABEL="$(cd "$(dirname "$0")" && pwd)/label.sh"
d() { hyprctl -i "$I" dispatch "$1" >/dev/null; }
for spec in "$@"; do
    ws="${spec%%:*}"; colour="${spec#*:}"
    d "hl.dsp.focus({ workspace = $ws })"
    before=$(hyprctl -i "$I" clients | grep -c '^Window' || true)
    d "hl.dsp.exec_cmd('kitty -o font_size=90 -o background=$colour -o foreground=#ffffff $LABEL $ws')"
    for _ in $(seq 1 40); do
        now=$(hyprctl -i "$I" clients | grep -c '^Window' || true)
        [ "$now" -gt "$before" ] && break
        sleep 0.1
    done
done
