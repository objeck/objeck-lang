#!/bin/sh
# Build and run Choplifter GL. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# An argument picks a mode: demo (an autopilot flies it), or a city number 1-6.
set -e
cd "$(dirname "$0")"
SRC=choplifter.obs,kit.obs,city.obs,world.obs,chopper.obs,sound.obs,fx.obs,actors.obs,story.obs
OUT="${TMPDIR:-/tmp}/choplifter.obe"
obc -src "$SRC" -lib sdl2,sdl_gl,collect -dest "$OUT"
exec obr "$OUT" "$@"
