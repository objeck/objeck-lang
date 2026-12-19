#!/bin/sh
# Build and run Let Cord. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# Arguments: demo (the computer plays both ends), or clay, hard, grass, carpet.
# "build" only compiles.
set -e
cd "$(dirname "$0")"
SRC=let_cord.obs,math.obs,court.obs,data.obs,ball.obs,input.obs,player.obs,score.obs,shot.obs,match.obs,computer.obs,tour.obs,shapes.obs,shaders.obs,motion.obs,figure.obs,lifelike.obs,stadium.obs,view.obs,hud.obs,sound.obs,controls.obs
OUT="${TMPDIR:-/tmp}/let_cord.obe"
obc -src "$SRC" -lib sdl2,sdl_gl,collect -dest "$OUT"
if [ "${1:-}" = "build" ]; then exit 0; fi
exec obr "$OUT" "$@"
