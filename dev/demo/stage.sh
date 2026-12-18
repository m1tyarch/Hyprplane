#!/usr/bin/env bash
# Sets the stage for recording the demo, and clears it again.
#
#   dev/demo/stage.sh up     paintings on 1-3 (day) and 101-103 (night),
#                            notifications paused, focus on workspace 1
#   dev/demo/stage.sh down   paintings closed, notifications back
#
# For the overview each painting gets a .desktop file in
# ~/.local/share/applications whose icon is the painting itself; down
# removes them again.
#
# Refuses to start while any of those workspaces holds a window of yours.
set -euo pipefail

PROPS="$(cd "$(dirname "$0")" && pwd)/props.py"
CLASS="io.github.m1tyarch.hyprplane.demo"
PLACES=(hills sea peaks)
ICONS="${XDG_CACHE_HOME:-$HOME/.cache}/hyprplane/demo-icons"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
d() { hyprctl dispatch "$1" >/dev/null; }

count_props() {
    hyprctl clients -j | python3 -c "import json,sys; print(sum(c['class'].startswith('$CLASS.') for c in json.load(sys.stdin)))"
}

up() {
    busy=$(hyprctl clients -j | python3 -c "
import json, sys
for c in json.load(sys.stdin):
    if c['workspace']['id'] in (1, 2, 3, 101, 102, 103) and not c['class'].startswith('$CLASS.'):
        print(f\"  workspace {c['workspace']['id']}: {c['class']} — {c['title'][:50]}\")
")
    if [ -n "$busy" ]; then
        echo "These workspaces must be empty first:" >&2
        echo "$busy" >&2
        exit 1
    fi
    mkdir -p "$ICONS" "$APPS"
    python3 "$PROPS" --icons "$ICONS"
    for time in day night; do
        for place in "${PLACES[@]}"; do
            printf '[Desktop Entry]\nType=Application\nName=%s\nIcon=%s\nExec=python3 %s %s %s\nNoDisplay=true\n' \
                "${place^} · ${time^}" "$ICONS/$place-$time.png" "$PROPS" "$place" "$time" \
                > "$APPS/$CLASS.${place}_$time.desktop"
        done
    done
    for row in 0 1; do
        time=$([ $row = 0 ] && echo day || echo night)
        for col in 0 1 2; do
            ws=$((row * 100 + col + 1))
            before=$(count_props)
            d "hl.dsp.focus({ workspace = $ws })"
            d "hl.dsp.exec_cmd('python3 $PROPS ${PLACES[$col]} $time')"
            for _ in $(seq 1 50); do
                [ "$(count_props)" -gt "$before" ] && break
                sleep 0.1
            done
        done
    done
    command -v dunstctl >/dev/null && dunstctl set-paused true
    d "hl.dsp.focus({ workspace = 1 })"
    echo "Stage is set. Move the pointer out of sight before recording."
}

down() {
    pkill -f "python3 $PROPS" || true
    rm -f "$APPS/$CLASS".*.desktop
    command -v dunstctl >/dev/null && dunstctl set-paused false
    echo "Stage cleared."
}

case "${1:-}" in
    up) up ;;
    down) down ;;
    *) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
