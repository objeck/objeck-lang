#!/bin/bash
# test_bash32_arrays.sh -- the optional-array pattern the release wrappers use, under `set -u`.
#
# bash before 4.4 (macOS ships 3.2 as /bin/bash) treats expanding an EMPTY array,
# "${arr[@]}", under `set -u` as an unbound variable. verify_platform.sh did that with its
# optional --baseline arguments, so on the Mac the judge call failed before Python ran and a
# passing regression log got a failed verdict. The safe idiom is ${arr[@]+"${arr[@]}"}.
#
# Run it on the Mac with:   /bin/bash --version; /bin/bash tools/cicd/test_bash32_arrays.sh
# (and on any other bash: bash tools/cicd/test_bash32_arrays.sh). Exit 0 = all checks pass.
#
# Which bash runs: the one that runs THIS script ($BASH). Every probe and the wrapper test below
# are started with that same executable by absolute path, so `/bin/bash tools/cicd/test_bash32_arrays.sh`
# on a Mac with a newer bash first on PATH still tests 3.2, not the newer one.
#
# Stock-macOS proof:   REQUIRE_BASH_32=1 /bin/bash tools/cicd/test_bash32_arrays.sh
# With REQUIRE_BASH_32=1 the script FAILS unless this is bash 3.x AND the unguarded control fails
# (the 3.2 behaviour reproduced); without it the control is informational (4.4+ accepts it).
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
fails=0
ok()  { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails + 1)); }

BASH_EXE="$BASH"
echo "bash $BASH_VERSION ($BASH_EXE)"
if [ "${REQUIRE_BASH_32:-}" = 1 ] && [ "${BASH_VERSINFO[0]}" != 3 ]; then
  bad "REQUIRE_BASH_32=1 but this is bash $BASH_VERSION, not 3.x"
fi

# 1. behaviour: each fragment must run under set -u with an empty and a non-empty array
run() { "$BASH_EXE" -uc "$1" 2>&1; }   # a fresh shell under the SAME bash, by absolute path
out=$(run 'a=(); set -- ${a[@]+"${a[@]}"}; echo $#')
[ "$out" = 0 ] && ok "guarded expansion of an empty array" || bad "empty array gave '$out'"
out=$(run 'a=(--baseline x); printf "<%s>" ${a[@]+"${a[@]}"}')
[ "$out" = "<--baseline><x>" ] && ok "guarded expansion of a filled array" || bad "filled array gave '$out'"
out=$(run 'a=("two words" b); printf "<%s>" ${a[@]+"${a[@]}"}')
[ "$out" = "<two words><b>" ] && ok "guarded expansion keeps elements with spaces whole" || bad "spaces split: $out"

# 2. control: the unguarded form. Informational: it must fail on bash 3.2 and may pass on 4.4+.
if run 'a=(); printf "<%s>" "${a[@]}"' >/dev/null 2>&1; then
  echo "  info the unguarded form works on this bash (4.4 or newer); it is the 3.2 behaviour this guards against"
  [ "${REQUIRE_BASH_32:-}" = 1 ] && bad "REQUIRE_BASH_32=1 but the unguarded control did not fail: this is not bash 3.2 behaviour"
else
  echo "  info the unguarded form FAILS on this bash: the 3.2 behaviour, reproduced"
fi

# 3. the real scripts: no expansion of a possibly-empty array without the guard
check_script() {   # file array-name...
  local f="$1"; shift
  local n
  for n in "$@"; do
    if grep -nE "\"\\$\{$n\[@\]\}\"" "$REPO/$f" | grep -v '+"' >/dev/null; then
      bad "$f expands \"\${$n[@]}\" unguarded: $(grep -nE "\"\\$\{$n\[@\]\}\"" "$REPO/$f" | head -1)"
    else
      ok "$f: \${$n[@]} is guarded"
    fi
  done
}
check_script tools/cicd/verify_platform.sh base_args LINES
check_script tools/cicd/macos_install_test.sh MACHO
check_script tools/cicd/release_finish.sh KEYARG DRYARG
check_script tools/cicd/local_linux.sh pids
check_script tools/packaging/portable-linux/cc-wrapper.sh dirs flags

# 4. the real judge call path of verify_platform.sh, with and without a baseline file.
# Strict mode (REQUIRE_BASH_32=1) is the stock-macOS proof, so it cannot pass without this step: python3
# must WORK (a stub that exits non-zero does not count) and the wrapper tests must have RUN, not been skipped.
PY_OK=0
if command -v python3 >/dev/null 2>&1 && python3 -c 'import sys; sys.exit(0)' >/dev/null 2>&1; then PY_OK=1; fi
if [ "$PY_OK" = 1 ]; then
  wrap_out=$(TEST_BASH="$BASH_EXE" python3 "$HERE/test_verify_wrappers.py" 2>&1); wrap_rc=$?
  if [ "$wrap_rc" = 0 ]; then ok "test_verify_wrappers.py (judge call path, with/without baseline)"
  else bad "test_verify_wrappers.py failed (run it directly for the output)"; fi
  if [ "${REQUIRE_BASH_32:-}" = 1 ]; then
    ran=$(echo "$wrap_out" | sed -n 's/^Ran \([0-9][0-9]*\) tests.*/\1/p' | tail -n 1)
    skipped=$(echo "$wrap_out" | sed -n 's/.*skipped=\([0-9][0-9]*\).*/\1/p' | tail -n 1)
    # 11 tests: 5 for the .sh wrapper, 5 for the .cmd wrapper (skipped off Windows), 1 for the bash version
    if [ -z "$ran" ] || [ "$ran" -lt 11 ] || [ "${skipped:-0}" -gt 5 ]; then
      bad "REQUIRE_BASH_32=1 but the wrapper tests did not all run (ran=${ran:-none}, skipped=${skipped:-0}; expected 11 run, at most 5 skipped)"
    else
      ok "strict: the wrapper tests ran under this bash (ran $ran, skipped ${skipped:-0})"
    fi
  fi
elif [ "${REQUIRE_BASH_32:-}" = 1 ]; then
  bad "REQUIRE_BASH_32=1 but there is no working python3 on PATH: the real wrapper test cannot run"
else
  echo "  skip python3 not found: test_verify_wrappers.py not run"
fi

[ "$fails" = 0 ] && { echo "PASS"; exit 0; }
echo "$fails failure(s)"; exit 1
