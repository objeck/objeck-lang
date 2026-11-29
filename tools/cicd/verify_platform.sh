#!/bin/bash
#
# verify_platform.sh <VERSION> [--skip-build]
#
# Release-candidate verification for ONE POSIX machine: Linux x64, Linux ARM64
# (including WSL2) or macOS arm64. Every machine runs this same script against
# the same commit, so a release is verified by one repeatable procedure instead
# of a different hand-written test list per machine per release. The result
# file it writes is what tools/cicd/pre_release.sh reads before tagging.
#
# Run from a CLEAN checkout of the commit to be released, in a native shell:
#   0. prerequisites: openssl, python3, expect; git, cmake, make for the build
#   1. build the deploy tree exactly as release-build.yml does
#      (tools/deps/build_quic_deps.sh, tools/deps/build_macos_deps.sh on macOS, then deploy_posix.sh / deploy_macos_arm64.sh)
#   2. regression suite, default JIT
#   3. regression suite, every method compiled (OBJECK_JIT_THRESHOLD=1)
#   4. VM flag tests, debugger tests, DAP tests
#   5. obc deep-nesting check, dead-store operand-stack check
#
# Writes rc-results/<VERSION>/<platform>.txt (key=value, verdict=PASS|FAIL) and
# rc-results/<VERSION>/<platform>.log, restores any tracked files the deploy
# rewrote, and exits 0 only when every step passed. Anything skipped is a FAIL;
# the one exception is build=SKIPPED from --skip-build, which tests an existing tree.
#
# Windows machines run tools/cicd/verify_platform.cmd, which writes the same format.

set -uo pipefail

usage() { echo "usage: verify_platform.sh <VERSION> [--skip-build]"; exit 2; }
VERSION="${1:-}"
case "$VERSION" in ""|-*) usage ;; esac
SKIP_BUILD=0
case "${2:-}" in
	"") ;;
	--skip-build) SKIP_BUILD=1 ;;
	*) echo "unknown argument: $2"; usage ;;
esac
[ $# -le 2 ] || { echo "unknown argument: $3"; usage; }

ROOT=$(git rev-parse --show-toplevel 2>/dev/null) || { echo "not inside a git checkout"; exit 2; }
cd "$ROOT"
COMMIT=$(git rev-parse HEAD)

case "$(uname -s)-$(uname -m)" in
	Linux-x86_64)  PLATFORM=linux-x64;   ARCH=x64;   DEPLOY=(./deploy_posix.sh x64) ;;
	Linux-aarch64) PLATFORM=linux-arm64; ARCH=arm64; DEPLOY=(./deploy_posix.sh arm64) ;;
	Darwin-arm64)  PLATFORM=macos-arm64; ARCH=arm64; DEPLOY=(./deploy_macos_arm64.sh) ;;
	Darwin-x86_64)
		# A shell under Rosetta on an arm64 Mac reports x86_64; what it would test
		# is not what an arm64 user runs.
		if [ "$(sysctl -n sysctl.proc_translated 2>/dev/null)" = 1 ]; then
			echo "unsupported platform: this shell runs under Rosetta; start a native one (arch -arm64 /bin/bash)"
		else
			echo "unsupported platform: Darwin-x86_64"
		fi
		exit 2 ;;
	*) echo "unsupported platform: $(uname -s)-$(uname -m)"; exit 2 ;;
esac
HOST="$(hostname)"
grep -qi microsoft /proc/version 2>/dev/null && HOST="$HOST (WSL2)"

OUT="$ROOT/rc-results/$VERSION"
RES="$OUT/$PLATFORM.txt"
LOG="$OUT/$PLATFORM.log"
MANIFEST="$OUT/$PLATFORM.manifest.json"   # one file, a section per regression mode (gate_manifest.py)
rm -f "$MANIFEST"
mkdir -p "$OUT"
: > "$LOG"

VERDICT=PASS
declare -a LINES=()
record() {   # key value -- anything but PASS fails the verdict, except build=SKIPPED
	LINES+=("$1=$2")
	case "$2" in
		PASS*) ;;
		SKIPPED) [ "$1" = build ] || VERDICT=FAIL ;;
		*) VERDICT=FAIL ;;
	esac
	printf '  %-16s %s\n' "$1" "$2"
}
write_result() {
	{
		echo "platform=$PLATFORM"
		echo "host=$HOST"
		echo "version=$VERSION"
		echo "commit=$COMMIT"
		echo "date=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
		[ -f "$MANIFEST" ] && echo "manifest=${MANIFEST#$ROOT/}"
		printf '%s\n' ${LINES[@]+"${LINES[@]}"}
		echo "verdict=$VERDICT"
	} > "$RES"
}

echo "== verify_platform $PLATFORM, v$VERSION @ ${COMMIT:0:10} on $HOST"

# ---- preconditions: a clean tree at the version being released ----------------
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
	record tree "FAIL (uncommitted changes to tracked files; verify a clean checkout)"
	write_result; exit 1
fi
record tree PASS
if grep -q "VERSION_STRING L\"$VERSION\"" core/shared/version.h; then
	record version PASS
else
	record version "FAIL (core/shared/version.h is $(sed -n 's/.*VERSION_STRING L"\([0-9.]*\)".*/\1/p' core/shared/version.h))"
	write_result; exit 1
fi

# ---- the checkout itself: tracked symlinks have to BE symlinks ------------------
# Nine paths are stored with mode 120000 -- the two ONNX Runtime SONAME links for
# each Linux arch, and the macOS lame/SDL dylibs. A clone made on Windows has
# core.symlinks=false, so git materializes each one as a small TEXT file holding
# its target's name, and nothing notices until a linker does. On 2026-10-13 a WSL
# run over /mnt/c spent 169s to reach
#   ld: ./cuda/lib/x64/lib/libonnxruntime.so: file format not recognized;
#       treating as linker script
# having compiled onnx.cpp for two minutes first. There is nothing to fall back
# to: the .so.1 SONAME link is needed to LOAD the library as well as to link it,
# and deploy copies that stub into the tree, so a Windows checkout cannot produce
# a working build on any POSIX target. Clone onto a native filesystem instead --
# for WSL that means the distro's own filesystem, not /mnt/c.
STUBS=()
while IFS= read -r link; do
	[ -n "$link" ] || continue
	[ -L "$link" ] || STUBS+=("$link")
done < <(git ls-files -s | sed -n 's/^120000 [0-9a-f]* [0-9]*	//p')
if [ ${#STUBS[@]} -gt 0 ]; then
	echo "  tracked symlinks written as plain files (core.symlinks=$(git config --get core.symlinks || echo unset)):"
	for s in "${STUBS[@]}"; do echo "    $s  ($(wc -c < "$s" 2>/dev/null || echo 0) bytes)"; done
	echo "  -> this checkout cannot link or load them; build from a clone on a native filesystem"
	record symlinks "FAIL (${#STUBS[@]} tracked symlink(s) are text stubs, not links)"
	write_result; exit 1
fi
record symlinks PASS

# ---- prerequisites: stop now, not an hour into the build ------------------------
# Each of these otherwise surfaces late: the TLS regression tests fail when they
# cannot run openssl for their certificate, run_debugger_tests.sh skips without
# expect, and the dependency builds stop without cmake.
MISSING=""
need() {   # tool why
	command -v "$1" >/dev/null 2>&1 && return 0
	echo "  missing prerequisite: $1 -- $2"
	MISSING="${MISSING:+$MISSING, }$1"
}
need openssl "the TLS regression tests create their certificate with it"
need python3 "run_vm_flag_tests.py and run_dap_tests.py"
need expect "run_debugger_tests.sh skips the debugger tests without it"
if [ $SKIP_BUILD -eq 0 ]; then
	for tool in git cmake make; do need "$tool" "tools/deps/build_quic_deps.sh"; done
	if [ "$PLATFORM" = macos-arm64 ]; then
		for tool in curl shasum install_name_tool codesign otool cmp /usr/bin/clang; do
			need "$tool" "tools/deps/build_macos_deps.sh"
		done
	fi
fi
if [ -n "$MISSING" ]; then
	record prereqs "FAIL (missing prerequisite: $MISSING)"
	write_result; exit 1
fi
record prereqs PASS

# Runs one step, appending its output to the log; prints the last lines on failure.
# A step that says it skipped its tests is a FAIL here even when it exits 0:
# run_debugger_tests.sh exits 0 with "WARNING: 'expect' not found, skipping
# debugger tests", and a release verified that way has verified nothing.
run_step() {   # key label command...
	local key="$1" label="$2"; shift 2
	local out; out=$(mktemp)
	echo "---- $label" >> "$LOG"
	local start=$SECONDS
	"$@" > "$out" 2>&1
	local rc=$?
	local secs=$((SECONDS - start))
	cat "$out" >> "$LOG"
	local skipped; skipped=$(grep -m1 -iE '\bskipping\b|not found, skip' "$out")
	if [ $rc -ne 0 ]; then
		record "$key" "FAIL (exit $rc, ${secs}s)"
		tail -25 "$out" | sed 's/^/      /'
	elif [ -n "$skipped" ]; then
		record "$key" "FAIL (did not run: $skipped)"
		rc=1
	else
		# A step may pass with checks it could not make (run_vm_flag_tests.py: "Uncovered: N",
		# checks whose condition the system did not grant in any run allowed). That is still a
		# pass, and it is said here, so the summary does not read like a run that made them.
		local uncovered; uncovered=$(sed -n 's/^ *Uncovered: *\([0-9][0-9]*\) *$/\1/p' "$out" | tail -1)
		if [ -n "$uncovered" ] && [ "$uncovered" != 0 ]; then
			record "$key" "PASS (${secs}s, uncovered: $uncovered)"
		else
			record "$key" "PASS (${secs}s)"
		fi
	fi
	rm -f "$out"
	return $rc
}

# The regression runner prints "Results: N passed, N skipped, N failed". A pass is only a PASS
# when that line is there (the suite ran to its summary), the log names every test it ran, and
# the per-test manifest (tools/cicd/gate_manifest.py) agrees: every skip is on the allowlist and,
# when a baseline manifest for this platform is checked in (tools/cicd/gate_baselines/), no test of
# the previous gate is missing or lost its PASS. "counts not found" on exit 0 used to read PASS.
BASELINE="$ROOT/tools/cicd/gate_baselines/$PLATFORM.json"
REVIEWED="${GATE_REVIEWED_ADDITIONS:-$ROOT/tools/cicd/gate_baselines/$PLATFORM.reviewed_additions.txt}"
regression() {   # key label [env assignments...]
	local key="$1" label="$2"; shift 2
	local mode=default; [ "$key" = regression_jit1 ] && mode=jit1
	local tmp; tmp=$(mktemp)
	echo "---- $label" >> "$LOG"
	local start=$SECONDS
	( cd programs/regression && env "$@" ./run_regression.sh "$ARCH" ) > "$tmp" 2>&1
	local rc=$?
	cat "$tmp" >> "$LOG"
	local verdict vrc
	# --baseline is passed only when this platform has a baseline checked in: a named file that is missing is an error
	local base_args=(); [ -f "$BASELINE" ] && base_args=(--baseline "$BASELINE")
	verdict=$(python3 "$ROOT/tools/cicd/gate_manifest.py" judge --log "$tmp" --exit-code "$rc" --platform "$PLATFORM" \
	          --mode "$mode" --out "$MANIFEST" ${base_args[@]+"${base_args[@]}"} --reviewed-additions "$REVIEWED" 2>&1)
	vrc=$?
	echo "$verdict" >> "$LOG"
	if [ $vrc -eq 0 ]; then
		record "$key" "PASS (${verdict#PASS: }, $((SECONDS - start))s)"
	else
		record "$key" "FAIL (${verdict#FAIL: })"
		sed -n '/Failed tests:/,$p' "$tmp" | head -30 | sed 's/^/      /'
	fi
	rm -f "$tmp"
}

# ---- build ------------------------------------------------------------------------
if [ $SKIP_BUILD -eq 1 ]; then
	record build SKIPPED
else
	[ "$PLATFORM" = macos-arm64 ] && export MACOSX_DEPLOYMENT_TARGET=13.3
	if [ -f tools/deps/build_quic_deps.sh ]; then
		run_step quic_deps "static QUIC dependencies" bash tools/deps/build_quic_deps.sh || { write_result; exit 1; }
	fi
	if [ "$PLATFORM" = macos-arm64 ]; then
		run_step macos_deps "bundled macOS libraries" bash tools/deps/build_macos_deps.sh || { write_result; exit 1; }
	fi
	run_step build "deploy (${DEPLOY[*]})" bash -c "cd core/release && ${DEPLOY[*]}"
	# A deploy that "succeeds" without the toolchain is how v2026.5.0 shipped with no obr.
	BIN=core/release/deploy-$ARCH/bin
	[ -d "$BIN" ] || BIN=core/release/deploy/bin
	for tool in obc obr obd obi obb obu; do
		[ -x "$BIN/$tool" ] || { record "tool_$tool" "FAIL (missing from $BIN)"; }
	done
	# The deploy rewrites tracked files (version stamps); the tree was clean
	# at the start, so put them back and list what changed.
	CHANGED=$(git status --porcelain --untracked-files=no | awk '{print $2}' | tr '\n' ' ')
	[ -n "$CHANGED" ] && { echo "restoring tracked files rewritten by the deploy: $CHANGED" >> "$LOG"; git checkout -- . ; }
	if [ "$VERDICT" = FAIL ]; then write_result; exit 1; fi
fi

BIN=core/release/deploy-$ARCH/bin
[ -d "$BIN" ] || BIN=core/release/deploy/bin
BIN_ABS="$ROOT/$BIN"

# ---- tests --------------------------------------------------------------------------
regression regression "regression (default JIT)"
regression regression_jit1 "regression (OBJECK_JIT_THRESHOLD=1)" OBJECK_JIT_THRESHOLD=1
# The VM flag tests compile native test libraries against mbedTLS. On macOS the only copy is the
# bundle build_macos_deps.sh made (no Homebrew mbedTLS), and run_vm_flag_tests.py finds it through
# OBJECK_DEPS; without it two library builds fail and the 20 tests gated on them do not run.
if [ "$(uname -s)" = Darwin ]; then
	export OBJECK_DEPS="${OBJECK_DEPS:-$HOME/objeck-deps/darwin-arm64}"
fi
run_step vm_flags "VM flag tests" bash -c "cd programs/regression && python3 run_vm_flag_tests.py '$BIN_ABS'"
run_step debugger "debugger tests" bash -c "cd programs/regression && ./run_debugger_tests.sh $ARCH"
run_step dap "DAP tests" bash -c "cd programs/regression && python3 run_dap_tests.py '$BIN_ABS'"
# Two compiler checks that need only obc/obr: deep nesting is compiled or refused (never a crash),
# and a dead store leaves nothing on the operand stack. CI runs both per platform; a release gate that
# did not would let a platform-specific stack-budget or optimizer regression through.
run_step nesting_limit "obc deep-nesting check" bash -c "cd programs/regression && python3 check_nesting_limit.py '$BIN_ABS'"
run_step dead_store_chain "dead-store operand-stack check" bash -c "cd programs/regression && python3 check_dead_store_chain.py '$BIN_ABS'"
# obc reports an expression over the loader's operand-stack limit in source terms (never a loader
# refusal at run time): the check compiles at the limit and over it and holds the two counts equal.
run_step stack_depth "operand-stack depth check" bash -c "cd programs/regression && python3 check_stack_depth.py '$BIN_ABS'"

write_result
echo "== verdict: $VERDICT  ($RES)"
[ "$VERDICT" = PASS ]
