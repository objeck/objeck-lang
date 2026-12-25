#!/bin/sh
# Test Let Cord on Linux or macOS. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# Runs the headless tests, then compiles the whole game. No window or sound device is needed.
# "stats" plays longer matches and prints a table for each surface.
set -e
cd "$(dirname "$0")"
GAME=../../examples/let_cord
SIM=tests.obs,$GAME/math.obs,$GAME/court.obs,$GAME/data.obs,$GAME/ball.obs,$GAME/input.obs,$GAME/player.obs,$GAME/score.obs,$GAME/shot.obs,$GAME/match.obs,$GAME/computer.obs,$GAME/tour.obs,$GAME/motion.obs
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "== compiling the tests"
obc -src "$SIM" -dest "$WORK/tests.obe"

echo "== running the tests"
obr "$WORK/tests.obe" "$@"

echo "== compiling the game"
TMPDIR="$WORK" sh "$GAME/play.sh" build

echo "== Let Cord: all checks passed"
