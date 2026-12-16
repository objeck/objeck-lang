#!/bin/sh
# Copy the games listed in programs/examples/games.txt into a deploy tree and build each one
# from the packaged copy with that tree's own compiler. deploy_posix.sh and the other POSIX
# deploy scripts call this; ship_games.cmd is the Windows half.
#
# usage, from the repository root: ship_games.sh <deploy_dir>
set -u
deploy="$1"
source_dir=programs/examples
games_dir="$deploy/examples/games"

failed() {
  echo "============================================================"
  echo " ERROR: $1 - aborting deploy"
  echo "============================================================"
  exit 1
}

[ -s "$source_dir/games.txt" ] || failed "games.txt is missing or empty"
count=0
mkdir -p "$games_dir"
while IFS= read -r line || [ -n "$line" ]; do
  file=$(printf '%s' "$line" | tr -d '\r')
  case "$file" in ''|'#'*) continue ;; esac
  mkdir -p "$games_dir/$(dirname "$file")"
  cp "$source_dir/$file" "$games_dir/$file" || failed "could not copy the game file $file"
  count=$((count + 1))
done < "$source_dir/games.txt"
[ "$count" -gt 0 ] || failed "games.txt names no files"

deploy_abs=$(cd "$deploy" && pwd) || failed "no deploy tree at $deploy"
for game in checkers draughts lifter_one; do
  chmod +x "$games_dir/$game/play.sh"
  PATH="$deploy_abs/bin:$PATH" OBJECK_LIB_PATH="$deploy_abs/lib" \
    sh "$games_dir/$game/play.sh" build || failed "the packaged game $game does not build"
done
echo "games verified: checkers, draughts and lifter_one build from $games_dir"
