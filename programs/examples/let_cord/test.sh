#!/bin/sh
# Test Let Cord on Linux or macOS. Needs obc and obr on PATH and OBJECK_LIB_PATH set.
# Runs the headless tests, then compiles the whole game. No window or sound device is needed.
# "stats" plays longer matches and prints a table for each surface.
set -e
cd "$(dirname "$0")"
SIM=tests.obs,math.obs,court.obs,data.obs,ball.obs,input.obs,player.obs,score.obs,shot.obs,match.obs,computer.obs,tour.obs,motion.obs
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "== compiling the tests"
obc -src "$SIM" -dest "$WORK/tests.obe"

echo "== running the tests"
obr "$WORK/tests.obe" "$@"

echo "== compiling the game"
TMPDIR="$WORK" sh ./play.sh build

echo "== Let Cord: all checks passed"
