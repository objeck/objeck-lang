#!/bin/bash
#
# soak.sh <hours> <outdir>
#
# Release soak for a built Objeck tree (Linux, any arch; also WSL2). Runs for <hours>
# (fractions are fine: 0.1667 = ten minutes) four streams side by side, all at nice 19 and
# pinned to a set of CPUs so a gate on the same machine keeps the rest:
#
#   reg    the whole regression suite, rotating through five modes at reduced parallelism:
#          default | OBJECK_JIT_THRESHOLD=1 | OBJECK_GC_VERIFY=1 |
#          JIT threshold 1 + OBJECK_JIT_PATCH_VERIFY=1 | --jit=off
#   loops  the repeat-loop tests that guard this release's concurrency fixes, each in default
#          and JIT threshold 1, with busy-loop contention and alternating wide / narrow
#          (two CPU) affinity so interleavings vary
#   probe  tools/cicd/stress_probe.py run, cycle after cycle
#   leak   one long-lived obr running tools/soak/leak_workload.obs (allocation, threads,
#          loopback sockets, MCP service+client+bridge); RSS, descriptors, threads and
#          mappings sampled every minute; fails on monotonic growth past a threshold
#
# Stop-on-first-failure: any non-zero exit, hang (killed after SOAK_TEST_TIMEOUT, with a gdb
# stack of the hung obr when gdb exists), signal death, sanitizer report, or output that
# changes after it was stable writes outdir/failures/<n>/ (command, environment, stdout,
# stderr, stack) and ends the soak with exit 1. Tests that skip themselves (api_* needing a
# key or Ollama print SKIP: and exit 0) are not failures.
#
# Read progress:   tail -n 3 <outdir>/heartbeat.log      (one line per 15 minutes)
# Final result:    cat <outdir>/summary.txt              (written on every exit; exit status
#                  0 = clean, 1 = failure, 2 = could not start)
#
# Run it from a checkout whose deploy tree is built (core/release/deploy-<arch>/bin or
# core/release/deploy/bin). It never writes into the checkout: tests run in copies under
# <outdir>/work. Tuning is by environment, all optional:
#   SOAK_CPUS         CPU list for taskset (default: upper half of the CPUs when there are
#                     16 or more, else no pinning). "none" disables pinning.
#   SOAK_BURN         busy loops for contention (default min(4, cpus/4), at least 1)
#   SOAK_REG_SHARDS   regression processes side by side (default 2; 1 under 8 CPUs)
#   SOAK_LOOP_REPS    runs of one test in one mode per visit (default 8)
#   SOAK_TEST_TIMEOUT seconds before a loop run counts as hung (default 120)
#   SOAK_REG_TIMEOUT  TEST_TIMEOUT for the regression runner (default 180)
#   SOAK_HB_SEC       heartbeat period (default 900)
#   SOAK_SAMPLE_SEC   leak sample period (default 60)
#   SOAK_COMPONENTS   comma list of reg,loops,probe,leak (default all four)
#   SOAK_REG_MODES    comma list of modes for reg (default all five)
#   SOAK_LOOP_TESTS   comma list of test names for loops (default the release list)
#   SOAK_LOOP_EXTRA   extra .obs files for loops, comma list of paths (compiled like the rest)
#   SOAK_PROBE_RUNS   runs per fixture and mode per probe cycle (default 3)
#   SOAK_PROBE_ARGS   extra stress_probe.py arguments (for example "--fixtures jit_gc_stress")
#   SOAK_GRACE_SEC    after the time is up, how long a unit that started may still finish
#                     before it is cut (default 1200); a cut unit is not a failure
#   SOAK_LEAK_PAUSE_MS  pause per workload iteration (default 20: ~40 iterations/s, so loopback
#                     connections in TIME_WAIT stay far below the ephemeral port range)
#   SOAK_LEAK_RSS_MB / SOAK_LEAK_FDS / SOAK_LEAK_THREADS / SOAK_LEAK_MAPS
#                     growth that fails the leak watch (defaults 256 MB, 32, 16, 256)
#   SOAK_KNOWN_ENV    regex of regression test names whose failure is environmental
#                     (default ^api_)
#
# POSIX tools only apart from `timeout` (GNU coreutils; perl fallback) and optionally
# taskset and gdb. Bash 3.2-safe: no associative arrays, mapfile or ${x,,}.

HOURS="${1:-}"
OUT="${2:-}"
if [ -z "$HOURS" ] || [ -z "$OUT" ]; then
	echo "usage: soak.sh <hours> <outdir>" >&2
	exit 2
fi

SELF="$0"
case "$SELF" in /*) ;; *) SELF="$(pwd)/$SELF" ;; esac
HERE="$(cd "$(dirname "$SELF")" && pwd)"
NCPU="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

# ---- affinity and priority: re-exec once under nice + taskset ---------------------------
if [ -z "${SOAK_PINNED:-}" ]; then
	if [ -z "${SOAK_CPUS:-}" ]; then
		if [ "$NCPU" -ge 16 ]; then SOAK_CPUS="$((NCPU / 2))-$((NCPU - 1))"; else SOAK_CPUS=none; fi
	fi
	export SOAK_CPUS SOAK_PINNED=1
	if [ "$SOAK_CPUS" != none ] && command -v taskset >/dev/null 2>&1; then
		exec nice -n 19 taskset -c "$SOAK_CPUS" bash "$SELF" "$@"
	fi
	[ "$SOAK_CPUS" != none ] && echo "soak: taskset not found, running unpinned" >&2
	SOAK_CPUS=none
	export SOAK_CPUS
	exec nice -n 19 bash "$SELF" "$@"
fi

# ---- locate the checkout and its deploy tree --------------------------------------------
SRC="$(cd "$HERE/../.." && pwd)"
case "$(uname -m)" in x86_64|amd64) ARCH=x64 ;; *) ARCH=arm64 ;; esac
BIN=""
for d in "$SRC/core/release/deploy-$ARCH/bin" "$SRC/core/release/deploy/bin"; do
	[ -x "$d/obr" ] && [ -x "$d/obc" ] && { BIN="$d"; break; }
done
if [ -z "$BIN" ]; then
	echo "soak: no built deploy tree under $SRC/core/release (deploy-$ARCH/bin or deploy/bin)" >&2
	exit 2
fi
OBR="$BIN/obr"
OBC="$BIN/obc"

mkdir -p "$OUT" || exit 2
OUT="$(cd "$OUT" && pwd)"
if [ -e "$OUT/STARTED" ]; then
	echo "soak: $OUT already holds a soak (STARTED exists); use a new outdir" >&2
	exit 2
fi
mkdir -p "$OUT/counts" "$OUT/state" "$OUT/failures" "$OUT/work" "$OUT/obe" "$OUT/reg" "$OUT/loops" "$OUT/probe" "$OUT/leak" "$OUT/pids"

# ---- configuration ------------------------------------------------------------------------
: "${SOAK_BURN:=$((NCPU / 4))}"
[ "$SOAK_BURN" -gt 4 ] && SOAK_BURN=4
[ "$SOAK_BURN" -lt 1 ] && SOAK_BURN=1
if [ -z "${SOAK_REG_SHARDS:-}" ]; then
	if [ "$NCPU" -ge 8 ]; then SOAK_REG_SHARDS=2; else SOAK_REG_SHARDS=1; fi
fi
: "${SOAK_LOOP_REPS:=8}"
: "${SOAK_TEST_TIMEOUT:=120}"
: "${SOAK_REG_TIMEOUT:=180}"
: "${SOAK_HB_SEC:=900}"
: "${SOAK_SAMPLE_SEC:=60}"
: "${SOAK_COMPONENTS:=reg,loops,probe,leak}"
: "${SOAK_REG_MODES:=default,jit1,gcverify,jit1patch,jitoff}"
: "${SOAK_PROBE_RUNS:=3}"
: "${SOAK_PROBE_ARGS:=}"
: "${SOAK_GRACE_SEC:=1200}"
: "${SOAK_LEAK_RSS_MB:=256}"
: "${SOAK_LEAK_FDS:=32}"
: "${SOAK_LEAK_THREADS:=16}"
: "${SOAK_LEAK_MAPS:=256}"
: "${SOAK_KNOWN_ENV:=^api_}"
: "${SOAK_LOOP_TESTS:=thread_fault_join_many,agent_worker_release_test,agent_reaper_first_use_test,socket_readline_bare_cr,socket_line_cr_select,udp_close_under_read,udp_fallback_close,dtls_close_races,websocket_handshake,websocket_secure_frames,mcp_bridge_concurrent_test,nlp_first_use_threads,thread_restart_unjoined,vmflag:tls_select_read}"
: "${SOAK_LOOP_EXTRA:=}"

# the knobs a mode sets are cleared from the inherited environment so "default" is default
unset OBJECK_JIT_THRESHOLD OBJECK_JIT_DISABLE OBJECK_NURSERY OBJECK_GC_VERIFY OBJECK_GC_VERIFY_INJECT \
	OBJECK_VM_ARGS OBJECK_JIT_PATCH_VERIFY OBJECK_GC_TRACE
export OBJECK_LIB_PATH="$(cd "$BIN/../lib" 2>/dev/null && pwd)"
if [ -d "$BIN/../lib/native" ]; then
	NATIVE="$(cd "$BIN/../lib/native" && pwd)"
	export LD_LIBRARY_PATH="$NATIVE:${LD_LIBRARY_PATH:-}"
	export DYLD_LIBRARY_PATH="$NATIVE:${DYLD_LIBRARY_PATH:-}"
fi

# CPUs for the narrow runs: the first two of the allowed set
FIRST_CPU=0
if [ "$SOAK_CPUS" != none ]; then
	FIRST_CPU="${SOAK_CPUS%%[-,]*}"
fi
NARROW="$FIRST_CPU,$((FIRST_CPU + 1))"
HAVE_TASKSET=0
command -v taskset >/dev/null 2>&1 && HAVE_TASKSET=1
HAVE_GDB=0
command -v gdb >/dev/null 2>&1 && HAVE_GDB=1
# With kernel.yama.ptrace_scope=1 (Ubuntu's default) gdb may only attach to its own descendants,
# and the watchdog's gdb is a sibling of the test process. This prefix sets PR_SET_PTRACER_ANY
# in the process and then execs the real command, so a hung obr can still be unwound.
PTR=()
if [ $HAVE_GDB -eq 1 ] && command -v python3 >/dev/null 2>&1; then
	PTR=(python3 -c 'import ctypes,os,sys; ctypes.CDLL(None).prctl(0x59616d61, ctypes.c_ulong(-1).value, 0, 0, 0); os.execvp(sys.argv[1], sys.argv[1:])')
fi

START_EPOCH="$(date +%s)"
DEADLINE="$(awk -v s="$START_EPOCH" -v h="$HOURS" 'BEGIN { printf "%d", s + h * 3600 }')"
HARD_DEADLINE=$((DEADLINE + SOAK_GRACE_SEC))
COMMIT="$(cd "$SRC" && git rev-parse HEAD 2>/dev/null || echo unknown)"
date -u +%Y-%m-%dT%H:%M:%SZ > "$OUT/STARTED"

now() { date +%s; }
stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
log() { echo "$(stamp) $*" >> "$OUT/soak.log"; }
stopped() { [ -e "$OUT/STOP" ]; }
in_time() { [ "$(now)" -lt "$DEADLINE" ]; }
has() { case ",$SOAK_COMPONENTS," in *",$1,"*) return 0 ;; esac; return 1; }

# ---- small helpers --------------------------------------------------------------------------
inc() {   # inc <key> [by]: a counter file; one writer per key
	local f="$OUT/counts/$1" v=0
	[ -f "$f" ] && v="$(cat "$f")"
	echo $((v + ${2:-1})) > "$f.tmp" && mv "$f.tmp" "$f"
}
count() { [ -f "$OUT/counts/$1" ] && cat "$OUT/counts/$1" || echo 0; }

descendants() {   # every descendant pid of $1, children before their children's children
	ps -A -o pid= -o ppid= 2>/dev/null | awk -v root="$1" '
		{ pp[NR] = $1; par[NR] = $2; n = NR }
		END {
			queue[1] = root; head = 1; tail = 1
			while (head <= tail) {
				cur = queue[head++]
				for (i = 1; i <= n; i++) if (par[i] == cur) { queue[++tail] = pp[i]; print pp[i] }
			}
		}'
}
kill_tree() {   # kill_tree <pid> [signal]: only a pid this script started and what it started
	local p="$1" sig="${2:-KILL}" d
	for d in $(descendants "$p" | sort -rn); do kill "-$sig" "$d" 2>/dev/null; done
	kill "-$sig" "$p" 2>/dev/null
}

# timeout -s KILL when there is one, else a perl alarm wrapper (macOS without coreutils)
if command -v timeout >/dev/null 2>&1; then
	TMO() { local t="$1"; shift; timeout -s KILL "$t" "$@"; }
else
	TMO() { local t="$1"; shift; perl -e '$l=shift; $p=fork(); exit 127 unless defined $p; if($p==0){exec @ARGV; exit 127} $SIG{ALRM}=sub{kill 9,$p; waitpid($p,0); exit 137}; alarm $l; waitpid($p,0); alarm 0; exit(($?&127)?128+($?&127):$?>>8)' "$t" "$@"; }
fi

SANITIZER_RE='ERROR: (Address|Leak|Thread|Memory)Sanitizer|WARNING: ThreadSanitizer|SUMMARY: [A-Za-z]*Sanitizer|runtime error: |terminate called|Segmentation fault|Assertion .* failed|double free|corrupted (size|double)|\*\*\* (stack smashing|glibc detected)'

# capture_failure <kind> <what> <cmd-string> <env-string> <stdout-file> <stderr-file> [extra files...]
capture_failure() {
	local kind="$1" what="$2" cmd="$3" envs="$4" so="$5" se="$6" n d f
	shift 6
	stopped && return 1
	n=1
	while ! mkdir "$OUT/failures/$n" 2>/dev/null; do n=$((n + 1)); done
	d="$OUT/failures/$n"
	{
		echo "kind: $kind"
		echo "what: $what"
		echo "when: $(stamp)"
		echo "elapsed: $(( $(now) - START_EPOCH ))s"
		echo "commit: $COMMIT"
		echo "host: $(hostname) $(uname -sr) $(uname -m)"
		echo "load: $(cut -d' ' -f1-3 /proc/loadavg 2>/dev/null)"
		echo "cpus: $SOAK_CPUS (narrow set $NARROW)"
		echo "core_pattern: $(cat /proc/sys/kernel/core_pattern 2>/dev/null)"
	} > "$d/what.txt"
	echo "$cmd" > "$d/cmd.txt"
	echo "cd: $(pwd)" >> "$d/cmd.txt"
	echo "$envs" > "$d/env_mode.txt"
	env | grep -E '^(OBJECK|SOAK|LD_LIBRARY_PATH|TEST_TIMEOUT|REGRESSION)' | sort > "$d/env.txt"
	[ -n "$so" ] && [ -f "$so" ] && cp "$so" "$d/stdout.txt"
	[ -n "$se" ] && [ -f "$se" ] && cp "$se" "$d/stderr.txt"
	for f in "$@"; do
		[ -e "$f" ] && cp -R "$f" "$d/" 2>/dev/null
	done
	{ echo "$n $kind $what"; } >> "$OUT/FAILED.tmp"
	echo "$n $kind: $what" > "$OUT/FAILED"
	log "FAILURE $n $kind: $what"
	return 0
}

# ---- workspace copies: tests run in copies so the checkout stays clean ------------------
mkstream() {   # mkstream <dir>: the checkout's top level linked, programs/regression copied
	local d="$1" e b
	mkdir -p "$d/programs"
	for e in "$SRC"/*; do
		b="$(basename "$e")"
		[ "$b" = programs ] && continue
		ln -s "$e" "$d/$b"
	done
	for e in "$SRC"/programs/*; do
		b="$(basename "$e")"
		if [ "$b" = regression ]; then cp -R "$e" "$d/programs/regression"; else ln -s "$e" "$d/programs/$b"; fi
	done
}

# ---- watchdog run ----------------------------------------------------------------------------
# wd_run <timeout> <stdout> <stderr> <cmd...>   sets WD_RC (124 = hung, killed) and WD_STACK
WD_RC=0
WD_STACK=""
wd_run() {
	local t="$1" so="$2" se="$3" pid waited=0 p
	shift 3
	WD_STACK=""
	TMO $((t + 30)) "$@" > "$so" 2> "$se" &
	pid=$!
	while kill -0 "$pid" 2>/dev/null; do
		sleep 0.25
		waited=$((waited + 1))
		if [ $waited -ge $((t * 4)) ]; then
			if [ $HAVE_GDB -eq 1 ]; then
				WD_STACK="$so.stack"
				: > "$WD_STACK"
				for p in $(descendants "$pid") "$pid"; do
					case "$(ps -o comm= -p "$p" 2>/dev/null)" in
						obr*) echo "=== gdb: thread apply all bt, pid $p" >> "$WD_STACK"
						      gdb -p "$p" -batch -ex "thread apply all bt" >> "$WD_STACK" 2>&1 ;;
					esac
				done
			fi
			kill_tree "$pid" KILL
			wait "$pid" 2>/dev/null
			WD_RC=124
			return 0
		fi
	done
	wait "$pid"
	WD_RC=$?
}

# ---- background contention -----------------------------------------------------------------
start_burners() {
	local i p
	for i in $(seq 1 "$SOAK_BURN"); do
		if [ $i -le 2 ] && [ $HAVE_TASKSET -eq 1 ]; then
			# the first two spin on exactly the CPUs the narrow runs use
			taskset -c "$NARROW" sh -c 'while :; do :; done' &
		else
			sh -c 'while :; do :; done' &
		fi
		echo $! >> "$OUT/pids/burn"
		disown $! 2>/dev/null
	done
}

# ---- stream: regression ----------------------------------------------------------------------
mode_env() {   # mode -> "VAR=val ..." (empty for default)
	case "$1" in
		default) echo "" ;;
		jit1) echo "OBJECK_JIT_THRESHOLD=1" ;;
		gcverify) echo "OBJECK_GC_VERIFY=1" ;;
		jit1patch) echo "OBJECK_JIT_THRESHOLD=1 OBJECK_JIT_PATCH_VERIFY=1" ;;
		jitoff) echo "OBJECK_VM_ARGS=--jit=off" ;;
		*) echo "" ;;
	esac
}

reg_stream() {
	local ws="$OUT/work/reg" iter=0 modes mode menv i rc pids shard_logs dur est t0 res line
	mkstream "$ws"
	IFS=',' read -r -a modes <<< "$SOAK_REG_MODES"
	declare -a last_dur
	while ! stopped && in_time; do
		for mode in "${modes[@]}"; do
			stopped && break
			in_time || break
			est="$(cat "$OUT/state/reg_dur_$mode" 2>/dev/null || echo 0)"
			# a unit that will not fit in the time left is not started (the first one always is)
			[ "$est" -gt 0 ] && [ $(( $(now) + est )) -gt "$HARD_DEADLINE" ] && continue
			iter=$((iter + 1))
			menv="$(mode_env "$mode")"
			t0="$(now)"
			shard_logs=""
			pids=""
			for i in $(seq 0 $((SOAK_REG_SHARDS - 1))); do
				(
					cd "$ws/programs/regression" || exit 99
					# shellcheck disable=SC2086
					env $menv TEST_TIMEOUT="$SOAK_REG_TIMEOUT" REGRESSION_SHARD="$i/$SOAK_REG_SHARDS" \
						./run_regression.sh "$ARCH" > "$OUT/reg/${iter}_${mode}_s$i.log" 2>&1
					echo $? > "$OUT/reg/${iter}_${mode}_s$i.rc"
				) &
				echo $! >> "$OUT/pids/reg"
				pids="$pids $!"
			done
			# wait for the shards, cutting them if the grace period runs out
			while :; do
				local alive=0 p
				for p in $pids; do kill -0 "$p" 2>/dev/null && alive=1; done
				[ $alive -eq 0 ] && break
				if [ "$(now)" -gt "$HARD_DEADLINE" ] || stopped; then
					for p in $pids; do kill_tree "$p" KILL; done
					log "reg: $mode cut at the end of the soak"
					break 2
				fi
				sleep 2
			done
			wait
			dur=$(( $(now) - t0 ))
			echo "$dur" > "$OUT/state/reg_dur_$mode"
			local pass=0 skip=0 fail=0 failed_names=""
			for i in $(seq 0 $((SOAK_REG_SHARDS - 1))); do
				rc="$(cat "$OUT/reg/${iter}_${mode}_s$i.rc" 2>/dev/null || echo 98)"
				res="$OUT/reg/${iter}_${mode}_s$i.log"
				line="$(grep -E 'Results: [0-9]+ passed' "$res" | tail -1)"
				pass=$((pass + $(echo "$line" | sed -n 's/.*Results: \([0-9]*\) passed.*/\1/p' | awk '{print $1+0}')))
				skip=$((skip + $(echo "$line" | sed -n 's/.* \([0-9]*\) skipped.*/\1/p' | awk '{print $1+0}')))
				if [ -z "$line" ] || [ "$rc" != 0 ]; then
					fail=$((fail + 1))
					failed_names="$failed_names $(awk '/^Running: /{n=$2; sub(/\.\.\.$/,"",n)} /\[FAIL\]/{print n}' "$res" | tr '\n' ' ')"
					[ -z "$line" ] && failed_names="$failed_names (shard $i produced no result line, rc=$rc)"
				fi
			done
			inc "reg.$mode.runs"
			inc "reg.$mode.pass" "$pass"
			inc "reg.$mode.skip" "$skip"
			if [ $fail -gt 0 ]; then
				# environmental tests (api_* needing a key or Ollama) are not the soak's business
				local real=""
				for t in $failed_names; do
					echo "$t" | grep -Eq "$SOAK_KNOWN_ENV" && { echo "$(stamp) $mode $t (known environmental)" >> "$OUT/known_env.log"; continue; }
					real="$real $t"
				done
				if [ -n "$(echo "$real" | tr -d ' ')" ] || echo "$failed_names" | grep -q "no result line"; then
					local extra="" nm
					for nm in $failed_names; do
						for f in "$ws/programs/regression/results/${nm}_output.txt" "$ws/programs/regression/results/${nm}_compile.log"; do
							[ -f "$f" ] && extra="$extra $f"
						done
					done
					# shellcheck disable=SC2086
					capture_failure regression "mode $mode: failed:${real:-$failed_names}" \
						"env $menv TEST_TIMEOUT=$SOAK_REG_TIMEOUT REGRESSION_SHARD=<i>/$SOAK_REG_SHARDS ./run_regression.sh $ARCH  (in $ws/programs/regression)" \
						"$menv" "" "" "$OUT/reg/${iter}_${mode}_s"*.log $extra
					return
				fi
			fi
		done
		[ ${#modes[@]} -eq 0 ] && break
	done
}

# ---- stream: repeat-loop tests --------------------------------------------------------------
LOOP_LIST=""   # name:libs:kind lines for the tests that exist
LOOP_ABSENT=""
build_loop_list() {
	local ws="$OUT/work/loops" t f libs extra name rc
	mkstream "$ws"
	for t in $(echo "$SOAK_LOOP_TESTS" | tr ',' ' '); do
		case "$t" in
			vmflag:*)
				name="${t#vmflag:}"
				if grep -q "def check_$name(" "$ws/programs/regression/run_vm_flag_tests.py" 2>/dev/null; then
					LOOP_LIST="$LOOP_LIST $t"
				else
					LOOP_ABSENT="$LOOP_ABSENT $t"
				fi
				;;
			*)
				if [ -f "$ws/programs/regression/$t.obs" ]; then
					LOOP_LIST="$LOOP_LIST test:$t"
				else
					LOOP_ABSENT="$LOOP_ABSENT $t"
				fi
				;;
		esac
	done
	# extra programs (a path each): copied in and run like the rest; used to prove the failure path
	for f in $(echo "$SOAK_LOOP_EXTRA" | tr ',' ' '); do
		if [ -f "$f" ]; then
			name="$(basename "$f" .obs)"
			cp "$f" "$ws/programs/regression/$name.obs"
			LOOP_LIST="$LOOP_LIST test:$name"
		else
			LOOP_ABSENT="$LOOP_ABSENT $f"
		fi
	done
	echo "$LOOP_ABSENT" > "$OUT/state/loops_absent"
	for t in $LOOP_LIST; do
		case "$t" in
			test:*)
				name="${t#test:}"
				libs="cipher,collect,xml,json"
				extra="$(grep -m1 '# EXTRA_LIBS:' "$ws/programs/regression/$name.obs" 2>/dev/null | sed 's/.*# EXTRA_LIBS:[[:space:]]*//' | tr -d '\r ')"
				[ -n "$extra" ] && libs="$libs,$extra"
				( cd "$BIN" && "$OBC" -src "$ws/programs/regression/$name.obs" -lib "$libs" -opt s3 -dest "$OUT/obe/$name.obe" ) > "$OUT/obe/$name.compile.log" 2>&1
				rc=$?
				if [ $rc -ne 0 ] || [ ! -f "$OUT/obe/$name.obe" ]; then
					capture_failure compile "$name does not compile (rc=$rc)" "$OBC -src $name.obs -lib $libs -opt s3 -dest $name.obe" "" "$OUT/obe/$name.compile.log" ""
					return 1
				fi
				;;
		esac
	done
	return 0
}

loop_stream() {
	local ws="$OUT/work/loops" t name mode menv rep k key aff wide hash stable runs h1 h2 h3 so se cmdstr n_runs=0 is_wide=0
	build_loop_list || return
	log "loops: ${LOOP_LIST} (absent:${LOOP_ABSENT:- none})"
	if [ -z "$LOOP_LIST" ]; then log "loops: nothing to run"; return; fi
	while ! stopped && in_time; do
		for t in $LOOP_LIST; do
			for mode in default jit1; do
				stopped && return
				in_time || break 3
				menv=""
				[ "$mode" = jit1 ] && menv="OBJECK_JIT_THRESHOLD=1"
				name="${t#*:}"
				reps="$SOAK_LOOP_REPS"
				case "$t" in vmflag:*) reps=2 ;; esac
				for rep in $(seq 1 "$reps"); do
					stopped && return
					in_time || break 3
					# alternate wide (the allowed CPUs) and narrow (two CPUs shared with the burners)
					is_wide=$((1 - is_wide))
					aff=()
					if [ $HAVE_TASKSET -eq 1 ] && [ $is_wide -eq 0 ]; then aff=(taskset -c "$NARROW"); fi
					key="loop.$name.$mode"
					so="$OUT/loops/cur.out"
					se="$OUT/loops/cur.err"
					case "$t" in
						vmflag:*)
							cmdstr="env $menv ${aff[*]} python3 run_vm_flag_tests.py $BIN --only $name  (in $ws/programs/regression)"
							( cd "$ws/programs/regression" && wd_run "$((SOAK_TEST_TIMEOUT * 3))" "$so" "$se" env $menv "${aff[@]}" python3 run_vm_flag_tests.py "$BIN" --only "$name" ; echo "$WD_RC" > "$OUT/loops/cur.rc"; echo "$WD_STACK" > "$OUT/loops/cur.stackpath" )
							WD_RC="$(cat "$OUT/loops/cur.rc")"; WD_STACK="$(cat "$OUT/loops/cur.stackpath")"
							;;
						*)
							cmdstr="env $menv ${aff[*]} $OBR $OUT/obe/$name.obe  (in $ws/programs/regression)"
							( cd "$ws/programs/regression" && wd_run "$SOAK_TEST_TIMEOUT" "$so" "$se" env $menv "${aff[@]}" "${PTR[@]}" "$OBR" "$OUT/obe/$name.obe" ; echo "$WD_RC" > "$OUT/loops/cur.rc"; echo "$WD_STACK" > "$OUT/loops/cur.stackpath" )
							WD_RC="$(cat "$OUT/loops/cur.rc")"; WD_STACK="$(cat "$OUT/loops/cur.stackpath")"
							;;
					esac
					stopped && return
					local why=""
					if [ "$WD_RC" = 124 ]; then
						why="hung: no exit after ${SOAK_TEST_TIMEOUT}s"
					elif [ "$WD_RC" != 0 ]; then
						why="exit status $WD_RC"
						[ "$WD_RC" -gt 128 ] && why="$why (signal $((WD_RC - 128)))"
					elif grep -Eq "$SANITIZER_RE" "$so" "$se" 2>/dev/null; then
						why="sanitizer or crash report in the output"
					fi
					# a SKIP: line means the test did not run its checks (no network, no tool): counted apart
					if [ -z "$why" ] && grep -q '^SKIP:' "$so" 2>/dev/null; then
						inc "$key.skip"
					fi
					# output stability: a normalized stdout hash must match once three runs agreed
					if [ -z "$why" ]; then
						case "$t" in
							test:*)
								h1="$(sed 's/[0-9][0-9]*/N/g' "$so" | cksum | cut -d' ' -f1-2)"
								runs="$(count "$key")"
								if [ -f "$OUT/state/$key.stable" ]; then
									if [ "$h1" != "$(cat "$OUT/state/$key.stable")" ]; then
										why="output changed from its stable form"
									fi
								else
									echo "$h1" >> "$OUT/state/$key.hashes"
									if [ "$(wc -l < "$OUT/state/$key.hashes")" -ge 3 ]; then
										if [ "$(sort -u "$OUT/state/$key.hashes" | wc -l)" -eq 1 ]; then
											echo "$h1" > "$OUT/state/$key.stable"
										else
											echo "unstable" > "$OUT/state/$key.nondeterministic"
											echo "$h1" > "$OUT/state/$key.stable.none"
										fi
									fi
								fi
								;;
						esac
					fi
					if [ -n "$why" ]; then
						local extras=""
						[ -n "$WD_STACK" ] && [ -f "$WD_STACK" ] && extras="$WD_STACK"
						# a crash leaves no core where core_pattern pipes to apport: replay the run under gdb
						# a few times for a stack (best effort: a race that does not recur gives none)
						if [ "$WD_RC" -gt 128 ] && [ "$WD_RC" != 137 ] && [ $HAVE_GDB -eq 1 ] && [ "${t#test:}" != "$t" ]; then
							local r
							for r in 1 2 3; do
								( cd "$ws/programs/regression" && TMO "$((SOAK_TEST_TIMEOUT * 2))" env $menv gdb -batch -ex run -ex "thread apply all bt" --args "$OBR" "$OUT/obe/$name.obe" > "$OUT/loops/replay.txt" 2>&1 )
								grep -q "received signal" "$OUT/loops/replay.txt" && break
							done
							extras="$extras $OUT/loops/replay.txt"
						fi
						capture_failure loop "$name [$mode, $([ $is_wide -eq 1 ] && echo wide || echo narrow)]: $why" "$cmdstr" "$menv" "$so" "$se" $extras
						return
					fi
					inc "$key"
				done
			done
		done
		inc "loops.cycles"
	done
}

# ---- stream: stress_probe -------------------------------------------------------------------
probe_stream() {
	local ws="$OUT/work/probe" cycle=0 rc od
	mkstream "$ws"
	while ! stopped && in_time; do
		cycle=$((cycle + 1))
		od="$OUT/probe/cycle_$cycle"
		mkdir -p "$od"
		(
			cd "$ws" || exit 99
			# shellcheck disable=SC2086
			TMO $((SOAK_GRACE_SEC + $(awk -v d="$DEADLINE" -v n="$(now)" 'BEGIN{x=d-n; if(x<600)x=600; printf "%d", x}'))) \
				python3 tools/cicd/stress_probe.py run --bin "$BIN" --out "$od/results" --src-dir programs/regression \
				--runs "$SOAK_PROBE_RUNS" --jobs 1 --timeout 300 $SOAK_PROBE_ARGS > "$od/stdout.txt" 2> "$od/stderr.txt"
			echo $? > "$od/rc"
		) &
		local ppid=$!
		echo "$ppid" >> "$OUT/pids/probe"
		while kill -0 "$ppid" 2>/dev/null; do
			if stopped || [ "$(now)" -gt "$HARD_DEADLINE" ]; then kill_tree "$ppid" KILL; log "probe: cycle $cycle cut"; return; fi
			sleep 2
		done
		wait "$ppid" 2>/dev/null
		rc="$(cat "$od/rc" 2>/dev/null || echo 98)"
		stopped && return
		if [ "$rc" != 0 ]; then
			capture_failure probe "stress_probe cycle $cycle exited $rc" \
				"python3 tools/cicd/stress_probe.py run --bin $BIN --out $od/results --runs $SOAK_PROBE_RUNS --jobs 1 --timeout 300 $SOAK_PROBE_ARGS" \
				"" "$od/stdout.txt" "$od/stderr.txt" "$od/results"
			return
		fi
		inc "probe.cycles"
	done
}

# ---- stream: leak watch ---------------------------------------------------------------------
# metric <pid> -> "rss_kb fds threads maps"
sample_proc() {
	local p="$1" rss thr fds maps
	rss="$(awk '/^VmRSS:/{print $2}' "/proc/$p/status" 2>/dev/null)"
	thr="$(awk '/^Threads:/{print $2}' "/proc/$p/status" 2>/dev/null)"
	fds="$(ls "/proc/$p/fd" 2>/dev/null | wc -l)"
	maps="$(wc -l < "/proc/$p/maps" 2>/dev/null)"
	echo "${rss:-0} ${fds:-0} ${thr:-0} ${maps:-0}"
}

# leak_verdict <samples.tsv> -> prints "OK ..." or "LEAK <metric> <from> -> <to>"
leak_verdict() {
	awk -v rss_t="$((SOAK_LEAK_RSS_MB * 1024))" -v fd_t="$SOAK_LEAK_FDS" -v th_t="$SOAK_LEAK_THREADS" -v mp_t="$SOAK_LEAK_MAPS" '
	function median(arr, lo, hi,    i, j, t, n, tmp) {
		n = 0
		for (i = lo; i <= hi; i++) tmp[++n] = arr[i]
		for (i = 2; i <= n; i++) { t = tmp[i]; j = i - 1; while (j > 0 && tmp[j] > t) { tmp[j+1] = tmp[j]; j-- } tmp[j+1] = t }
		return (n % 2) ? tmp[(n+1)/2] : (tmp[n/2] + tmp[n/2+1]) / 2
	}
	{ n++; v[1, n] = $2; v[2, n] = $3; v[3, n] = $4; v[4, n] = $5 }
	END {
		warm = int(n / 5); if (warm < 5) warm = 5          # skip the first fifth: heap and pools warming up
		m = n - warm
		if (m < 24) { print "OK too-few-samples " n; exit }
		B = 8
		split("rss fds threads maps", name, " ")
		thr[1] = rss_t; thr[2] = fd_t; thr[3] = th_t; thr[4] = mp_t
		tol[1] = 8192; tol[2] = 0; tol[3] = 0; tol[4] = 8
		for (k = 1; k <= 4; k++) {
			for (b = 1; b <= B; b++) {
				lo = warm + int((b-1) * m / B) + 1; hi = warm + int(b * m / B)
				for (i = lo; i <= hi; i++) col[i] = v[k, i]
				med[b] = median(col, lo, hi)
			}
			mono = 1
			for (b = 2; b <= B; b++) if (med[b] < med[b-1] - tol[k]) mono = 0
			growth = med[B] - med[1]
			if (mono && growth > thr[k]) { printf "LEAK %s %d -> %d (buckets", name[k], med[1], med[B]; for (b = 1; b <= B; b++) printf " %d", med[b]; print ")"; exit }
		}
		print "OK samples " n
	}' "$1"
}

leak_stream() {
	local d="$OUT/leak" stop="$OUT/leak/stop" pid rc libs t last_chk=0 s v verdict chk=0
	cp "$HERE/leak_workload.obs" "$d/leak_workload.obs" 2>/dev/null || { capture_failure leak "tools/soak/leak_workload.obs is missing" "" "" "" ""; return; }
	libs="cipher,collect,xml,json,mcp,net,net_server,misc"
	( cd "$BIN" && "$OBC" -src "$d/leak_workload.obs" -lib "$libs" -opt s3 -dest "$d/leak_workload.obe" ) > "$d/compile.log" 2>&1
	if [ ! -f "$d/leak_workload.obe" ]; then
		capture_failure leak "leak_workload does not compile" "$OBC -src leak_workload.obs -lib $libs -opt s3" "" "$d/compile.log" ""
		return
	fi
	rm -f "$stop"
	"${PTR[@]}" "$OBR" "$d/leak_workload.obe" "$stop" "${SOAK_LEAK_PAUSE_MS:-20}" > "$d/workload.out" 2> "$d/workload.err" &
	pid=$!
	echo "$pid" > "$OUT/pids/leak"
	echo "$pid" > "$d/pid"
	: > "$d/samples.tsv"
	if [ ! -d "/proc/$pid" ]; then log "leak: no /proc, the watch needs Linux"; return; fi
	while ! stopped && in_time; do
		sleep "$SOAK_SAMPLE_SEC"
		stopped && break
		if ! kill -0 "$pid" 2>/dev/null; then
			wait "$pid"; rc=$?
			capture_failure leak "the long-lived workload process ended (exit $rc)" "$OBR $d/leak_workload.obe $stop" "" "$d/workload.out" "$d/workload.err" "$d/samples.tsv"
			return
		fi
		s="$(sample_proc "$pid")"
		echo "$(now) $s" >> "$d/samples.tsv"
		inc "leak.samples"
		echo "$s" > "$d/last"
		# hard ceilings
		set -- $s
		if [ "$1" -gt $((${SOAK_LEAK_RSS_HARD_MB:-4096} * 1024)) ] || [ "$2" -gt 2000 ] || [ "$3" -gt 500 ] || [ "$4" -gt 20000 ]; then
			capture_failure leak "workload past a hard limit: rss_kb=$1 fds=$2 threads=$3 maps=$4" "$OBR $d/leak_workload.obe $stop" "" "$d/workload.out" "$d/workload.err" "$d/samples.tsv"
			return
		fi
		chk=$((chk + 1))
		if [ $((chk % 10)) -eq 0 ]; then
			verdict="$(leak_verdict "$d/samples.tsv")"
			echo "$verdict" > "$d/verdict"
			case "$verdict" in
				LEAK*)
					[ $HAVE_GDB -eq 1 ] && gdb -p "$pid" -batch -ex "thread apply all bt" > "$d/leak.stack" 2>&1
					cp "/proc/$pid/maps" "$d/maps.txt" 2>/dev/null
					ls -l "/proc/$pid/fd" > "$d/fds.txt" 2>/dev/null
					capture_failure leak "monotonic growth: $verdict" "$OBR $d/leak_workload.obe $stop" "" "$d/workload.out" "$d/workload.err" "$d/samples.tsv" "$d/maps.txt" "$d/fds.txt" "$d/leak.stack"
					return ;;
			esac
		fi
	done
	# a clean end: ask the workload to stop, check its verdict one last time
	touch "$stop"
	verdict="$(leak_verdict "$d/samples.tsv")"
	echo "$verdict" > "$d/verdict"
	case "$verdict" in
		LEAK*) stopped || capture_failure leak "monotonic growth: $verdict" "$OBR $d/leak_workload.obe $stop" "" "$d/workload.out" "$d/workload.err" "$d/samples.tsv" ;;
	esac
	local w=0
	while kill -0 "$pid" 2>/dev/null && [ $w -lt 60 ]; do sleep 1; w=$((w + 1)); done
	wait "$pid" 2>/dev/null
}

# ---- heartbeat ------------------------------------------------------------------------------
heartbeat_line() {
	local el load mode t name line d j rss fds thr maps iter nf
	el=$(( $(now) - START_EPOCH ))
	load="$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || uptime | sed 's/.*load average[s]*: *//; s/,.*//')"
	nf="$(ls "$OUT/failures" 2>/dev/null | wc -l | tr -d ' ')"
	line="$(stamp) +$((el / 3600))h$(( (el % 3600) / 60 ))m load=$load failures=$nf"
	if has reg; then
		line="$line reg["
		local IFS=','
		for mode in $SOAK_REG_MODES; do line="$line$mode=$(count "reg.$mode.runs")($(count "reg.$mode.pass")p)"; line="$line "; done
		unset IFS
		line="${line%?}]"
	fi
	if has loops && [ -n "$LOOP_LIST_HB" ]; then
		line="$line loops["
		for t in $LOOP_LIST_HB; do
			name="${t#*:}"
			line="$line$name=$(count "loop.$name.default")/$(count "loop.$name.jit1") "
		done
		line="${line%?}] cycles=$(count loops.cycles)"
	fi
	has probe && line="$line probe_cycles=$(count probe.cycles)"
	if has leak && [ -f "$OUT/leak/last" ]; then
		set -- $(cat "$OUT/leak/last")
		iter="$(grep '^iter ' "$OUT/leak/workload.err" 2>/dev/null | tail -1 | cut -d' ' -f2)"
		line="$line leak[rss=$(( ${1:-0} / 1024 ))MB fds=${2:-0} thr=${3:-0} maps=${4:-0} iter=${iter:-0} $(cut -d' ' -f1 "$OUT/leak/verdict" 2>/dev/null)]"
	fi
	echo "$line"
}

heartbeat_stream() {
	# the loop list is known to the loops worker only after it builds it; read it back from its log
	while ! stopped; do
		LOOP_LIST_HB="$(grep -m1 ' loops: ' "$OUT/soak.log" 2>/dev/null | sed 's/.* loops: \(.*\) (absent:.*/\1/')"
		heartbeat_line >> "$OUT/heartbeat.log"
		local w=0
		while [ $w -lt "$SOAK_HB_SEC" ] && ! stopped; do sleep 1; w=$((w + 1)); done
	done
}

# ---- summary -------------------------------------------------------------------------------------
write_summary() {
	local s="$OUT/summary.txt" el nf f mode t name v
	el=$(( $(now) - START_EPOCH ))
	nf="$(ls "$OUT/failures" 2>/dev/null | wc -l | tr -d ' ')"
	{
		echo "Objeck soak summary"
		if [ "$nf" -gt 0 ]; then echo "result:        FAIL ($nf failure(s); the first one stopped the soak)"
		elif [ -e "$OUT/SIGNALLED" ] || [ "$el" -lt "$(awk -v h="$HOURS" 'BEGIN { printf "%d", h * 3600 - 60 }')" ]; then echo "result:        INCOMPLETE (stopped after $((el / 60)) min of $HOURS h; no failure seen, but this is not a finished soak)"
		else echo "result:        PASS"; fi
		echo "commit:        $COMMIT"
		echo "obr version:   $("$OBR" 2>&1 | grep -m1 '^Version:')"
		echo "obc version:   $("$OBC" -version 2>&1 | head -1)"
		echo "host:          $(hostname)  $(uname -sr) $(uname -m)  cpus=$NCPU pinned=$SOAK_CPUS burners=$SOAK_BURN"
		echo "started:       $(cat "$OUT/STARTED")"
		echo "ended:         $(stamp)"
		echo "planned:       $HOURS h   actual: $((el / 3600))h$(( (el % 3600) / 60 ))m$((el % 60))s"
		echo "components:    $SOAK_COMPONENTS"
		echo
		if has reg; then
			echo "regression (suite runs / tests passed / skipped):"
			local IFS=','
			for mode in $SOAK_REG_MODES; do echo "  $mode: $(count "reg.$mode.runs") runs, $(count "reg.$mode.pass") passed, $(count "reg.$mode.skip") skipped"; done
			unset IFS
			echo
		fi
		if has loops; then
			echo "repeat loops (runs in default / JIT threshold 1; skips = SKIP: lines):"
			for t in $LOOP_LIST_HB; do
				name="${t#*:}"
				echo "  $name: $(count "loop.$name.default") / $(count "loop.$name.jit1")  skips $(count "loop.$name.default.skip")/$(count "loop.$name.jit1.skip")$([ -f "$OUT/state/loop.$name.default.nondeterministic" ] && echo '  (output not compared: varies between runs)')"
			done
			echo "  full loop cycles: $(count loops.cycles)"
			[ -s "$OUT/state/loops_absent" ] && [ -n "$(tr -d ' \n' < "$OUT/state/loops_absent")" ] && echo "  NOT PRESENT in this checkout (not run): $(cat "$OUT/state/loops_absent")"
			echo
		fi
		has probe && { echo "stress_probe cycles: $(count probe.cycles) (each: --runs $SOAK_PROBE_RUNS per fixture and mode $SOAK_PROBE_ARGS)"; echo; }
		if has leak; then
			echo "leak watch: $(count leak.samples) samples every ${SOAK_SAMPLE_SEC}s; verdict: $(cat "$OUT/leak/verdict" 2>/dev/null || echo none)"
			echo "  first/last sample (epoch rss_kb fds threads maps):"
			head -1 "$OUT/leak/samples.tsv" 2>/dev/null | sed 's/^/    /'
			tail -1 "$OUT/leak/samples.tsv" 2>/dev/null | sed 's/^/    /'
			echo "  workload iterations: $(grep '^iter ' "$OUT/leak/workload.err" 2>/dev/null | tail -1 | cut -d' ' -f2)"
			echo
		fi
		[ -f "$OUT/known_env.log" ] && { echo "known environmental failures ignored:"; sed 's/^/  /' "$OUT/known_env.log"; echo; }
		echo "failures: $nf"
		for f in "$OUT"/failures/*; do
			[ -d "$f" ] || continue
			echo "  $(basename "$f"): $(grep '^what:' "$f/what.txt")  ($f)"
		done
	} > "$s"
}

# ---- orchestration ---------------------------------------------------------------------------------
shutdown() {
	touch "$OUT/STOP"
	local p f
	for f in "$OUT"/pids/*; do
		[ -f "$f" ] || continue
		for p in $(cat "$f"); do
			[ "$(basename "$f")" = leak ] && continue   # the leak stream stops its process itself
			kill_tree "$p" KILL
		done
	done
	for p in $WORKERS; do kill_tree "$p" KILL; done
	if [ -f "$OUT/pids/leak" ]; then kill_tree "$(cat "$OUT/pids/leak")" KILL; fi
}

on_signal() { log "signal received, stopping"; touch "$OUT/SIGNALLED"; shutdown; write_summary; exit 130; }
trap on_signal INT TERM HUP

log "soak starts: $HOURS h, commit $COMMIT, out $OUT, cpus $SOAK_CPUS, burners $SOAK_BURN, components $SOAK_COMPONENTS"
log "tree: $BIN"
WORKERS=""
LOOP_LIST_HB=""
start_burners
heartbeat_stream & HB=$!; WORKERS="$WORKERS $HB"; disown $HB 2>/dev/null
has reg && { reg_stream & WORKERS="$WORKERS $!"; disown $! 2>/dev/null; }
has loops && { loop_stream & WORKERS="$WORKERS $!"; disown $! 2>/dev/null; }
has probe && { probe_stream & WORKERS="$WORKERS $!"; disown $! 2>/dev/null; }
has leak && { leak_stream & WORKERS="$WORKERS $!"; disown $! 2>/dev/null; }

# wait: until the workers (all but the heartbeat) finish by themselves, a failure, or the cut
while :; do
	[ -f "$OUT/FAILED" ] && break
	alive=0
	for p in $WORKERS; do
		[ "$p" = "$HB" ] && continue
		kill -0 "$p" 2>/dev/null && alive=1
	done
	[ $alive -eq 0 ] && break
	[ "$(now)" -gt "$HARD_DEADLINE" ] && { log "grace period over, cutting what is left"; break; }
	sleep 3
done
sleep 1
[ -f "$OUT/FAILED" ] && log "stopping on failure: $(cat "$OUT/FAILED")"
touch "$OUT/STOP"
shutdown
wait 2>/dev/null
[ -f "$OUT/pids/leak" ] && true
LOOP_LIST_HB="$(grep -m1 ' loops: ' "$OUT/soak.log" 2>/dev/null | sed 's/.* loops: \(.*\) (absent:.*/\1/')"
heartbeat_line >> "$OUT/heartbeat.log"
write_summary
cat "$OUT/summary.txt"
[ -f "$OUT/FAILED" ] && exit 1
exit 0
