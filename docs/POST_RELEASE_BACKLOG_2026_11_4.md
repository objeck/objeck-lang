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

- `bench_tco` measured +36% and `fasta` +2 to 3% against 11.3 in one run. Unconfirmed: `bench_tco` runs about 0.11 s, so startup may account for much of it. Measure both with the 11.3 and 11.4 release toolchains (20 runs each, startup separated), then bisect if it holds.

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
