#!/bin/sh
# Shows a big workspace label inside a kitty window (used by dev/scene.sh).
printf '\n  %s' "$1"
exec sleep infinity
