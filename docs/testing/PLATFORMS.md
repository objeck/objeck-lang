# Platforms and gates (release v2026.11.4)

Objeck ships for five targets. Each is tested twice, by different means: on a cloud runner at every push, and on a physical machine at the one commit that is about to be tagged. This page says what each of those runs, why both exist, and what only one platform has found. The overview is [How Objeck is tested](../TESTING.md); the checks themselves are described in [MECHANISMS.md](MECHANISMS.md).

No machine names, addresses or accounts appear in this repository's test documentation. Machines are described by kind.

## The five targets

| Target | Cloud leg (every push) | Release gate machine (frozen commit) | Gate script |
|---|---|---|---|
| Windows x64 | `windows-2025-vs2026` runner, suite split into 6 shards per pass ([ci-windows.yml](../../.github/workflows/ci-windows.yml)) | a Windows x64 workstation | [verify_platform.cmd](../../tools/cicd/verify_platform.cmd) `x64` |
| Windows ARM64 | `windows-11-arm` runner | a Windows 11 ARM64 laptop | [verify_platform.cmd](../../tools/cicd/verify_platform.cmd) `arm64` |
| Linux x64 | `ubuntu-24.04` runner | a Linux x64 build machine, run natively | [verify_platform.sh](../../tools/cicd/verify_platform.sh) |
| Linux ARM64 | `ubuntu-24.04-arm` runner | WSL2 on the Windows ARM64 laptop | [verify_platform.sh](../../tools/cicd/verify_platform.sh) |
| macOS arm64 | `macos-15` runner | a Mac with Apple silicon | [verify_platform.sh](../../tools/cicd/verify_platform.sh) |

The runner names are the ones in [ci-build.yml](../../.github/workflows/ci-build.yml) and [verify-platforms.yml](../../.github/workflows/verify-platforms.yml). A WSL2 Ubuntu on the Windows x64 workstation is also used to run the POSIX scripts and the Linux-only tools before a push; it is not one of the five gates.

Both scripts refuse to test an architecture they are not running on: the Windows script stops when the requested architecture is not the host's, and the macOS script stops in a shell running under Rosetta, because what either would test is not what a user on that architecture runs.

## What a cloud leg runs (every push and pull request)

The same set on all five, with the POSIX-only and Linux-only steps added where they apply:

- Build the toolchain and the deploy tree the way the release does, then check that the libraries the tree links match the declared runtime dependencies (POSIX legs).
- The regression suite twice: as is (the default JIT compiles a method on its tenth call, or on entry if it has a loop) and with `OBJECK_JIT_THRESHOLD=1` (every method compiled on its first call). Windows runs each pass as 6 shards, and [check_windows_shards.py](../../tools/cicd/check_windows_shards.py) proves by test name that the shards together ran exactly the tests in the directory.
- VM flag tests, debugger tests and Debug Adapter Protocol tests.
- Linux, macOS and ARM64 legs add the ODBC DSN, OpenGL-required and ONNX steps where the runtime exists. The Linux x64 leg also builds and strictly compares every shipped example and the code samples of the project site, and builds the API docs.
- A separate `tools` job and a `libs` job (the committed libraries are rebuilt from source and compared byte for byte) run without a platform build.

A nightly workflow adds the long checks (differential testing, a program fuzzer, the suite under the heap verifier, GC stress loops, a loader fuzzer) on all five legs; see [MECHANISMS.md](MECHANISMS.md#4-concurrency-gc-and-soak).

## What a release gate runs (one frozen commit, one machine)

[verify_platform](../../tools/cicd/verify_platform.sh) is the same procedure on every machine. From a clean checkout of the commit it writes one `key=value` line per phase to `rc-results/<VERSION>/<platform>.txt`, with `commit=<sha>` and `verdict=PASS|FAIL`:

| Phase key | What it does |
|---|---|
| `tree`, `version`, `prereqs` | the checkout is clean and carries the release version; the tools the run needs exist |
| `build` | builds the deploy tree as `release-build.yml` does (the only value that may be `SKIPPED`, under `--skip-build`, which tests an existing tree) |
| `regression`, `regression_jit1` | the suite in the default mode and with every method compiled; each log is judged by [gate_manifest.py](../../tools/cicd/gate_manifest.py), not by its summary line |
| `vm_flags`, `debugger`, `dap` | VM flag tests, `obd` scenarios, Debug Adapter Protocol sessions |
| `nesting_limit`, `dead_store_chain`, `stack_depth` | compiler checks that need generated programs |

Any phase that is not `PASS` fails the verdict; the one exception is `build=SKIPPED`, which both wrappers record under `--skip-build` (testing an existing tree). [verify-platforms.yml](../../.github/workflows/verify-platforms.yml) can run the same script on the cloud runners and fails unless every requested leg reports `PASS` at the same commit; it was written after a release candidate had one platform passing at one commit and another at a different one.

On top of the gate, the maintainers loop the concurrency-sensitive tests on the gate machines (for example 100 runs of one test in each of three JIT modes). A loop needs a quiet machine; a loaded host produces false timeouts, so a failure under load is rerun alone before it is classified.

## Why both a cloud leg and a physical gate

- **The cloud leg is fast, identical and per commit.** It catches most regressions within the pull request. It cannot cheaply run hundreds of repetitions of a timing-sensitive test, and it cannot show what happens on a machine configured differently from a runner image.
- **The physical gate pins one SHA across all five.** It is the evidence that the commit to be tagged, not an earlier one, passed on every target, and it is where the stress loops run.
- **Different machines disagree in useful ways.** The table below lists defects seen first, or only, on one platform. Each row cites its source.

| Seen on | Defect | Source |
|---|---|---|
| macOS arm64 cloud runner | a bounded agent model call kept a reply that arrived before the loop first looked, after a cancel: `agent_worker_release_test` failed once | commit `d9b059a108` |
| macOS arm64 cloud runner | the first-use test of the agent worker reaper timed out at 200 rounds (over 60 s there, 24 s on Linux); reduced to 60 | commit `b1ddfe7ede` |
| macOS arm64 gate machine | debugger `goto` into the middle of a statement was accepted after a verifier change | [PR #1884](https://github.com/objeck/objeck-lang/pull/1884) |
| a real Mac, via round 4 | `verify_platform.sh` would have failed every passing gate on stock macOS bash 3.2 when no baseline existed | [PR #1913](https://github.com/objeck/objeck-lang/pull/1913) |
| Windows x64 | two threads printing from a compiled loop when `Main` returned ended the process with an access violation in 69 of 100 runs (default JIT) and 58 of 100 (threshold 1); Linux x64 showed 0 of 400 | commit `72fce8a168` |
| Windows x64 | a `Thread` restarted without `Join` reached 6,016 open handles after 6,000 restarts; the Linux x64 symptom was extra memory mappings | [PR #1912](https://github.com/objeck/objeck-lang/pull/1912) |
| ARM64 | an ARM64 JIT method over 262,143 words segfaulted (branch reach); it is now interpreted | [PR #1884](https://github.com/objeck/objeck-lang/pull/1884) |

## The portable Linux archive

The Linux release is built in an AlmaLinux 8 container with static C++ and TLS libraries so that it runs on every glibc 2.28 or newer distribution ([build_portable_linux.sh](../../tools/packaging/build_portable_linux.sh)). The previous release started only on Ubuntu 24.04 ([PR #1880](https://github.com/objeck/objeck-lang/pull/1880)). [test_portable_linux.sh](../../tools/packaging/test_portable_linux.sh) unpacks the tarball into a fresh tree and holds it to `check_docs_deps.py --portable` (no glibc symbol newer than 2.28, only the C and C++ runtime and zlib linked, PIE, full RELRO, non-executable stack). It then runs the archive in clean containers on every image in [runtime_deps.json](../../core/release/runtime_deps.json): Ubuntu 22.04, 24.04 and 26.04, Debian 12 and 13, Fedora (latest), Arch Linux (latest, x64 only) and AlmaLinux 8. In each it compiles and runs a program, makes an HTTPS request to a local TLS server, runs the first 20 shipped examples and inspects the native libraries. The details, including the two image exclusions, are in [MECHANISMS.md](MECHANISMS.md#6-gate-integrity).

The native-library check once accepted the target's own PIE executable renamed to a `.so`; that was found by the fourth review round and is case study 6 in [CASE_STUDIES.md](CASE_STUDIES.md).

## Release dry run

[release-build.yml](../../.github/workflows/release-build.yml) run from a branch builds every artifact and cannot publish. For v2026.11.4 the dry run at `dc6a63375f` (run 46145408263) passed all 12 jobs: prepare, libraries, API docs, LSP package, the five platform builds, two macOS install tests (`macos-15` and `macos-26`) and the summary. A dry run at an earlier candidate, `c4cfb088ab`, also passed. For the frozen code `5421163c71` the dry run was made from the branch `release-dryrun/2026.11.4`: 12 of 12 jobs succeeded and nothing was published (this page does not record the commit that branch was cut at).

## Limits specific to platforms

- ARM64 is covered by one hosted runner type per OS in cloud and by a small number of physical machines at the gate; macOS by one hosted arm64 runner type and one Mac.
- Windows ARM64 loops are run on one laptop; Linux ARM64 is exercised natively in the cloud and through WSL2 at the gate, which is a virtualized kernel.
- No baseline manifests are committed for any platform yet, so the comparison against the previous gate (a test that vanished, a pass that became a skip) is inactive; see [the limits in the overview](../TESTING.md#8-threats-to-validity-and-limits).
