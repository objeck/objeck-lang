#!/bin/sh
# Build and run Checkers. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# "build" compiles without running; any other argument is passed to the game.
set -e
cd "$(dirname "$0")"
SRC=checkers_engine.obs,checkers_game.obs,checkers_ai.obs,checkers_logic.obs,checkers_draw.obs,checkers_chars.obs,checkers_fx.obs,checkers_music.obs,checkers_audio.obs,checkers.obs
OUT="${TMPDIR:-/tmp}/checkers.obe"
obc -src "$SRC" -lib sdl2,sdl_game,ai,json,collect -dest "$OUT"
if [ "${1:-}" = "build" ]; then exit 0; fi
exec obr "$OUT" "$@"
