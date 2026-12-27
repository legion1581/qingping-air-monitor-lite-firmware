#!/bin/bash
# Builds the bots into $1. The games are compiled as they are; only draw() is wrapped, so
# the host knows which state a game is in.
set -e
cd "$(dirname "$0")"; C=../../components; O=$1; mkdir -p "$O"; n=0
for g in games:game_run ball:game_ball road:game_road sky:game_sky bubble:game_bubble sling:game_sling; do
  f=${g%%:*}; fn=${g##*:}; n=$((n+1))
  sed -E 's/^(static void draw\(state_t st.*\{)$/int g_state;\n\1\n  g_state = (int)st;/' $C/ui/$f.c > "$O/$f.host.c"
  gcc -std=gnu11 -Wall -Wextra -Wno-unused -O2 -DGAME=$n -DFN=$fn -DGAME_FILE="\"$O/$f.host.c\"" -Istubs -I$C/ui -I$C/gfx -I$C/touch \
    games_host.c $C/ui/gamefx.c $C/gfx/gfx.c $C/gfx/fonts.c $C/gfx/vfont.c -lm -o "$O/$f" &
done
wait
