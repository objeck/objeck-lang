#!/bin/sh
# Build and run Lifter One. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# An argument picks a mode: demo (an autopilot flies it), tour (it flies every
# city until closed), or a stop number 1-10.
set -e
cd "$(dirname "$0")"
SRC=lifter_one.obs,kit.obs,city.obs,world.obs,chopper.obs,sound.obs,fx.obs,actors.obs,story.obs,locals.obs,music.obs,life.obs,collide.obs,boss.obs
OUT="${TMPDIR:-/tmp}/lifter_one.obe"
obc -src "$SRC" -lib sdl2,sdl_gl,collect -dest "$OUT"
if [ "${1:-}" = "build" ]; then exit 0; fi
exec obr "$OUT" "$@"
