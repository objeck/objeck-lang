# Post-release backlog for v2026.11.4

Items found or deferred during the v2026.11.4 release. Each needs its own PR with a failing test first.
Evidence is in [TESTING.md](TESTING.md).

## Tests

- **`agent_deadline_clock_test` load tolerance.** Requires a return within 400..<460 ms of a 400 ms deadline.
  It failed in three macOS soaks (628 ms at load average 17 to 28 on 14 cores); alone it passed 170 of 170.
  The agent loop's own thread polls `IsCancelled()`, so a stall outside the polling loop shows up as overshoot.
  Decide: widen the bound under load or measure CPU time instead of wall time, and look for the stall.
- **`ml_boost_perf` scaling ratio.** Failed once at 10.02 against a limit of 10.0 in a Linux ARM64 soak; not
  reproduced in 60 solo runs, 50 macOS runs or a 2 h 10 min repeat soak. Consider best-of-3 or a wider limit.
- **17 regression tests listen on a wildcard port 0** and connect to `127.0.0.1`. macOS can hand a wildcard
  bind a port another program holds on loopback. Listen on the address they connect to (as #1945 did for four).
- **Benchmark harness:** `run_all_benchmarks.sh` has a literal backslash-n in its `javac` line.
- **No full 8-hour soak** exists for Linux ARM64 or macOS; no independent tester round was run.

## Language

- Warn when `&` and `|` are mixed without parentheses (they group from the right, the opposite of C and Java).
- `match not x {` should be accepted as a match.
- `c ? byteExpr : intExpr` typing.
- `-b` for a Byte name versus `-(b)` (Byte versus Int).

## Performance

- `bench_tco` +36% (11.4 versus 11.3) did NOT reproduce: built from source with identical toolchains and run 20 alternating times, Linux x64 is a tie (0.112 s both) and Windows x64 is 24% faster in 11.4. Treat it as JIT code-placement noise (entries are now 32-byte aligned, PR #1961). `fasta` +2 to 3% is inside that noise and unconfirmed.

## Code

- 13 JIT "64-bit literal" TODOs (12 AMD64, 1 ARM64): test each against the interpreter with a boundary grid
  before removing or fixing.
- 2 compiler TODOs (`context.cpp` near line 5865, `intermediate.cpp` near line 5021).
- A cleanup release plan (measure first, behavior-preserving PRs, split the four giant files last) is being drafted.

## Release process

- The publish job's playground, Sourceforge and API-docs steps report success while skipped
  (`RELEASE_MANUAL_STEPS`); verify live.
- `docs/api.zip` is gitignored; `deploy_website.sh --api-only` needs a zip built from a release archive.
- The playground's `/opt/playground/deploy/update.sh` is an old copy; use the repo's
  `programs/web-playground/deploy/update.sh <bare version>`.

## Register allocation: decided not to build (2026-12-01)

The AMD64 JIT already pins each eligible loop's hottest locals (3 Int in R13-R15, 4 Float in XMM6-XMM9). A counter of
depth-weighted loop-local traffic that misses those pins (Windows x64, CLBG and perf benchmarks): Int miss 46% in
`fannkuchredux`, 22% in `mandelbrot`; Float miss 27% in `mandelbrot`, 22% in `nbody`; everything else under 20%.
Pin count versus time (`OBJECK_JIT_PIN_MAX` 0 to 3, median of 5): `fannkuchredux` -5% in total from three Int pins,
`binarytrees` -1%, `mandelbrot` -20%, `nbody` -31%, `spectralnorm` -17% (the last three are mostly the Float pins).
Each added pin pays less than the one before, so more registers or a linear-scan allocator would bring well under
the 10% bar the 2026-11-25 decision set, and an earlier 8-Float-register trial moved `mandelbrot` +4% and `nbody` -4%.
Revisit only with a measured Int-heavy workload that spills, or for non-loop code and calls (about 120 to 135
instructions per compiled-to-compiled call), which is where the larger costs are.

## Compiler control flow graph: moving ConstantProp and CSE onto it (2026-12-01)

Only `DeadStore` (liveness) and `LICM` (loops, preheaders) use the shared `Cfg`; `ConstantProp` and `CSE` forget their
state at every label, jump and call. Instrumented count over 684 programs that compile at `-opt s3` (regression,
benchmarks), state discarded while it still held something: `ConstantProp` 2,758 at labels (9 with a single
predecessor), 1,529 at calls, 12 at jumps (9 conditional); `CSE` none anywhere. That is about four lost facts per
program, nearly all at merge points that would need a dataflow meet, so rewriting the two passes onto the graph would
not move runtime. Not worth doing for speed; the shared graph is still the safer base for any future pass. `CSE` changes nothing: all 684 programs compile to byte-identical `.obe` files with it switched off
(`OBJECK_NO_CSE`, temporary patch), so it has no runtime effect to measure. Either its patterns never occur in
compiler output (earlier passes already remove them) or it is broken; decide with a test that should trigger it
(`bench_cse.obs` does not), then fix or delete the pass.

## Optimizer pass ablation (2026-12-01, Windows x64, `-opt s3`, with the CSE fix of PR #1963)

Each pass switched off in turn (temporary `OBJECK_OPT_SKIP`), 685 programs compiled, 14 benchmarks timed (median of 5).
Programs that change when a pass is off: `InlineSettersGetters`, `ConstantProp`, `LICM`, `StrengthReduction` and
`InstructionReplacement` change all 685 (the library classes compiled into every program); `RemoveUselessInstructions`,
`DeadStore` and `FoldIntConstants` 88; `TailCallOpt` 54; `FoldFloatConstants` 11; `DeadCodeElim` 10; `DeadBlockElimination` 9;
`CleanJumps`, `PeepholeOptimize` and `CSE` 3 each. Slower WITHOUT the pass (above the +-3% noise):

| Pass | Where it earns its keep |
|---|---|
| `InlineSettersGetters` | `nbody` 16x slower without it, `method_dispatch` +89% |
| `InstructionReplacement` | `copy_prop` +21% |
| `DeadStore` | `dead_code` +18% |
| `CSE` | `bench_cse` +10% (and nothing else) |
| `DeadCodeElim`, `RemoveUselessInstructions`, `CleanJumps`, `ConstantProp` | `mandelbrot` +7 to +9% |
| `TailCallOpt` | required for correctness: without it `bench_tco` overflows the stack (the "-85%" is a crash) |

No pass slows any benchmark by more than the noise when on. `LICM`, `StrengthReduction`, `PeepholeOptimize` and
`FoldFloatConstants` show no benchmark benefit here, and affect few programs (peephole 3, fold-float 11), so they are
candidates for a closer look (does each pattern occur in real code; does a test prove it fires) rather than for removal.

