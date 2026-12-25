#!/bin/bash
# Debugger regression tests for Objeck language
# Usage: ./run_debugger_tests.sh [x64|arm64]
#
# Requires: expect (apt-get install expect / brew install expect)

PLATFORM=${1:-x64}

# Detect platform-specific deployment directory
if [ -d "../../core/release/deploy-${PLATFORM}" ]; then
    DEPLOY_DIR="../../core/release/deploy-${PLATFORM}"
elif [ -d "../../core/release/deploy" ]; then
    DEPLOY_DIR="../../core/release/deploy"
else
    echo "ERROR: Could not find deployment directory"
    exit 1
fi

COMPILER="${DEPLOY_DIR}/bin/obc"
DEBUGGER="${DEPLOY_DIR}/bin/obd"
RESULTS_DIR="./results"

mkdir -p "$RESULTS_DIR"

# Check for expect.
#
# This used to warn and 'exit 0', which makes a suite that ran NOTHING
# indistinguishable from one that passed -- to CI, to verify_platform, and to
# anyone reading a green tick. That is exactly how a v2026.9.7 release-gate run
# reported every phase PASS on a machine with no expect installed.
#
# Exit 2, distinct from 1 (a real test failure), so a caller that genuinely
# wants to tolerate a missing expect can still say so explicitly. Set
# OBJECK_ALLOW_SKIP=1 to get the old behaviour.
if ! command -v expect &> /dev/null; then
    if [ "${OBJECK_ALLOW_SKIP:-0}" = "1" ]; then
        echo "WARNING: 'expect' not found, skipping debugger tests (OBJECK_ALLOW_SKIP=1)"
        exit 0
    fi
    echo "ERROR: 'expect' not found -- the debugger tests cannot run."
    echo "       Install it:  apt-get install expect  |  brew install expect"
    echo "       It is listed in core/release/runtime_deps.json under packages.<mgr>.test."
    echo "       To skip deliberately: OBJECK_ALLOW_SKIP=1 $0 $PLATFORM"
    exit 2
fi

# Check for debugger binary -- same reasoning as above.
if [ ! -f "$DEBUGGER" ]; then
    if [ "${OBJECK_ALLOW_SKIP:-0}" = "1" ]; then
        echo "WARNING: debugger binary not found at $DEBUGGER, skipping (OBJECK_ALLOW_SKIP=1)"
        exit 0
    fi
    echo "ERROR: debugger binary not found at $DEBUGGER -- build the deploy tree first."
    echo "       To skip deliberately: OBJECK_ALLOW_SKIP=1 $0 $PLATFORM"
    exit 2
fi

# Get absolute paths
REGRESSION_DIR=$(pwd)
ABS_COMPILER=$(cd "$(dirname "$COMPILER")" && pwd)/$(basename "$COMPILER")
ABS_DEBUGGER=$(cd "$(dirname "$DEBUGGER")" && pwd)/$(basename "$DEBUGGER")

# Disable ANSI colors for test pattern matching
export NO_COLOR=1

# Set library paths
export OBJECK_LIB_PATH="$(cd "$(dirname "$COMPILER")/../lib" && pwd)/"
if [ "$(uname)" = "Darwin" ]; then
    export DYLD_LIBRARY_PATH="$(cd "$(dirname "$COMPILER")/../lib/native" && pwd)"
else
    export LD_LIBRARY_PATH="$(cd "$(dirname "$COMPILER")/../lib/native" && pwd)"
fi

PASS_COUNT=0
FAIL_COUNT=0

echo "========================================"
echo "  Objeck Debugger Test Suite"
echo "  Platform: $PLATFORM"
echo "========================================"
echo ""

# Compile test program with debug symbols
TEST_SRC="debugger_test.obs"
TEST_BIN="${REGRESSION_DIR}/debugger_test.obe"

echo "Compiling debugger test program..."
cd "${DEPLOY_DIR}/bin"
"$ABS_COMPILER" -src "${REGRESSION_DIR}/${TEST_SRC}" -dest "$TEST_BIN" -debug 2>&1 | tee "${REGRESSION_DIR}/${RESULTS_DIR}/debugger_compile.log" > /dev/null
if [ ${PIPESTATUS[0]} -ne 0 ]; then
    echo "  [FAIL] Compilation error"
    exit 1
fi
cd "$REGRESSION_DIR"
echo "  Compiled successfully."
echo ""

# Collection-printing fixture (needs gen_collect)
COLL_SRC="debugger_coll_test.obs"
COLL_BIN="${REGRESSION_DIR}/debugger_coll_test.obe"

echo "Compiling collection test program..."
cd "${DEPLOY_DIR}/bin"
"$ABS_COMPILER" -src "${REGRESSION_DIR}/${COLL_SRC}" -lib gen_collect -dest "$COLL_BIN" -debug > /dev/null 2>&1
if [ $? -ne 0 ]; then
    echo "  [FAIL] Collection test compilation error"
    exit 1
fi
cd "$REGRESSION_DIR"
echo "  Compiled successfully."
echo ""

# Evaluator / breakpoint-bookkeeping fixture
EVAL_SRC="debugger_eval_test.obs"
EVAL_BIN="${REGRESSION_DIR}/debugger_eval_test.obe"

echo "Compiling evaluator test program..."
cd "${DEPLOY_DIR}/bin"
"$ABS_COMPILER" -src "${REGRESSION_DIR}/${EVAL_SRC}" -dest "$EVAL_BIN" -debug > /dev/null 2>&1
if [ $? -ne 0 ]; then
    echo "  [FAIL] Evaluator test compilation error"
    exit 1
fi
cd "$REGRESSION_DIR"
echo "  Compiled successfully."
echo ""

# Multithreaded fixture
THREAD_SRC="debugger_thread_test.obs"
THREAD_BIN="${REGRESSION_DIR}/debugger_thread_test.obe"

echo "Compiling thread test program..."
cd "${DEPLOY_DIR}/bin"
"$ABS_COMPILER" -src "${REGRESSION_DIR}/${THREAD_SRC}" -dest "$THREAD_BIN" -debug > /dev/null 2>&1
if [ $? -ne 0 ]; then
    echo "  [FAIL] Thread test compilation error"
    exit 1
fi
cd "$REGRESSION_DIR"
echo "  Compiled successfully."
echo ""

# Probabilistic model fixture (needs ai)
MODEL_SRC="debugger_model_test.obs"
MODEL_BIN="${REGRESSION_DIR}/debugger_model_test.obe"

echo "Compiling model test program..."
cd "${DEPLOY_DIR}/bin"
"$ABS_COMPILER" -src "${REGRESSION_DIR}/${MODEL_SRC}" -lib gen_collect,ai -dest "$MODEL_BIN" -debug > /dev/null 2>&1
if [ $? -ne 0 ]; then
    echo "  [FAIL] Model test compilation error"
    exit 1
fi
cd "$REGRESSION_DIR"
echo "  Compiled successfully."
echo ""

# Helper function to run an expect test
run_test() {
    local TEST_NAME="$1"
    local EXPECT_SCRIPT="$2"
    local EXPECTED_PATTERNS="$3"
    local BIN="${4:-$TEST_BIN}"

    echo -n "Running: ${TEST_NAME}..."

    # Write the expect script to a file rather than passing it with -c.
    #
    # With -c the script is interpolated into a double-quoted shell string, so
    # everything in it is expanded a second time by the shell before expect ever
    # sees it -- which makes an embedded double quote impossible to write. A
    # test that needs to send  p "text"  cannot be expressed at all that way.
    # printf passes the caller's script through verbatim; only the spawn line,
    # which is built here, needs expansion.
    local SCRIPT_FILE="${RESULTS_DIR}/expect_${TEST_NAME}.exp"
    {
        echo "log_user 1"
        echo "set timeout 10"
        echo "spawn $ABS_DEBUGGER -b $BIN -src $REGRESSION_DIR"
        printf '%s
' "$EXPECT_SCRIPT"
    } > "$SCRIPT_FILE"

    OUTPUT=$(expect -f "$SCRIPT_FILE" 2>&1)

    # Save output
    echo "$OUTPUT" > "${RESULTS_DIR}/debugger_${TEST_NAME}.log"

    # Check all expected patterns
    local ALL_PASS=true
    IFS='|' read -ra PATTERNS <<< "$EXPECTED_PATTERNS"
    for pattern in "${PATTERNS[@]}"; do
        # '!text' must not be in the output
        if [ "${pattern:0:1}" = "!" ]; then
            if echo "$OUTPUT" | grep -qF -- "${pattern:1}"; then
                ALL_PASS=false
                echo ""
                echo "  Unexpected output: '${pattern:1}'"
            fi
        elif ! echo "$OUTPUT" | grep -qF "$pattern"; then
            ALL_PASS=false
            echo ""
            echo "  Missing expected output: '$pattern'"
        fi
    done

    if $ALL_PASS; then
        echo " [PASS]"
        ((PASS_COUNT++))
    else
        echo "  [FAIL]"
        ((FAIL_COUNT++))
    fi
}

# ========================================
# Test 1: Help command
# ========================================
run_test "help" '
    expect ">"
    send "h\r"
    expect "q, quit"
    expect ">"
    send "q\r"
    expect eof
' 'Commands:|b, break <file>:<line>|s, step|n, next|j, jump|p, print <expr>|q, quit'

# ========================================
# Test 2: Breakpoint set/list/delete
# ========================================
run_test "breakpoints" '
    expect ">"
    send "b debugger_test.obs:30\r"
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "breaks\r"
    expect ">"
    send "d debugger_test.obs:30\r"
    expect ">"
    send "breaks\r"
    expect ">"
    send "q\r"
    expect eof
' "added breakpoint: file='debugger_test.obs:30'|added breakpoint: file='debugger_test.obs:34'|removed breakpoint: file='debugger_test.obs:30'"

# ========================================
# Test 3: Run and hit breakpoint
# ========================================
run_test "run_break" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "added breakpoint|break: file=|method='Main->Main(..)'"

# ========================================
# Test 4: Print variables
# ========================================
run_test "print_vars" '
    expect ">"
    send "b debugger_test.obs:38\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p sum\r"
    expect ">"
    send "p values\r"
    expect ">"
    send "p counter\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' 'print: type=Int/Byte/Bool, value=100|print: type=Int[], value=|dimension=1, size=5|print: type=Counter'

# ========================================
# Test 5: Step into method
# ========================================
run_test "step_into" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "s\r"
    expect ">"
    send "l\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "Counter->Increment(..)|@count += 1"

# ========================================
# Test 6: Step over (next)
# ========================================
run_test "step_over" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "n\r"
    expect ">"
    send "n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file=|Main->Main(..)"

# ========================================
# Test 7: Stack trace
# ========================================
run_test "stack_trace" '
    expect ">"
    send "b debugger_test.obs:9\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "stack\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "stack:|frame: pos="

# ========================================
# Test 8: List source
# ========================================
run_test "list_source" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "l\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "counter->Increment()"

# ========================================
# Test 9: Memory command
# ========================================
run_test "memory" '
    expect ">"
    send "b debugger_test.obs:38\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "m\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' 'memory: allocated='

# ========================================
# Test 10: Info command
# ========================================
run_test "info" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "i\r"
    expect ">"
    send "i class=Counter\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' 'general info:|class: type=Counter'

# ========================================
# Test 11: Print @self and instance vars
# ========================================
run_test "print_self" '
    expect ">"
    send "b debugger_test.obs:9\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p @self\r"
    expect ">"
    send "p @count\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' 'print: type=Counter|print: type=Int/Byte/Bool'

# ========================================
# Test 12: Step out (jump)
# ========================================
run_test "step_out" '
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "s\r"
    expect "Counter->Increment"
    expect ">"
    send "j\r"
    expect "Main->Main"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "Counter->Increment(..)|Main->Main(..)"

# ========================================
# Test 13: Full program execution
# ========================================
run_test "full_run" '
    expect ">"
    send "r\r"
    expect ">"
    send "q\r"
    expect eof
' 'Sum=100, Counter=3|Count is greater than 2|Factorial(5)=120'

# ========================================
# Test 14: Clear breakpoints
# ========================================
run_test "clear_breaks" '
    expect ">"
    send "b debugger_test.obs:30\r"
    expect ">"
    send "b debugger_test.obs:34\r"
    expect ">"
    send "clear\r"
    expect "?"
    send "y\r"
    expect ">"
    send "breaks\r"
    expect ">"
    send "q\r"
    expect eof
' 'no breakpoints defined.'

# ========================================
# Test 15: Conditional breakpoint (b file:line if <expr>)
# Factorial(5) recurses n = 5,4,3,2,1; the condition makes line 51
# fire only when n = 3, exercising the "if <expr>" clause.
# ========================================
run_test "conditional_break" '
    expect ">"
    send "b debugger_test.obs:51 if n = 3\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' 'added breakpoint|break: file=|Main->Factorial|print: type=Int/Byte/Bool, value=3'

# ========================================
# Test 16: Frame navigation (frame/up/down/locals across frames)
# ========================================
run_test "frame_nav" '
    expect ">"
    send "b debugger_test.obs:51 if n = 3\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "locals\r"
    expect ">"
    send "up\r"
    expect ">"
    send "locals\r"
    expect ">"
    send "down\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "locals (frame #|value=3|frame #|value=4"

# ========================================
# Test 17: set <var> = <value> mutates a live variable
# ========================================
run_test "set_var" '
    expect ">"
    send "b debugger_test.obs:51 if n = 3\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "set n = 99\r"
    expect ">"
    send "p n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "set: value=99|print: type=Int/Byte/Bool, value=99"

# ========================================
# Test 18: breakpoint by method (b Class->Method)
# ========================================
run_test "method_break" '
    expect ">"
    send "b Main->Factorial\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "added breakpoint|Main->Factorial|print: type=Int/Byte/Bool, value=5"

# ========================================
# Test 19: temporary (one-shot) breakpoint fires once
# ========================================
run_test "tbreak" '
    expect ">"
    send "tbreak debugger_test.obs:51\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "[temporary]|break: file=|print: type=Int/Byte/Bool, value=5|Factorial(5)=120"

# ========================================
# Test 20: disable suppresses a breakpoint
# ========================================
run_test "disable_break" '
    expect ">"
    send "b debugger_test.obs:51\r"
    expect ">"
    send "disable 1\r"
    expect ">"
    send "r\r"
    expect ">"
    send "q\r"
    expect eof
' "disabled 1 breakpoint|Factorial(5)=120"

# ========================================
# Test 21: ignore count skips the next N hits
# ========================================
run_test "ignore_count" '
    expect ">"
    send "b debugger_test.obs:51\r"
    expect ">"
    send "ignore 1 2\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "will be ignored|print: type=Int/Byte/Bool, value=3"

# ========================================
# Test 22: until <line> runs to a line in the current frame
# ========================================
run_test "until_line" '
    expect ">"
    send "b debugger_test.obs:46\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "until 47\r"
    expect ">"
    send "p result\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "running until|break: file=|print: type=Int/Byte/Bool, value=120"

# ========================================
# Test 23: breakpoint on a non-executable line is relocated with a note
# ========================================
run_test "nonexec_line" '
    expect ">"
    send "b debugger_test.obs:1\r"
    expect ">"
    send "q\r"
    expect eof
' "has no executable code|added breakpoint"

# ========================================
# Test 24: watchpoint breaks when a watched variable changes
# ========================================
run_test "watchpoint" '
    expect ">"
    send "b debugger_test.obs:51 if n = 3\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "watch n\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "added watchpoint|watch #1 changed"

# ========================================
# Collection sizes. `print` reached through slot 0 into the backing array or
# root node, so a Vector always reported 1, a Map reported a child pointer, and
# printing a List dereferenced its @size as a pointer and crashed. The counts
# below are all different so a header value cannot pass by coincidence.
# ========================================
run_test "print_collections" '
    expect ">"
    send "b debugger_coll_test.obs:35"
    expect ">"
    send "r"
    expect "break:"
    expect ">"
    send "p vec"
    expect ">"
    send "p map"
    expect ">"
    send "p hash"
    expect ">"
    send "p list"
    expect ">"
    send "c"
    expect ">"
    send "q"
    expect eof
' "type=Collection.Vector, size=5|type=Collection.Map, size=4|type=Collection.Hash, size=3|type=Collection.List, size=6" "$COLL_BIN"

# The unboxed collections: element counts, and for a BitSet its bit count and
# how many bits are set.
run_test "print_primitive_collections" '
    expect ">"
    send "b debugger_coll_test.obs:53
"
    expect ">"
    send "r
"
    expect "break:"
    expect ">"
    send "p ints
"
    expect ">"
    send "p reals
"
    expect ">"
    send "p int_map
"
    expect ">"
    send "p int_set
"
    expect ">"
    send "p bits
"
    expect ">"
    send "c
"
    expect ">"
    send "q
"
    expect eof
' "type=Collection.IntVector, size=4|type=Collection.FloatVector, size=2|type=Collection.IntMap, size=2|type=Collection.IntSet, size=3|type=Collection.BitSet, size=100, set=2" "$COLL_BIN"

# ===========================================================================
# Expression evaluator and breakpoint bookkeeping.
#
# Each of these fails on the previous build. Four of the behaviours pinned down
# here used to report SUCCESS while doing the wrong thing, which is why none was
# noticed -- an assertion that a command merely "ran" would still have passed.
# ===========================================================================

# Test 25: 'delete <id>' removes THAT breakpoint, not the one at the current line
run_test "delete_by_id" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "b debugger_eval_test.obs:58\r"
    expect ">"
    send "delete 2\r"
    expect ">"
    send "breaks\r"
    expect ">"
    send "delete 99\r"
    expect ">"
    send "q\r"
    expect eof
' "removed breakpoint #2|break #1:|no breakpoint with id #99" "$EVAL_BIN"

# Test 26: 'unwatch' with no id removes EVERY watchpoint (erase already advances)
run_test "unwatch_all" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "watch zero\r"
    expect ">"
    send "watch five\r"
    expect ">"
    send "watch total\r"
    expect ">"
    send "unwatch\r"
    expect ">"
    send "watches\r"
    expect ">"
    send "q\r"
    expect eof
' "removed 3 watchpoint(s)|no watchpoints defined" "$EVAL_BIN"

# Test 27: 'watches' names the expression it is watching
run_test "watches_show_expression" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "watch five\r"
    expect ">"
    send "watches\r"
    expect ">"
    send "q\r"
    expect eof
' "watch #1: five" "$EVAL_BIN"

# Test 28: an unknown watch id is reported rather than silently ignored
run_test "unwatch_missing_id" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "watch five\r"
    expect ">"
    send "unwatch 42\r"
    expect ">"
    send "q\r"
    expect eof
' "no watchpoint #42" "$EVAL_BIN"

# Test 29: a string literal prints -- it used to print nothing at all
run_test "print_string_literal" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p \"widget\"\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=System.String, value=\"widget\"" "$EVAL_BIN"

# Test 30: a String variable compares equal to its own text.
#
# Asserted as a SINGLE true, not a mixture of true and false. The pre-fix build
# compared the string variable's pointer against the literal's zero, so a test
# that accepted both answers passed on it for the wrong reason.
run_test "string_comparison_equal" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p text = \"widget\"\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Bool, value=true" "$EVAL_BIN"

# Test 30b: unequal text compares false -- the pointer comparison answered false
# for BOTH, so this pins the other direction.
run_test "string_comparison_unequal" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p text <> \"widget\"\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Bool, value=false" "$EVAL_BIN"

# Test 30c: the payoff -- a breakpoint conditional on a string, which was not
# expressible before: the condition never matched and the program ran through.
run_test "string_conditional_break" '
    expect ">"
    send "b debugger_eval_test.obs:58 if text = \"widget\"\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p five\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_eval_test.obs:58'|value=5" "$EVAL_BIN"

# Test 31: true/false are literals, not variable lookups
run_test "boolean_literals" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p true\r"
    expect ">"
    send "p false\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Bool, value=true|print: type=Bool, value=false" "$EVAL_BIN"

# Test 31b: hex literals scan (the scanner cleared its hex flag on the
# leading '0' itself, so 0x literals never reached the base-16 parser)
run_test "hex_literal" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p 0x2a\r"
    expect ">"
    send "p 0x10 + 1\r"
    expect ">"
    send "p 0X7fffffffff\r"
    expect ">"
    send "q\r"
    expect eof
' "value=42|value=17|value=549755813887" "$EVAL_BIN"

# Test 31c: numbers outside their type's range are reported with the
# compiler's wording rather than saturating; -9223372036854775808 is Int's
# minimum, exponents scan, a subnormal is a valid Float, hex is a bit pattern
run_test "numeric_literal_range" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p 1.0e999\r"
    expect ">"
    send "p -99999999999999999999\r"
    expect ">"
    send "p -9223372036854775808\r"
    expect ">"
    send "p 1.5e3\r"
    expect ">"
    send "p 1.0e-310\r"
    expect ">"
    send "p 0xFFFFFFFFFFFFFFFF\r"
    expect ">"
    send "p five\r"
    expect ">"
    send "q\r"
    expect eof
' "Float literal out of range: '1.0e999'|Integer literal out of range: '-99999999999999999999'|value=-9223372036854775808(|type=Float, value=1500|value=1e-310|value=-1(|value=5" "$EVAL_BIN"

# Test 32: Nil is a literal, so an object can be tested for it
run_test "nil_literal" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p empty = Nil\r"
    expect ">"
    send "p holder = Nil\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Bool, value=true|print: type=Bool, value=false" "$EVAL_BIN"

# Test 33: printing an object lists its fields instead of a bare hex address
run_test "print_object_fields" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p holder\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Holder|@count = 7|@ratio = 1.5|@next = Nil" "$EVAL_BIN"

# Test 34: 'set' refuses a value it cannot store instead of writing zero
run_test "set_rejects_string" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "set five = \"oops\"\r"
    expect ">"
    send "p five\r"
    expect ">"
    send "q\r"
    expect eof
' "cannot set: only Int, Char and Float|value=5" "$EVAL_BIN"

# Test 35: a zero numerator is valid modulus
run_test "modulus_zero_numerator" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p zero % five\r"
    expect ">"
    send "q\r"
    expect eof
' "print: type=Int, value=0" "$EVAL_BIN"

# Test 36: division/modulus by zero are reported, not executed
run_test "divide_by_zero" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p five / zero\r"
    expect ">"
    send "p five % zero\r"
    expect ">"
    send "q\r"
    expect eof
' "division by zero|modulus by zero" "$EVAL_BIN"

# Test 37: a class holding only statics shows them
run_test "info_static_only_class" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "info class=Registry\r"
    expect ">"
    send "q\r"
    expect eof
' "class: type=Registry|@seen|@label_text" "$EVAL_BIN"

# Test 38: a leading space no longer breaks every command
run_test "leading_whitespace" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "   p five\r"
    expect ">"
    send "q\r"
    expect eof
' "value=5" "$EVAL_BIN"

# ===========================================================================
# Threads. A spawned VM thread used to run with no debugger attached, so a
# breakpoint inside any thread body never fired. Each of these fails on that
# build.
# ===========================================================================

# Test 39: a breakpoint inside a thread's Run method fires at all
run_test "thread_breakpoint_fires" '
    expect ">"
    send "b debugger_thread_test.obs:38\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_thread_test.obs:38', method='Worker->Run(..)'" "$THREAD_BIN"

# Test 40: the stop belongs to the RIGHT thread (step = id*100)
run_test "thread_conditional_stops_right_thread" '
    expect ">"
    send "b debugger_thread_test.obs:38 if step = 200\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "p step\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "method='Worker->Run(..)'|value=200" "$THREAD_BIN"

# Test 41: 'threads' lists Main plus the workers and marks the stopped one
run_test "threads_lists_workers" '
    expect ">"
    send "b debugger_thread_test.obs:38\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send "threads\r"
    expect ">"
    send "c\r"
    expect ">"
    send "q\r"
    expect eof
' "thread #1: ThreadDebugTest->Main|Worker->Run|(stopped here)" "$THREAD_BIN"

# ===========================================================================
# Models. The compiler writes a class, a lambda and names with a '$' for each:
# none of it is a place to stop, a frame or a name of the program's.
# A pattern that starts with '!' must not appear.
# ===========================================================================

# Test 42: step in from an 'infer' walks the model's own lines, and never line 0
run_test "model_step_in" '
    expect ">"
    send "b debugger_model_test.obs:27\r"
    expect ">"
    send "r\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "s\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_model_test.obs:27', method='ModelSteps->Main(..)'|break: file='debugger_model_test.obs:9', method='Coin->Run(..)'|break: file='debugger_model_test.obs:10', method='Coin->Run(..)'|break: file='debugger_model_test.obs:11', method='Coin->Run(..)'|break: file='debugger_model_test.obs:12', method='Coin->Run(..)'|break: file='debugger_model_test.obs:28', method='ModelSteps->Main(..)'|!debugger_model_test.obs:0|!#{L" "$MODEL_BIN"

# Test 43: step over an 'infer' stays in the caller
run_test "model_step_over" '
    expect ">"
    send "b debugger_model_test.obs:27\r"
    expect ">"
    send "r\r"
    expect ">"
    send "n\r"
    expect ">"
    send "n\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_model_test.obs:28', method='ModelSteps->Main(..)'|break: file='debugger_model_test.obs:29', method='ModelSteps->Main(..)'|!Coin->Run|!debugger_model_test.obs:0" "$MODEL_BIN"

# Test 44: step out of a model's body comes back to the caller of the 'infer'
run_test "model_step_out" '
    expect ">"
    send "b debugger_model_test.obs:10\r"
    expect ">"
    send "r\r"
    expect ">"
    send "d debugger_model_test.obs:10\r"
    expect ">"
    send "j\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_model_test.obs:10', method='Coin->Run(..)'|break: file='debugger_model_test.obs:27', method='ModelSteps->Main(..)'|!debugger_model_test.obs:0" "$MODEL_BIN"

# Test 45: a breakpoint in a lambda the user wrote in a model stops there, and stepping walks its lines and out of it
run_test "model_lambda" '
    expect ">"
    send "b debugger_model_test.obs:18\r"
    expect ">"
    send "r\r"
    expect ">"
    send "p x\r"
    expect ">"
    send "n\r"
    expect ">"
    send "p y\r"
    expect ">"
    send "j\r"
    expect ">"
    send "q\r"
    expect eof
' "break: file='debugger_model_test.obs:18', method='Bend->{lambda 0}(..)'|value=4(0x4)|break: file='debugger_model_test.obs:19', method='Bend->{lambda 0}(..)'|value=7(0x7)|break: file='debugger_model_test.obs:21', method='Bend->Run(..)'|!#{L|!debugger_model_test.obs:0" "$MODEL_BIN"

# Test 46: the stack leaves out what the compiler wrote, and a frame with no source has no file
run_test "model_stack" '
    expect ">"
    send "b debugger_model_test.obs:18\r"
    expect ">"
    send "r\r"
    expect ">"
    send "stack\r"
    expect ">"
    send "frame 7\r"
    expect ">"
    send "q\r"
    expect eof
' "method='Bend->{lambda 0}(a:Int)', file=debugger_model_test.obs:18|method='Bend->Run(a:Int)', file=debugger_model_test.obs:21|System.AI.ProbModel->Run|method='ModelSteps->Main(a:System.String[])', file=debugger_model_test.obs:29|no such frame|!#{L|!debugger_model_test.obs:0|!file=:-1" "$MODEL_BIN"

# Test 47: the names the compiler wrote are not listed, printed, set or watched; the program's own are
run_test "model_names" '
    expect ">"
    send "b debugger_model_test.obs:12\r"
    expect ">"
    send "r\r"
    expect ">"
    send "locals\r"
    expect ">"
    send "p prob\$trace\r"
    expect ">"
    send "set prob\$trace = 1\r"
    expect ">"
    send "watch prob\$trace\r"
    expect ">"
    send "set prob__total = 9\r"
    expect ">"
    send "p prob__total\r"
    expect ">"
    send "p prob\$\r"
    expect ">"
    send "q\r"
    expect eof
' "heads -> |prob__total -> |Unknown token: '\$'|set: value=9(0x9)|print: type=Int/Byte/Bool, value=9(0x9)|!trace -> |!type=System.AI.ProbTrace" "$MODEL_BIN"

# Test 48: an escape takes the digits the compiler gives it: four after \u, two after \x, up to three octal.
# expect's braces keep the backslashes; the last command proves the prompt survived the errors.
run_test "escape_digits" '
    expect ">"
    send "b debugger_eval_test.obs:56\r"
    expect ">"
    send "r\r"
    expect "break:"
    expect ">"
    send {p text = "w\u0069dget"}
    send "\r"
    expect ">"
    send {p "c\x4142"}
    send "\r"
    expect ">"
    send {p "d\1012"}
    send "\r"
    expect ">"
    send {p "\u69"}
    send "\r"
    expect ">"
    send {p '"'"'\x5a'"'"'}
    send "\r"
    expect ">"
    send {p '"'"'\u5a'"'"' = five}
    send "\r"
    expect ">"
    send "p five\r"
    expect ">"
    send "q\r"
    expect eof
' "type=Bool, value=true|value=\"cA42\"|value=\"dA2\"|Invalid escape sequence in a string|type=Char, value=Z|Expected expression|value=5(0x5)" "$EVAL_BIN"

echo ""
echo "========================================"
echo "  Results: $PASS_COUNT passed, $FAIL_COUNT failed"
echo "========================================"

# Clean up
rm -f "$TEST_BIN" "$EVAL_BIN" "$THREAD_BIN" "$MODEL_BIN"

[ $FAIL_COUNT -eq 0 ] && exit 0 || exit 1
