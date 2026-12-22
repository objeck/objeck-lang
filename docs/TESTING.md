# How Objeck is tested (release v2026.11.4)

This page says how an Objeck release is tested, by whom and by what, what has been found so far, and what the evidence does not show. It is written so that a reader can check each claim: every number cites a pull request, a commit, a file in this repository, or a workflow run, and a number the repository does not record is marked as not recorded. It is a working document for the v2026.11.4 release; rows with no recorded result yet say `pending`.

- **Frozen code:** `5421163c71`. The results in section 7 are for that commit, or for a later commit that changes tests, tooling or documentation only (the commit column says which). The earlier candidate `dc6a63375f99b6a6c11b80bc3ba9169f757f5708` has its own table.
- **Detail pages** (all in [docs/testing](testing/README.md)): [MECHANISMS.md](testing/MECHANISMS.md) (every kind of check), [PLATFORMS.md](testing/PLATFORMS.md) (the five targets and their gates), [REVIEW_LEDGER.md](testing/REVIEW_LEDGER.md) (the review rounds), [CASE_STUDIES.md](testing/CASE_STUDIES.md) (eight defects followed from report to test) and the data file [review_ledger.csv](testing/review_ledger.csv).
- **Related pages:** [SECURITY_MODEL.md](SECURITY_MODEL.md) (what the VM trusts), [TESTING_AND_ASSURANCE.md](TESTING_AND_ASSURANCE.md) (an older catalogue whose counts drift), [CI_CD.md](CI_CD.md) and [release_process.md](release_process.md) (the pipeline).

## Contents

1. [Summary](#1-summary)
2. [Method](#2-method)
3. [Who tests what](#3-who-tests-what)
4. [Platforms](#4-platforms)
5. [Independent review ledger](#5-independent-review-ledger)
6. [Case studies](#6-case-studies)
7. [Results for v2026.11.4](#7-results-for-v2026114)
8. [Threats to validity and limits](#8-threats-to-validity-and-limits)
9. [Open research questions](#9-open-research-questions)
10. [How to reproduce](#10-how-to-reproduce)

## 1. Summary

Objeck is a compiler (`obc`), a virtual machine with an interpreter and a JIT for AMD64 and ARM64 (`obr`), a generational garbage collector, and a standard library about half of which is written in Objeck itself. Most of the code in this release was written with the help of AI agents. That is the reason for the design of the testing: the author and its assistants are not trusted to find their own mistakes.

**What is claimed.** That the release candidate has been exercised, at one pinned commit, on all five targets (Windows x64, Windows ARM64, Linux x64, Linux ARM64, macOS arm64), by checks that were each shown able to fail; and that a second AI reviewer, from a different vendor than the author agents, read the candidate in rounds, with each of its reports reproduced or refuted before anything was changed.

At the time of writing the gate at the frozen code `5421163c71` has a recorded result on all five targets (Windows ARM64 at `0ea4980ede`, whose code is identical); the nightly run passed; the x64 soak passed 8 hours, the macOS soak stopped at 1 hour 36 minutes on a timing-bound check, and the Linux ARM64 soak stopped at 4 hours 47 minutes of 8 on one timing-bound check; there is no independent tester round yet (section 7).

**How it is verified.** Each gate records `commit=<sha>` and a verdict in a result file; a summary job fails unless every platform reports `PASS` at the same commit. Reviewer findings are kept as rows, each with a pull request. Nothing is claimed about the absence of bugs (section 8).

```mermaid
flowchart LR
    A["Author agents<br/>Claude Code and sub-agents<br/>change plus a test"] --> B["Pull request<br/>CI on five platform legs"]
    B --> C["Freeze one commit"]
    C --> D["Independent readers<br/>Codex rounds, tester,<br/>Coverity, CodeQL"]
    D --> E{"Report"}
    E -->|reproduces| F["Failing test first,<br/>then the fix"]
    E -->|does not| G["Refuted, or a<br/>documented limit"]
    F -->|new commit| B
    C --> H["Gates on five platforms<br/>one SHA, loops, soak,<br/>release dry run"]
    H --> I["Evidence record<br/>per commit SHA"]
    G --> I
```

The loop in words: agents write a change and a test; CI runs it on five platforms; a commit is frozen; independent readers (a different model, static analysers, fuzzers) report; each report is reproduced before it is fixed, and a fix starts a new commit and a new round; the gates run on five platforms at one commit and write an evidence record keyed to that commit. Evidence for one commit is never carried to another.

The layers, in order of cost:

- **Every push and pull request:** five native platform legs plus a build-free `tools` job and a library-rebuild job ([ci-build.yml](../.github/workflows/ci-build.yml)).
- **Every night:** differential testing, a program fuzzer, the suite under the heap verifier, GC stress loops and a loader fuzzer ([nightly-hardening.yml](../.github/workflows/nightly-hardening.yml)).
- **Before a tag:** one scripted gate per platform at the frozen commit ([verify_platform.sh](../tools/cicd/verify_platform.sh), [verify_platform.cmd](../tools/cicd/verify_platform.cmd)), loops of the timing-sensitive tests, a soak, Coverity, the review rounds and a release dry run. The automatic publish path takes only a tag.

## 2. Method

The principles, each with the evidence that it is applied and where it is described in detail.

1. **A check that can only pass is not a result.** Before trusting a green, name how the check could fail. A gate's judge fails a run with no `Results:` line, a test that never reported, counts that disagree with the tests named, and a run in which no case passed ([MECHANISMS.md](testing/MECHANISMS.md#6-gate-integrity)); the differential runner, the EMI runner, the mutation campaign and the stress probe refuse a run with zero comparisons or fewer cases than requested. A skip counts only if declared in advance (`# SKIP_ALLOWED: <reason>`, 40 tests at the first candidate) and listed in a reviewed allowlist. Several review findings in section 5 are this principle applied to the project's own checks (case studies [4](testing/CASE_STUDIES.md#4-a-gate-that-passed-when-everything-was-skipped), [6](testing/CASE_STUDIES.md#6-a-pie-executable-accepted-as-a-shared-library) and [8](testing/CASE_STUDIES.md#8-a-test-whose-assertion-could-not-fail)).
2. **Reproduce before fixing.** A report from any source (a reviewer, an analyser, a flake) is a claim. It is reproduced, as a program, a generated case, a sanitizer build or a test shim, before any change. A report that does not reproduce is not fixed ([an example](testing/CASE_STUDIES.md#a-reviewers-mistake)); one that reproduces only with an artificial shim becomes a documented limit (finding E-1, section 5).
3. **Write the failing test first.** A fix lands with a test that fails on the old code, and the pull request says how many of its checks failed there (for example 30 of 30, or 20 checks, in [CASE_STUDIES.md](testing/CASE_STUDIES.md)). A flake is not accepted on one clean rerun: it is reproduced alone, classified (bug, environment, or flake with a measured rate and a stated cause) and, when the cause is a race, the fixed code is looped.
4. **One frozen SHA; every gate records `commit=`; no evidence carries over to a different SHA.** Any code change after a freeze restarts the review and the affected platform gates. [verify-platforms.yml](../.github/workflows/verify-platforms.yml) was written after a release candidate had one platform passing at one commit and another at a different one.
5. **Gates must be able to fail: negative controls.** A check carries a self-test or a companion test that feeds it a known-bad input: the link checker, the workflow YAML check (a step name ending in `:` once stopped every CI run from starting, silently), the shard checker, the differential runner (against a deliberately divergent fake toolchain in [tools/fuzz/faults](../tools/fuzz/faults)), the heap verifier (fault injection), the portable-archive check (real PIE and shared-object binaries). `local_ci.py --self-test` fails if a check a workflow runs is not listed locally.
6. **Machine, OS and model diversity.** Five targets, on cloud runners and on physical machines (section 4). The authors are Claude models; the independent reviewer is an OpenAI model; static analysers and fuzzers are not models at all. The aim is that their errors are not the same errors, not that any one of them is right.
7. **Stop and report exact output before any rerun.** When a gate fails, the exact output is reported before anything is rerun, so that a rerun cannot quietly replace a failure with a pass. This is a working rule of the release procedure, not something a script enforces; its mechanical counterpart is that a flake is classified, not retried.

## 3. Who tests what

| Who or what | Role in this release | Good at (as observed) | Weak at (as observed) |
|---|---|---|---|
| **The maintainer** (human) | final decisions; runs the independent Codex sessions; owns the physical test machines; signs the release (a hardware token for Windows, minisign for the checksum manifest) | judgement calls: R2-S6-2 ended as the maintainer's decision; scope; stopping a release | time, and the number of machines |
| **Claude Code**, the coordinator, with Claude sub-agents | writes changes and tests, reproduces each reviewer report, fixes, integrates branches, runs the gates and loops, writes the evidence record | volume and speed: 801 non-merge commits since v2026.11.3; reproducing a report with a generated case; integrating about 40 branches into one verified tree ([#1884](https://github.com/objeck/objeck-lang/pull/1884)) | shared blind spots: round 4 found defects in the round-3 fixes the agents had written (section 5) |
| **Claude Sonnet 5.5** | routine work: tooling, tests, CI, libraries, documentation. 447 of the 801 non-merge commits carry its trailer | wide, routine changes and their tests: 269 of 315 file changes in the library sources, 551 of 683 under `tools` and `.github` | also made 130 of the 305 file changes under `core/vm`; the split by model follows the difficulty of the task, it is not exclusive |
| **Claude Fable 5.2** | hard compiler, VM, JIT and collector root causes. 309 of the 801 carry its trailer | 173 of 305 file changes under `core/vm` and 173 of 374 under `core/compiler` (outside the library sources) | selective use: 45 of 315 file changes in the library sources |
| **OpenAI Codex**, the independent reviewer | static review (read-only, offline) of a pinned checkout in numbered rounds, one slice per session, with a fixed prompt (section 5, [REVIEW_LEDGER.md](testing/REVIEW_LEDGER.md)) | compiler lowering and evaluation-order bugs, concurrency lifecycles, checks that could pass vacuously, weak tests, documentation that did not match the code | it was wrong at least once (R2-S8-3); some reports reproduce only with an artificial delay (E-1); a static read cannot say how often a race fires; how much it missed is not measured; the exact model version is not recorded in the briefs |
| **An independent tester round** | a tester outside the author's team gets the frozen commit, a brief and a report format that demands a minimal reproduction per finding; sandbox only, local servers only, no real keys; report only | (not yet run) | `pending` |
| **Coverity Scan** | static analysis of a clean export of the exact commit, built under `cov-build` on Linux x64 | dereference-after-check, copies that should be moves, integer conversions; the final scan of `dc6a63375f` added 6 items, all classified or fixed ([MECHANISMS.md](testing/MECHANISMS.md#5-static-analysis-and-supply-chain)) | sees one build; its findings page is external, so findings cannot be reproduced from this repository |
| **CodeQL** and the secret scan | C/C++ (Linux x64 build), JavaScript/TypeScript and Python on every push and weekly; gitleaks on the tree and the release scripts | broad and cheap, per push | the C++ view is one platform, with the default query suite |
| **Fuzzers, differential and EMI runners** (not models) | a program fuzzer; a loader mutation campaign; libFuzzer on the loader; `-opt s0` against `s3` against `--jit=off` against default against `OBJECK_JIT_THRESHOLD=1`; equivalence modulo inputs | crashes and miscompiles with no oracle but agreement; the loader campaign counts residual crashes of corrupted programs | agreement is only between configurations of one toolchain; the program fuzzer covers a generated language subset (no threads, I/O or exceptions) |
| **Sanitizers and verifiers** (not models) | ThreadSanitizer by hand on the thread tests; AddressSanitizer and UBSan on the loader fuzz targets; the heap verifier with fault injection | races and memory errors the platform gates do not show: a first ThreadSanitizer run on 2026-11-27 covered 181 tests and 109 had at least one report before fixes ([tools/tsan](../tools/tsan/README.md)); the run in [#1912](https://github.com/objeck/objeck-lang/pull/1912) covered 203 thread tests with 0 reports against the VM | cannot see JIT-compiled code; ThreadSanitizer is not scheduled |

The model counts were taken with `git log v2026.11.3..origin/master --no-merges`; 45 of the 801 non-merge commits carry no trailer. A "file change" is a file counted once per commit. A trailer names the model that was running the session that made the commit; it is not a measure of how much of a change that model wrote. Earlier releases show other Claude models in this repository's trailers.

## 4. Platforms

The five release targets are Windows x64, Windows ARM64, Linux x64, Linux ARM64 and macOS arm64. Each runs on a cloud runner at every push and on a physical machine at the frozen commit: a Windows x64 workstation, a Windows 11 ARM64 laptop (which also hosts WSL2 for the Linux ARM64 gate), a Linux x64 build machine and a Mac with Apple silicon. The Linux release archive is also run in clean containers on Ubuntu 22.04, 24.04 and 26.04, Debian 12 and 13, Fedora, Arch Linux and AlmaLinux 8. [TEST_PLAN.md](testing/TEST_PLAN.md) is the release test plan: every gate and extra mode run at the frozen commit, its pass criterion, its negative control and the evidence kept. [PLATFORMS.md](testing/PLATFORMS.md) lists what each gate runs, why both cloud and physical runs exist (with the defects each platform found first), and the release dry run.

## 5. Independent review ledger

A second reviewer, OpenAI Codex, has read the release candidate in six rounds and a final fix review. Review by the author and by the assistants that helped write a change is not independent; the value of this one is that a reader with different training disagreed with the author, and each disagreement was then reproduced or refuted. Full detail and sources: [REVIEW_LEDGER.md](testing/REVIEW_LEDGER.md); data: [review_ledger.csv](testing/review_ledger.csv).

| Round | Pinned commit | Slices | Reported | Confirmed by reproduction | Refuted | Documented limit | Fixed |
|---|---|---|---|---|---|---|---|
| 1 | `15a6fe58e1` | 7 | about 44 (the brief's figure); 24 counted in commit messages | all, per the brief | not recorded | not recorded | all, per the brief |
| 2 | `c4cfb088ab` | 8 | 58 IDs | 57 | 1 | 0 | 57 (70 commits) |
| 3, first pass | not recorded | 7 | 47 IDs with fixes | 47 | not recorded | not recorded | 47 (50 commits) |
| 3, second pass | `dc6a63375f` | 7 | 11 | 11 | 0 | 1 | 10, all merged as of `cf80c37b2e` (#1908, #1910, #1912) |
| 4 | `cf80c37b2e` (the frozen pin of the second look; the first look of slices 3 and 4 was against the merged round-3 fixes) | 4 | 35 (14 first look in slices 3 and 4, 21 more from slices 1 and 2 and a second look at 3 and 4) | 35 | 0 | 0 | 35 merged (#1913, #1914, #1919 to #1924) |
| 5, third look | `f17ef0098c` | 3 (slices 2, 3 and 4) | 14 | 14 | 0 | 0 | 14 merged (#1927 to #1930) |
| 6 | `7b4e2db006` | the unary-minus change (#1941) and #1939 | 5 | 3 | 1 | 1 | 3 merged (#1942, #1944) |
| Final fix review | `82c1d5bd33` | compiler, MCP and agents, VM, tooling | 9 | 7 | 0 | 2 | 7 merged (#1933, #1935, #1936, #1937) |

Status of every row of [review_ledger.csv](testing/review_ledger.csv), generated by [summarize_ledger.py](testing/summarize_ledger.py) (round 4 pass 1 is the first look at slices 3 and 4 and the first reports of slices 1 and 2; pass 2 the later second look; round 5 pass 3 the third look):

<!-- ledger-summary:status:begin -->
| Round | Rows | Confirmed | Refuted | Documented limit | Pending | Fix merged | Fix open |
|---|---|---|---|---|---|---|---|
| 2 | 58 | 57 | 1 | 0 | 0 | 57 | 0 |
| 3, pass 1 | 47 | 47 | 0 | 0 | 0 | 47 | 0 |
| 3, pass 2 | 11 | 10 | 0 | 1 | 0 | 10 | 0 |
| 4, pass 1 | 22 | 22 | 0 | 0 | 0 | 22 | 0 |
| 4, pass 2 | 13 | 13 | 0 | 0 | 0 | 13 | 0 |
| 5, pass 3 | 14 | 14 | 0 | 0 | 0 | 14 | 0 |
| 6 | 5 | 3 | 1 | 1 | 0 | 3 | 0 |
| final | 9 | 7 | 0 | 2 | 0 | 7 | 0 |
| **all** | **179** | **173** | **2** | **4** | **0** | **173** | **0** |
<!-- ledger-summary:status:end -->

What the rows show, and what they do not:

- Most confirmed reports are wrong results in the compiler and the libraries (the largest kind in the generated tables of [REVIEW_LEDGER.md](testing/REVIEW_LEDGER.md)). Crashes are rare in the ledger because other tools find them.
- Of the first 14 round-4 items (slices 3 and 4, first look), 10 are about checks, tests or documentation rather than product code, and 4 are defects in code that the round-3 fixes added. One would have failed every macOS gate ([case 5](testing/CASE_STUDIES.md#5-a-bash-32-bug-that-would-have-failed-every-macos-gate)).
- Refutation is under-recorded: a report dismissed without a commit leaves no trace. Two refutations and four limits in 179 rows is a lower bound on false positives, not an estimate.
- Round 3 has two rows because the repository labels two separate sets of findings as round 3, with overlapping IDs ([REVIEW_LEDGER.md](testing/REVIEW_LEDGER.md#the-rounds)).
- No cost per finding is given; tokens and time are not tracked per finding.

## 6. Case studies

Each is a short account of what was found, by whom, how it was reproduced, and the fix and its test: [CASE_STUDIES.md](testing/CASE_STUDIES.md).

1. [`match i++`](testing/CASE_STUDIES.md#1-match-i-incremented-in-one-arm-only) incremented in one arm only (Codex, round 2).
2. [A nine-deep array literal](testing/CASE_STUDIES.md#2-a-nine-deep-array-literal-overran-an-8-slot-buffer) overran an 8-slot buffer in silence.
3. [`a[k++]++`](testing/CASE_STUDIES.md#3-ak-updated-the-wrong-element-and-crashed-on-a-jagged-array) updated the wrong element and crashed on a jagged array (Codex, round 3, [#1910](https://github.com/objeck/objeck-lang/pull/1910)).
4. [A gate that passed when everything was skipped](testing/CASE_STUDIES.md#4-a-gate-that-passed-when-everything-was-skipped).
5. [A bash 3.2 bug](testing/CASE_STUDIES.md#5-a-bash-32-bug-that-would-have-failed-every-macos-gate) that would have failed every macOS gate, found by round 4 and reproduced on bash 3.2.
6. [A PIE executable accepted as a shared library](testing/CASE_STUDIES.md#6-a-pie-executable-accepted-as-a-shared-library) by the portable-archive check.
7. [A macOS-only agent flake](testing/CASE_STUDIES.md#7-a-macos-only-agent-flake-that-was-a-real-lost-cancel-race) that was a real lost-cancel race, found by reading the code.
8. [A test whose assertion could not fail](testing/CASE_STUDIES.md#8-a-test-whose-assertion-could-not-fail).

## 7. Results for v2026.11.4

**The code is frozen at `5421163c71`.** The commits after it (#1945, #1946, #1947, the weekly download-statistics snapshot and this documentation) change tests, tooling or documentation only: `git diff 5421163c71 origin/master --stat -- core` is empty, and under `programs/regression` only five test programs differ (`http_client_reuse`, `line_feed_mark_after_close`, `socket_line_cr_reply`, `socket_line_cr_select`, `socket_select_reader_race`). The commit column below says which commit each result was recorded at: a result at `0ea4980ede`, `3c00a6a1df` or `ec46ed0a54` is a result for a commit that differs from `5421163c71` by those test and tooling changes, and the tests that changed are rerun there (the delta rows). A row is filled only from a recorded result at a named commit; a row with no recorded result is `pending`. The results of the earlier candidate `dc6a63375f` are kept in a second table, because they are the record of what that commit passed, not of the commit that will be tagged.

`Counts` for regression are passed / skipped / failed, the same in the default and the `OBJECK_JIT_THRESHOLD=1` pass unless stated. The skips are the declared ones (an API key, a model server, a GPU, a display, a native library); the Linux suites count more tests than the Windows and macOS ones because they also run the Linux-only tests.

| Check | Commit | Result | Counts |
|---|---|---|---|
| Windows x64 `verify_platform` | 5421163c71 | PASS | regression 1,274 / 16 / 0, default and forced JIT |
| Windows x64 regression under `OBJECK_GC_VERIFY=1` | 5421163c71 | PASS on the rerun | 1,274 passed, 0 failed. A first run had one failure, `udp_host_names` (a `::1` bind refused with `WSAENOBUFS`) while other jobs ran on the machine; the test then passed 60 times run alone and a full rerun was clean |
| Windows x64 loops | 5421163c71 | all pass | |
| Windows x64, A/B of the socket test | 0ea4980ede | 200 / 200, old and new | the test before and after #1945 |
| Windows ARM64 `verify_platform` | 0ea4980ede | PASS | all 12 phases PASS, no `uncovered` count. Loops: post checks, TLS Select loops (20 / 20 per mode), the network block, the 20-test x30 set and `thread_fault_join_many` x100 in default, forced-JIT and JIT-off modes all clean (0 failures, 0 hangs, one distinct output each; the summary file is mixed ASCII/UTF-16, so the counts come from a UTF-16-aware read) |
| Linux x64 `verify_platform` | 5421163c71 | PASS | regression 1,281 / 9 / 0 in both modes and in four stress variants |
| Linux x64 ThreadSanitizer, thread tests | 5421163c71 | 214 of 215 pass | 0 reports against the VM |
| Linux x64 libraries rebuilt from source | 5421163c71 | identical | 64 of 64 rebuilt identically, twice |
| Linux x64 portable archive and 8-distro smoke | 5421163c71 | PASS | |
| Linux x64 differential run | 5421163c71 | 0 divergent | |
| Linux x64 crash replay | 5421163c71 | PASS | 15 accepted, 0 not seen |
| Linux x64 loops | 5421163c71 | 0 failures | 2,180 runs |
| Linux x64 EMI, seeds 1 to 5 | 3c00a6a1df | all exit 0 | after the mutator fix (#1946: a name declared more than once is never an identity site); seed 4 had a false positive before it |
| Linux ARM64 `verify_platform` | 5421163c71 | PASS | regression 1,276 / 14 / 0 in both modes |
| Linux ARM64 loops | 5421163c71 | 0 failures | 83 loop sets |
| Linux ARM64, delta | 0ea4980ede | clean | the four changed tests 100 / 100 in both modes; flag sections 20 / 20 with `Uncovered: 0`; `bad_bitwise_float_operand` 7 of 7 |
| macOS arm64 `verify_platform` | 5421163c71 | PASS | regression 1,274 / 16 / 0 in both modes |
| macOS arm64 loops | 5421163c71 | pass, with one failure explained | `socket_line_cr_select` failed once in 600 default runs; see below |
| macOS arm64, delta | 0ea4980ede | clean | the four fixed tests 200 / 200 in both modes; flag sections 20 / 20 with `Uncovered: 0` |
| Editor tooling | 5421163c71 | PASS | formatter 160 / 0; language-server tests 417 / 0; API index agrees (783 classes); VS Code extension compiles and lints; formatter corpus 1,290 / 1,290 and 252 / 252 |
| Release dry run from a branch (cannot publish) | 2b88a46980 | 12 of 12 jobs succeeded | branch `release-dryrun/2026.11.4`; nothing was published |
| Coverity Scan | 2b88a46980 | 0 new, 0 outstanding, 4 eliminated | defect density 0.00; a scan of `master`, which has the same code as the candidate |
| 8-hour soak, x64, third run | ec46ed0a54 | PASS, 8 h 14 min | 11 regression cycles in each of 5 modes (14,091 passed in each); 168 to 176 loop runs each; 0 failures; memory flat |
| Linux ARM64 soak | ec46ed0a54 | FAIL after 4 h 47 min of 8 h | run on the Windows ARM64 laptop's WSL2; the first failure stopped it: `ml_boost_perf` under forced JIT, pinned to 2 cores at load 4 to 8, exact-search scaling ratio 10.02 against a limit of 10.0 (2000 rows 0.062 s, 8000 rows 0.626 s; correctness checks passed). Before it: 4 h 41 min with no failures, 14 repeat loops clean, leak watch OK. Rerun alone on the same build: 60 of 60 passed, ratios 3.0 to 4.8, 8000-row fit at most 0.17 s; on macOS arm64 50 of 50 passed, ratios 4.2 to 4.5. A repeat soak of the same build on the same laptop's WSL2 ran 2 h 10 min 52 s with 0 failures (9 `ml_boost_perf` runs). The original contention was not reproduced, so the cause is not proven; read as a load stall. No full 8-hour Linux ARM64 soak has completed |
| macOS soak | ec46ed0a54 | stopped at 1 h 36 min of 8 h | one failure: `agent_deadline_clock_test` requires a run to return within 60 ms of its 400 ms deadline and returned at 628 ms while the host's load average was 17 to 28 on 14 cores; 180 single-test reruns passed, 80 of them under comparable load; the rest of the run was clean (regression passes, 15 repeat loops over 4 cycles, 19 probe cycles, leak watch OK). Two restarts (soaks #2 and #3) stopped at 11 min 31 s and 10 min 36 s on the same test under heavy multi-process load; run alone it passed 170 of 170 and the overshoot tracked the host load, so it reads as a load stall, not proven. No macOS run has completed a full soak |
| Nightly hardening on the candidate | 2b88a46980 | PASS | run 46426692943 dispatched from `master` against the latest successful CI build; 7 of 7 jobs succeeded |
| Independent tester round | | pending | |

What the table does not say, and the stories behind the rows that have one:

- **macOS `socket_line_cr_select`.** One failure in 600 default runs. A program that listens on the wildcard with port 0 can be handed a port that another program holds on `127.0.0.1` (kernel behavior); a probe of 100,000 binds found 6 such ports, and the stray byte the test read was a TLS alert from that other program. The test, not the VM, was at fault: #1945 makes the four line-end tests listen on `127.0.0.1`, and they then passed 200 of 200 in both modes at `0ea4980ede`. The limit is stated in the CHANGELOG.
- **The first soak run** stopped at 47 minutes because `query_index_concurrent` under `--jit=off` ran longer than the 180 second limit of the regression run, on efficiency cores while burner processes ran (it takes 85 to 97 seconds alone); the limit is now 400 seconds. **The second** stopped at 1 hour 43 minutes on a race in the test `http_client_reuse`, not in the VM (fixed in #1947: it reproduced 1 in 2,000 runs, 10% on two cores, and 0 of 1,000 after the fix). **The third** passed.
- A full 8-hour soak has a recorded result for x64 only. The macOS soak stopped early on a timing-bound check (above) and the Linux ARM64 soak stopped at 4 hours 47 minutes on one timing-bound check (above), so no ARM64 target has a full 8-hour soak.
- The dry run built every artifact and published nothing; its branch was cut from `master` at `2b88a46980`, whose code is the candidate's.

### The earlier candidate `dc6a63375f`

These results are for an earlier candidate and say nothing about later commits.

| Check | Commit | Result | Counts |
|---|---|---|---|
| Windows x64 `verify_platform` | dc6a63375f | PASS | regression 1,250 / 16 / 0, default and forced JIT |
| Windows x64 loops (100 runs of each timing-sensitive test) | dc6a63375f | 0 failures | `thread_fault_join_many` x100 in each of 3 JIT modes; `dtls_close_races` x100 alone and x6 in parallel; four more tests, counts not recorded here |
| Windows ARM64 `verify_platform` | dc6a63375f | PASS | counts not recorded |
| Linux ARM64 `verify_platform` | dc6a63375f | PASS | regression 1,252 / 14 / 0, default and forced JIT |
| Linux ARM64 loops (18-test set) | dc6a63375f | 0 failures | 30 runs, 3 modes: 54/54 (18 tests x 3 modes) |
| macOS arm64 `verify_platform` | dc6a63375f | PASS | regression 1,250 / 16 / 0, default and forced JIT |
| macOS arm64 loops | dc6a63375f | 0 failures | counts not recorded |
| Release dry run from a branch (cannot publish) | dc6a63375f | PASS | all 12 jobs, including two macOS install tests; run 46145408263 |
| Per-push CI Build on `master` (all legs, tools, libs) | dc6a63375f | success | run 46125153530 |
| CodeQL on `master` | dc6a63375f | success | run 46125153485 |
| Secret scan on `master` | dc6a63375f | success | run 46125153505 |
| Coverity Scan | dc6a63375f | final scan analysed; all items classified or fixed | 6 new items in the final scan ([MECHANISMS.md](testing/MECHANISMS.md#5-static-analysis-and-supply-chain)) |

The independent review rounds are in section 5: every finding in the ledger is reproduced and has a merged fix, a refutation or a stated limit.

How to read this table:

- **A row is a statement about one commit.** The commit column is the commit the result was recorded at. A pass at an earlier commit says nothing about a later one; that is why the delta rows exist.
- **PASS in a platform row is the gate's verdict**, which fails on any phase that is not `PASS` (the one exception is `build=SKIPPED`, recorded under `--skip-build`, which tests an existing tree), any skip outside the allowlist, and counts that disagree with the tests named ([PLATFORMS.md](testing/PLATFORMS.md)). It is not the suite's own summary line.
- **A loop result is a bound, not a proof.** "0 failures in n runs" bounds a failure rate at about 3/n (the rule of three), not at zero; 100 runs bounds it at about 3 in 100.
- **`pending` means no recorded result**, not a failure and not a pass.
- **Test-only commits after the frozen code** (#1945, #1946, #1947 and documentation) do not restart a code gate; any change under `core/` would.

## 8. Threats to validity and limits

Stated so that absence is not read as coverage.

**About the method**

- **The reviewers are not independent samples.** Claude and Codex were both trained on large, overlapping bodies of code and conventions. A different vendor reduces shared blind spots; it does not remove them. A class of bug that no model attends to is missed by both.
- **Static review misses what only a run shows, and can invent.** Codex reads a checkout. How much it missed is not measured, and it was wrong at least once (R2-S8-3). Reproduction by the author is what keeps an invented bug from becoming a change, and the author is the same kind of model as the one that wrote the code.
- **The author agents' and the reviewers' blind spots interact.** Round 4 found defects in the fixes made for round 3, including a gate-script bug that would have failed a platform entirely. Each round's fixes are only as reviewed as the next round makes them; the last round's fixes are, by construction, not yet reviewed.
- **Few physical machines.** One machine per platform at the gate, and ARM64 on a few. A defect specific to another CPU, kernel or OS version can pass everywhere here.
- **No baseline manifests are committed.** `tools/cicd/gate_baselines/` does not exist, so the comparison against the previous gate (a test that vanished, a pass that became a skip) is inactive. The gate still checks counts against the tests named, every skip against the allowlist, and fails a run with no passes.
- **Some tests are deliberately weak or timing-sensitive.** `agent_reaper_idle_test` uses a relaxed assertion; `static_files_test` has a rare flake on macOS that has not been root-caused; loopback tests can fail on a machine whose DNS or ad filter intercepts loopback traffic ([windows_loopback_sockets.md](windows_loopback_sockets.md)), and such a failure is classified as environment, not accepted silently.
- **The counts are what the repository records.** The ledger lacks reports dismissed without a commit, the pinned commit of the first pass of round 3, and itemised round-1 findings.

**About the product** (from [SECURITY_MODEL.md](SECURITY_MODEL.md) and [whats_new_11_4.md](guides/whats_new_11_4.md))

- **A crafted `.obe` can reach native code.** In the pinned campaign, 15 of 30,000 one-change mutants of 344 compiled programs still crash the VM. The load-time verifier closes many classes and refuses no valid program in the corpus; it does not make `obr` a sandbox. Do not run an `.obe` you would not run as an executable.
- **A method with a `try` region is not JIT-compiled.** Such methods run in the interpreter, so JIT-specific bugs in them cannot occur and JIT correctness for them is not tested ([TRY_IN_JIT_DESIGN.md](TRY_IN_JIT_DESIGN.md)).
- **An MCP HTTP server with sessions off never cancels a call**, by design; cancellation is keyed by the session.
- **A `Thread` that is never joined and never started again keeps its native stack until exit**, and **a plain-socket `close()` can race a `recv` on a reused descriptor** (finding E-1). Both are stated in the CHANGELOG's known limits ([#1912](https://github.com/objeck/objeck-lang/pull/1912), merged).
- **Not measured or not done:** no code-coverage measurement; no second implementation to compare against (every differential test compares configurations of one toolchain); no formal verification of the verifier, collector or JIT; no SBOM or provenance attestation and no reproducible native builds; EMI and ThreadSanitizer runs are by hand; the soak is 5.5 hours, so a slower leak is not covered; cloud AI services are not tested against (the API-key tests skip), and HTTP/2 and HTTP/3 are tested against local fixtures.

**What a reader should not conclude.** That Objeck has no bugs; that a clean gate at one commit holds for the next; that a count of reviewer findings measures quality (it measures what was reproduced and counted); that the ratio of confirmed to refuted reports measures a reviewer's precision.

## 9. Open research questions

1. **How should reviewer precision and recall be measured?** Precision needs every dismissed report recorded; this release records almost none. Recall needs known defects the reviewer did not report. One route: take defects already fixed in this history (each has a test that fails without the fix), check out the code before the fix, and ask a reviewer to find them blind.
2. **Does cross-model review beat same-model review?** Not tested here. A comparison would give a Claude reviewer the same slices at the same pins and compare what each reports and what each misses.
3. **Is reviewing fixes more productive than reviewing first-time code?** Round 4, which reviews only fixes, reported 14 items in two slices; no round reviewed the same code with and without a prior fix pass.
4. **How strong are the tests?** Reproduce-then-fix shows each new test fails on the old code once. No mutation testing of the suite itself is done, and no code coverage is measured.
5. **What does a confirmed defect cost?** Not tracked: tokens, wall-clock time and maintainer attention are not recorded per finding, so no cost per confirmed defect is given.
6. **Which defects are found only by platform diversity?** [PLATFORMS.md](testing/PLATFORMS.md) lists seven seen first on one platform; whether a cheaper matrix would have caught them is not known.

## 10. How to reproduce

All commands run from the repository root unless a `cd` is shown. Build a deploy tree first (`core/release/deploy_posix.sh x64|arm64`, `core/release/deploy_macos_arm64.sh`, or `core/release/deploy_windows.cmd x64|arm64` under a Visual Studio prompt), or take one from a CI run's `objeck-<platform>` artifact. Each tool below exists in the tree.

```bash
# The release gate for this machine (clean checkout of the commit; writes rc-results/2026.11.4/<platform>.txt)
tools/cicd/verify_platform.sh 2026.11.4                  # Linux x64, Linux ARM64, macOS arm64 (add --skip-build to test an existing tree)
```

```cmd
tools\cicd\verify_platform.cmd 2026.11.4 x64             REM or arm64, on a machine of that architecture
```

```bash
# Regression, both modes, from programs/regression
cd programs/regression
./run_regression.sh x64                                  # or arm64
OBJECK_JIT_THRESHOLD=1 ./run_regression.sh x64
OBJECK_NURSERY=256k OBJECK_GC_VERIFY=1 TEST_TIMEOUT=300 ./run_regression.sh x64          # nightly "minor stress"
OBJECK_VM_ARGS=--gc-threshold=64k OBJECK_GC_VERIFY=1 TEST_TIMEOUT=300 ./run_regression.sh x64   # nightly "major stress"

# VM flag, debugger and DAP tests
python3 run_vm_flag_tests.py ../../core/release/deploy-x64/bin
./run_debugger_tests.sh x64
python3 run_dap_tests.py ../../core/release/deploy-x64/bin
cd ../..

# Judge a regression log the way the gate does
python3 tools/cicd/gate_manifest.py --help
python3 tools/cicd/gate_manifest.py lint                 # the skip allowlist agrees with the test sources

# Differential, fuzzer, EMI
python3 programs/regression/run_differential.py core/release/deploy-x64/bin -j 4 [--rotate]
python3 tools/fuzz/run_fuzz.py --bin core/release/deploy-x64/bin --count 200 --seed 1 -j 6
python3 tools/fuzz/emi.py --bin core/release/deploy-x64/bin --variants 10 --seed 1 -j 8

# Loader: mutation campaign, corpus gate, libFuzzer (clang and libclang-rt needed for the last)
python3 tools/fuzz/adhoc/obe_campaign.py --obr core/release/deploy-x64/bin/obr --seeds <dir of .obe> --out <dir> --count 30000 --seed 2 --modes default,off,jit1 --gdb
python3 tools/fuzz/adhoc/obe_corpus_gate.py . core/release/deploy-x64 <out dir>    # ~5 min; must print 'verdict: PASS'. On Linux tools/cicd/local_linux.sh <ref> runs it (--skip-corpus leaves it out)
python3 tools/fuzz/loader/run_nightly.py --bin core/release/deploy-x64/bin --work <dir> --minutes 5 --seed 1 --out <dir>

# Stress loops (a test compiled once, run N times per mode) and the stress probe
python3 tools/cicd/nightly_triage.py loop --leg local --out <dir> --bin core/release/deploy-x64/bin --src-dir programs/regression --tests thread_fault_join_many,dtls_close_races --runs 100 --modes off,1 --timeout 300
python3 tools/cicd/stress_probe.py run --bin core/release/deploy-x64/bin --out <dir> --runs 5 --jobs 2

# Libraries rebuilt from source and compared with the committed set (throwaway checkout: --in-place deletes core/lib/*.obl)
bash tools/cicd/obl_from_source.sh build --in-place && bash tools/cicd/obl_from_source.sh compare

# ThreadSanitizer (Linux x64, GCC)
tools/tsan/run_tsan.sh <deploy-or-build-tree>

# Build-free checks, including "Markdown links and anchors resolve"
python3 tools/cicd/local_ci.py
python3 tools/cicd/check_doc_links.py

# Shipped examples, strictly compared
python3 programs/deploy/build_examples.py --run --opt s0,s3

# Portable Linux release on the distribution matrix (needs docker)
tools/packaging/build_portable_linux.sh --help
tools/packaging/test_portable_linux.sh <objeck-linux-x64_VERSION.tgz>

# The review ledger: the counts in section 5 and in REVIEW_LEDGER.md
python3 -c "import csv,collections as c;r=list(csv.DictReader(open('docs/testing/review_ledger.csv')));print(c.Counter((x['round'],x['pass'],x['status']) for x in r))"
git log v2026.11.3..HEAD --no-merges --format=%s | grep -cE '\bR2-S[0-9]'            # commits that carry a round-2 ID
git log v2026.11.3..HEAD --no-merges --format=%s | grep -cE '\bR3-[A-G]-[0-9]'       # commits that carry a first-pass round-3 ID
git log v2026.11.3..HEAD --no-merges --format=%b | grep -c 'Co-Authored-By: Claude Fable 5.2'   # trailers by model
```

Nightly and the other long workflows by hand (GitHub CLI): `gh workflow run nightly-hardening.yml` (inputs: `ci_run_id`, `seed`, `fuzz_count`, `stress_runs`), `gh workflow run soak.yml -f minutes=330`, `gh workflow run verify-platforms.yml -f version=2026.11.4 -f platforms=all`, and for the dry run `gh workflow run release-build.yml --ref <branch> -f version=2026.11.4` (a branch, never a tag: the automatic publish path takes only a tag).

Advice that applies to all of them: run stress and loops on a quiet machine; record the commit, seed, platform and mode for anything probabilistic (the fuzzers print their seed); compare suite totals, not just whether the run finished; and treat a check you have never seen fail with suspicion until you have fed it a known-bad input.
