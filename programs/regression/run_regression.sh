#!/bin/bash
# Regression test runner for Objeck language
# Usage: ./run_regression.sh [x64|arm64]

PLATFORM=${1:-x64}

# Detect platform-specific deployment directory
if [ -d "../../core/release/deploy-${PLATFORM}" ]; then
    DEPLOY_DIR="../../core/release/deploy-${PLATFORM}"
elif [ -d "../../core/release/deploy" ]; then
    DEPLOY_DIR="../../core/release/deploy"
else
    echo "ERROR: Could not find deployment directory"
    echo "Expected: ../../core/release/deploy-${PLATFORM} or ../../core/release/deploy"
    exit 1
fi

COMPILER="${DEPLOY_DIR}/bin/obc"
VM="${DEPLOY_DIR}/bin/obr"
RESULTS_DIR="./results"

mkdir -p "$RESULTS_DIR"

# REGRESSION_SHARD=i/n runs every nth test starting at the ith (0-based), so the suite can
# run as n processes side by side (tools/cicd/local_linux.sh does). Unset: every test runs.
SHARD_INDEX=0; SHARD_COUNT=''; TEST_INDEX=-1
if [ -n "${REGRESSION_SHARD:-}" ]; then
    SHARD_INDEX="${REGRESSION_SHARD%/*}"; SHARD_COUNT="${REGRESSION_SHARD#*/}"
    case "$SHARD_INDEX$SHARD_COUNT" in *[!0-9]*|'') echo "REGRESSION_SHARD must be i/n, got '${REGRESSION_SHARD}'"; exit 2 ;; esac
    if [ "$SHARD_COUNT" -lt 1 ] || [ "$SHARD_INDEX" -ge "$SHARD_COUNT" ]; then echo "REGRESSION_SHARD out of range: '${REGRESSION_SHARD}'"; exit 2; fi
fi

# REGRESSION_ONLY="name1 name2" runs only those tests (names without .obs), so a handful of
# tests that have caught a bug before can run first and fail a build in minutes.
# REGRESSION_MAX_FAILURES=n stops the run after n failures: when a change breaks the build under
# test, the remaining tests only repeat the failure for the rest of the hour. Unset: every test
# runs, and every failure is reported, as before.
ONLY="${REGRESSION_ONLY:-}"
MAX_FAILURES="${REGRESSION_MAX_FAILURES:-}"
case "$MAX_FAILURES" in *[!0-9]*) echo "REGRESSION_MAX_FAILURES must be a number, got '${MAX_FAILURES}'"; exit 2 ;; esac
STOPPED_EARLY=0

PASS_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0
FAILED_TESTS=()
SKIPPED_TESTS=()

# Record a failure: print it, remember the test name + reason for the final
# summary, and bump the counter. Keeps the end-of-run report from forcing the
# reader to scroll back through hundreds of log lines to find what broke.
record_fail() {
    echo "  [FAIL] $1"
    FAILED_TESTS+=("${NAME} — $1")
    ((FAIL_COUNT++))
    # Show what the test actually said. Without this a CI failure gives only a
    # test name, and the captured output sits unread in results/ on a runner that
    # is then discarded -- so diagnosing anything needs another full round trip.
    if [ -s "${RESULTS_DIR}/${NAME}_output.txt" ]; then
        echo "  --- output ---"
        sed 's/^/  /' "${RESULTS_DIR}/${NAME}_output.txt"
        echo "  --------------"
    fi
}

# Per-test wall-clock cap so a hung/infinite-loop test fails fast instead of
# pinning the CI job until GitHub's 6-hour limit. Use GNU coreutils 'timeout'
# (Linux) or 'gtimeout' (macOS+brew). macOS ships Perl, so use a small
# fork/alarm wrapper when coreutils is absent rather than silently dropping the
# safety bound.
TEST_TIMEOUT=${TEST_TIMEOUT:-60}
if command -v timeout >/dev/null 2>&1; then
    TIMEOUT=(timeout "${TEST_TIMEOUT}")
elif command -v gtimeout >/dev/null 2>&1; then
    TIMEOUT=(gtimeout "${TEST_TIMEOUT}")
elif command -v perl >/dev/null 2>&1; then
    TIMEOUT=(perl -e '$limit=shift; $pid=fork(); exit 127 unless defined $pid; if($pid==0){exec @ARGV; exit 127} $SIG{ALRM}=sub{kill 9,$pid; waitpid($pid,0); exit 124}; alarm $limit; waitpid($pid,0); alarm 0; exit(($? & 127) ? 128+($? & 127) : $? >> 8)' "${TEST_TIMEOUT}")
else
    TIMEOUT=()
    echo "WARNING: no timeout utility or Perl found — tests run without a per-test cap"
fi

echo "========================================"
echo "  Objeck Regression Test Suite"
echo "  Platform: $PLATFORM"
# OBJECK_VM_ARGS: extra obr options for every test, placed before the .obe,
# e.g. OBJECK_VM_ARGS="--gc-threshold=64k" (split on blanks, no globbing).
read -r -a VM_ARGS <<< "${OBJECK_VM_ARGS:-}"
if [ ${#VM_ARGS[@]} -gt 0 ]; then
    echo "  VM args: ${VM_ARGS[*]}"
fi

# The nightly hardening steps run this suite in two configurations a test may
# opt out of, each with a whole-line marker at column 0 and a '# reason:' line
# after it (tools/cicd/check_diff_markers.py lints both; run_regression.cmd
# matches):
#   # VERIFY_SKIP      the heap verifier is on (OBJECK_GC_VERIFY set, not 0).
#                      No test carries it today: the verifier on its own has not
#                      yet been shown to fail one -- in run 35027973357 every
#                      test, sockets included, passed that step on all five legs.
#   # GC_STRESS_SKIP   a tiny heap threshold is forced (--gc-threshold in
#                      OBJECK_VM_ARGS). Measured at --gc-threshold=64k without
#                      the verifier: discarded_call_result_pop 598 s and
#                      jit_float_compare_store 637 s, against 2-3 s unforced.
#                      (tls_verify_test and https_persistence_test carried it
#                      until TLS socket I/O parked for collections.)
# A reason must name the run that showed the failure, so neither marker can be
# taken on a theory.
VERIFY_ON=0
if [ -n "${OBJECK_GC_VERIFY:-}" ] && [ "${OBJECK_GC_VERIFY}" != "0" ]; then
    VERIFY_ON=1
fi
GC_STRESS_ON=0
case "${OBJECK_VM_ARGS:-}" in
    *--gc-threshold*) GC_STRESS_ON=1 ;;
esac

# A marker is a whole line, so a test that merely mentions one is not marked.
has_marker() {
    tr -d '\r' < "$1" | grep -qx "$2"
}
echo "========================================"
echo ""

# Get absolute paths
REGRESSION_DIR=$(pwd)
ABS_COMPILER=$(cd "$(dirname "$COMPILER")" && pwd)/$(basename "$COMPILER")
ABS_VM=$(cd "$(dirname "$VM")" && pwd)/$(basename "$VM")
NATIVE_LIB_DIR=$(cd "$(dirname "$COMPILER")/../lib/native" 2>/dev/null && pwd)

# Set library paths for native module loading
ABS_LIB_DIR=$(cd "$(dirname "$COMPILER")/../lib" 2>/dev/null && pwd)
if [ -d "$ABS_LIB_DIR" ]; then
    export OBJECK_LIB_PATH="$ABS_LIB_DIR"
fi
if [ -d "$NATIVE_LIB_DIR" ]; then
    export LD_LIBRARY_PATH="${NATIVE_LIB_DIR}:${LD_LIBRARY_PATH}"
    export DYLD_LIBRARY_PATH="${NATIVE_LIB_DIR}:${DYLD_LIBRARY_PATH}"
fi

# Run each test
for test in *.obs; do
    [ -f "$test" ] || continue
    if [ -n "$MAX_FAILURES" ] && [ "$MAX_FAILURES" -gt 0 ] && [ "$FAIL_COUNT" -ge "$MAX_FAILURES" ]; then
        STOPPED_EARLY=1
        echo "Stopping early: ${FAIL_COUNT} failures reached REGRESSION_MAX_FAILURES=${MAX_FAILURES}; the rest of the suite did not run."
        break
    fi
    if [ -n "$ONLY" ]; then
        case " $ONLY " in *" ${test%.obs} "*) ;; *) continue ;; esac
    fi
    if [ -n "$SHARD_COUNT" ]; then
        TEST_INDEX=$((TEST_INDEX + 1))
        [ $((TEST_INDEX % SHARD_COUNT)) -eq "$SHARD_INDEX" ] || continue
    fi
    NAME="${test%.obs}"
    echo "Running: $NAME..."

    # Get absolute test path
    ABS_TEST="${REGRESSION_DIR}/${test}"

    # Build library list: base libs + any EXTRA_LIBS from test file
    LIBS="cipher,collect,xml,json"
    EXTRA=$(grep -m1 '# EXTRA_LIBS:' "$test" 2>/dev/null | sed 's/.*# EXTRA_LIBS:[[:space:]]*//')
    if [ -n "$EXTRA" ]; then
        LIBS="${LIBS},${EXTRA}"
    fi

    # Change to compiler directory and compile
    cd "${DEPLOY_DIR}/bin"
    "$ABS_COMPILER" -src "$ABS_TEST" -lib "$LIBS" -opt s3 -dest "${REGRESSION_DIR}/${NAME}.obe" 2>&1 | tee "${REGRESSION_DIR}/${RESULTS_DIR}/${NAME}_compile.log" > /dev/null

    COMPILE_EXIT=${PIPESTATUS[0]}

    # Markers count only at the start of a line (like '# JIT_DISABLE' below). A
    # substring match made any test whose comment mentioned a marker a negative
    # test (#729). '# EXPECT_COMPILE_ERROR: <text>' also requires <text>, taken
    # case-sensitively with surrounding blanks trimmed, in the compiler output,
    # so a test cannot pass on some other error. run_regression.cmd matches.
    EXPECT_ERR=0
    EXPECT_MSG=""
    MARKER_LINE=$(grep -m1 '^# EXPECT_COMPILE_ERROR' "$ABS_TEST" 2>/dev/null | tr -d '\r')
    if [ -n "$MARKER_LINE" ]; then
        EXPECT_ERR=1
        case "$MARKER_LINE" in
            "# EXPECT_COMPILE_ERROR:"*)
                EXPECT_MSG=$(printf '%s' "${MARKER_LINE#\# EXPECT_COMPILE_ERROR:}" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//')
                ;;
        esac
    fi

    # '# EXPECT_ERROR_COUNT: <n>' (with a message marker) also requires exactly
    # <n> errors: lines naming a .obs position that are not warnings. It holds a
    # test to the first error alone, with no follow-on errors after it.
    EXPECT_COUNT=$(grep -m1 '^# EXPECT_ERROR_COUNT:' "$ABS_TEST" 2>/dev/null | tr -d '\r' | sed -e 's/^# EXPECT_ERROR_COUNT:[[:space:]]*//' -e 's/[[:space:]]*$//')

    EXPECT_RT_ERR=0
    grep -q '^# EXPECT_RUNTIME_ERROR' "$ABS_TEST" 2>/dev/null && EXPECT_RT_ERR=1

    cd "$REGRESSION_DIR"

    if [ $COMPILE_EXIT -ne 0 ]; then
        if [ $EXPECT_ERR -eq 1 ]; then
            # Compiler rejected bad code as expected — verify it produced output
            LOG_SIZE=$(wc -c < "${RESULTS_DIR}/${NAME}_compile.log" 2>/dev/null || echo 0)
            if [ "$LOG_SIZE" -eq 0 ]; then
                record_fail "compiler produced no output — possible crash"
            elif [ -z "$EXPECT_MSG" ]; then
                echo "  [WARN] marker names no message; write '# EXPECT_COMPILE_ERROR: <expected message>'"
                echo "  [PASS] (compile error as expected)"
                ((PASS_COUNT++))
            elif ! grep -qF -- "$EXPECT_MSG" "${RESULTS_DIR}/${NAME}_compile.log"; then
                record_fail "compile error does not contain expected message: ${EXPECT_MSG}"
                head -10 "${RESULTS_DIR}/${NAME}_compile.log" 2>/dev/null
            else
                ERROR_COUNT="$EXPECT_COUNT"
                if [ -n "$EXPECT_COUNT" ]; then
                    ERROR_COUNT=$(tr -d '\r' < "${RESULTS_DIR}/${NAME}_compile.log" | grep -F '.obs:(' | grep -vcF '): Warning:')
                fi
                if [ "$ERROR_COUNT" = "$EXPECT_COUNT" ]; then
                    echo "  [PASS] (compile error as expected)"
                    ((PASS_COUNT++))
                else
                    record_fail "expected ${EXPECT_COUNT} compile errors, got ${ERROR_COUNT}"
                    head -20 "${RESULTS_DIR}/${NAME}_compile.log" 2>/dev/null
                fi
            fi
        else
            record_fail "compilation error"
            cat "${RESULTS_DIR}/${NAME}_compile.log" 2>/dev/null | head -10
        fi
        continue
    fi

    if [ $EXPECT_ERR -eq 1 ]; then
        record_fail "should have failed to compile"
        continue
    fi

    # Opt-outs for the nightly hardening configurations (see VERIFY_ON and
    # GC_STRESS_ON above). Compiling still happened, so a compile break shows.
    if [ $VERIFY_ON -eq 1 ] && has_marker "$ABS_TEST" '# VERIFY_SKIP'; then
        echo "  [SKIP] not run under the heap verifier (VERIFY_SKIP marker)"
        SKIPPED_TESTS+=("${NAME} (heap verifier)")
        ((SKIP_COUNT++))
        continue
    fi
    if [ $GC_STRESS_ON -eq 1 ] && has_marker "$ABS_TEST" '# GC_STRESS_SKIP'; then
        echo "  [SKIP] not run with a forced heap threshold (GC_STRESS_SKIP marker)"
        SKIPPED_TESTS+=("${NAME} (forced heap threshold)")
        ((SKIP_COUNT++))
        continue
    fi

    # A test with many server exchanges may ask for longer than the default with a
    # '# TIMEOUT: <seconds>' line; TEST_TIMEOUT still applies when it is larger.
    RUN_LIMIT=("${TIMEOUT[@]}")
    LIMIT=$TEST_TIMEOUT
    ASKED=$(sed -n 's/^# TIMEOUT: *\([0-9][0-9]*\).*$/\1/p' "$test" 2>/dev/null | head -n 1)
    if [ -n "$ASKED" ] && [ "$ASKED" -gt "$LIMIT" ] && [ ${#RUN_LIMIT[@]} -gt 0 ]; then
        LIMIT=$ASKED
        # the limit is the last word of each of the commands above
        RUN_LIMIT[${#RUN_LIMIT[@]}-1]=$LIMIT
    fi

    # Per-test opt-out for auto-JIT (some analyzer tests hit a known
    # arm64 JIT bug; the marker keeps JIT coverage on for everything else).
    SECONDS=0
    # The marker is a whole line, '# JIT_DISABLE' at column 0. A substring match
    # here used to turn the JIT off for any test whose COMMENT mentioned the
    # marker -- including five written to catch JIT bugs, whose "do NOT add a
    # '# JIT_DISABLE' marker" sentence did exactly that (2026-09-09).
    if grep -qE '^# JIT_DISABLE$' "$test" 2>/dev/null; then
        "${RUN_LIMIT[@]}" env OBJECK_JIT_DISABLE=1 "$ABS_VM" "${VM_ARGS[@]}" "$NAME.obe" > "$RESULTS_DIR/${NAME}_output.txt" 2>&1
    else
        "${RUN_LIMIT[@]}" "$ABS_VM" "${VM_ARGS[@]}" "$NAME.obe" > "$RESULTS_DIR/${NAME}_output.txt" 2>&1
    fi
    RUN_EXIT=$?
    ELAPSED=$SECONDS

    # 124 = killed by 'timeout'. Always a hard FAIL — never let a hang masquerade
    # as an expected runtime error (which only needs a non-zero exit + output).
    if [ $RUN_EXIT -eq 124 ]; then
        record_fail "timed out after ${LIMIT}s (possible hang / infinite loop)"
        continue
    fi

    if [ $EXPECT_RT_ERR -eq 1 ]; then
        # Runtime error expected — PASS if VM exited non-zero with output
        OUT_SIZE=$(wc -c < "$RESULTS_DIR/${NAME}_output.txt" 2>/dev/null || echo 0)
        if [ $RUN_EXIT -ne 0 ] && [ "$OUT_SIZE" -gt 0 ]; then
            echo "  [PASS] (runtime error as expected, ${ELAPSED}s)"
            ((PASS_COUNT++))
        elif [ $RUN_EXIT -eq 0 ]; then
            record_fail "should have failed at runtime"
        else
            record_fail "VM produced no output — possible crash"
        fi
    elif [ $RUN_EXIT -eq 0 ]; then
        # A test that exits 0 after printing "SKIP:" did not run its checks.
        # Counting that as a pass overstates coverage -- the failure mode
        # where a whole platform is silently untested while CI stays green.
        if grep -q "^SKIP:" "$RESULTS_DIR/${NAME}_output.txt" 2>/dev/null; then
            echo "  [SKIP] $(grep -m1 "^SKIP:" "$RESULTS_DIR/${NAME}_output.txt")"
            SKIPPED_TESTS+=("${NAME}")
            ((SKIP_COUNT++))
        else
            echo "  [PASS] (${ELAPSED}s)"
            ((PASS_COUNT++))
        fi
    else
        record_fail "runtime error (exit ${RUN_EXIT})"
    fi
done

# Return to regression directory
cd "$REGRESSION_DIR"

echo ""
echo "========================================"
echo "  Results: $PASS_COUNT passed, $SKIP_COUNT skipped, $FAIL_COUNT failed"
[ "$STOPPED_EARLY" -eq 1 ] && echo "  (stopped early at REGRESSION_MAX_FAILURES=${MAX_FAILURES}: not every test ran)"
echo "========================================"

# List exactly what failed so the reader never has to scroll the full log.
if [ $SKIP_COUNT -gt 0 ]; then
    echo "  Skipped (checks did not run):"
    for t in "${SKIPPED_TESTS[@]}"; do
        echo "    - $t"
    done
fi

if [ $FAIL_COUNT -gt 0 ]; then
    echo ""
    echo "Failed tests:"
    for t in "${FAILED_TESTS[@]}"; do
        echo "  ✗ ${t}"
    done
fi

# Emit a GitHub Actions step summary when running in CI, so the pass/fail
# breakdown (and the names of any failures) is visible on the run's summary
# page without opening the raw job log.
if [ -n "$GITHUB_STEP_SUMMARY" ]; then
    {
        echo "### Regression — ${PLATFORM}: ${PASS_COUNT} passed, ${SKIP_COUNT} skipped, ${FAIL_COUNT} failed"
        if [ $FAIL_COUNT -gt 0 ]; then
            echo ""
            echo "| Result | Test — reason |"
            echo "| :----: | :------------ |"
            for t in "${FAILED_TESTS[@]}"; do
                echo "| ❌ | ${t} |"
            done
        else
            echo ""
            echo "All regression tests passed ✅"
        fi
        echo ""
    } >> "$GITHUB_STEP_SUMMARY"
fi

[ $FAIL_COUNT -eq 0 ] && exit 0 || exit 1
