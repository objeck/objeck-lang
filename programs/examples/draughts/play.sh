#!/bin/sh
# Build and run Draughts Arena. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# An argument previews one part: kings, win, lose, finish, auto.
set -e
cd "$(dirname "$0")"
SHARED=../checkers/checkers_engine.obs,../checkers/checkers_music.obs,../checkers/checkers_audio.obs
SRC=arena.obs,rules.obs,computer.obs,settings.obs,sound.obs,shapes.obs,stage.obs,piece.obs,costumes.obs,army.obs,crowd.obs,announcer.obs,effects.obs,camera.obs,screens.obs
OUT="${TMPDIR:-/tmp}/draughts_arena.obe"
obc -src "$SRC,$SHARED" -lib sdl2,sdl_gl,collect -dest "$OUT"
if [ "${1:-}" = "build" ]; then exit 0; fi
exec obr "$OUT" "$@"
