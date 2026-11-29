# Release test plan (v2026.11.4)

What is run on the frozen release commit, on which platform, with what pass criterion, and what evidence is kept. This is the plan behind [How Objeck is tested](../TESTING.md); the other pages in [docs/testing](README.md) describe the mechanisms and platforms in general, this one lists what the release runs and what counts as done.

**The plan runs at a single frozen commit.** Every row below is run from a clean checkout of that exact commit; a result at another commit does not count. The actual results, with the commit hash they were recorded at, are in the results table of [How Objeck is tested](../TESTING.md#7-results-for-v2026114). This page holds no results.

## 0. Rules

- **A skipped phase is not a pass.** The only skips allowed are the named hardware, API-key, display, database and GPU tests; each declares `# SKIP_ALLOWED: <reason>` in its source, and `python tools/cicd/check_windows_shards.py --lint-skips` checks the declarations against the sources.
- **A check that can only pass is a finding.** The rule the project applies to every gate it adds is a negative control (a `--self-test`, a fixture or a known-bad input) that must fail; the compiler checks in section 3 each have one, and the plan's review (section 8) asks of every row whether it can pass without running its case.
- **Counts are compared to the previous gate, not just to zero.** A test count that drops is a failure; so is a test that disappears, changes outcome, or is skipped outside the platform-and-mode allowlist.
- **A failure is reproduced alone, then classified** as a bug, an environment problem (a local filter returning a block page on loopback, a missing library on the machine, a missing key) or a flake. A flake is not accepted until its rate has been measured in a loop and its cause stated; an unexplained one blocks the tag. The original failure stays in the evidence even if later reruns pass (platform, mode, seed, attempts, signature).
- **Loopback network tests run with local traffic filtering off** on the Windows and macOS test machines; a filter's block page in a failing test's output is an environment failure and the test is rerun with filtering off.
- **Shared machines are throttled** (low priority, load checked before heavy steps) so that a stress run does not produce false failures in a validation run beside it.

## 1. Platform gates

One script per platform, from a clean checkout of the frozen commit. Each writes `rc-results/2026.11.4/<platform>.txt` with `commit=<sha>` and `verdict=PASS|FAIL` (see [PLATFORMS.md](PLATFORMS.md)).

| Platform | Machine | Command | Pass criterion |
|---|---|---|---|
| Linux x64 | Ubuntu x64 box, with Docker | `tools/cicd/verify_platform.sh 2026.11.4` | `verdict=PASS`, `commit=` the frozen commit |
| Windows x64 | Windows x64 workstation | `tools\cicd\verify_platform.cmd 2026.11.4 x64` | same |
| Windows ARM64 | Windows ARM64 laptop, native `cmd` | `tools\cicd\verify_platform.cmd 2026.11.4 arm64` | same, and `PROCESSOR_ARCHITECTURE=ARM64` |
| Linux ARM64 | the same laptop's WSL2 (aarch64) | `tools/cicd/verify_platform.sh 2026.11.4` | same |
| macOS arm64 | Mac with Apple silicon | `tools/cicd/verify_platform.sh 2026.11.4` | same, not under Rosetta |

Each phase must read `PASS` in the result file: `tree`, `version`, `prereqs`, `build`, `regression` (default), `regression_jit1` (every method compiled on its first call, `OBJECK_JIT_THRESHOLD=1`), `vm_flags`, `debugger`, `dap`, `nesting_limit`, `dead_store_chain` and `stack_depth`. The regression totals are compared with the previous gate's per-test, per-mode manifest ([gate_manifest.py](../../tools/cicd/gate_manifest.py)), not just with the summary line: the gate fails on a summary whose counts cannot be found.

## 2. Extra regression modes (Linux x64 unless noted)

- `OBJECK_GC_VERIFY=1` over the full regression (a longer per-test timeout for `gc_deep_chain`), a small-nursery variant (`OBJECK_NURSERY=256k`) and a major-collection stress variant (`--gc-threshold=64k`).
- `OBJECK_JIT_PATCH_VERIFY=1` with `OBJECK_JIT_THRESHOLD=1`; `OBJECK_JIT_ALLOC_REG=0`; `--jit=off`.
- The differential runner (`programs/regression/run_differential.py --rotate`) over the whole suite, five configurations: 0 divergent; it fails on an empty suite and does not count skipped tests as comparisons. The EMI runner (`tools/fuzz/emi.py`, fixed seeds): 0 divergent, and it fails on zero effective comparisons.
- ThreadSanitizer (`tools/tsan/run_tsan.sh`) over the thread, telemetry, TLS, MCP and agent tests: only the documented patch-versus-dispatch race and the listed racy tests. Suppressions are exact-stack signatures; the documented exception does not cover a backend compiler read, a dynamic-site write or a new signature.
- Stress loops (30 to 300 runs of one compiled test, three modes each) over the thread restart and join, thread-fault, JIT dynamic-call, virtual-dispatch, agent-scope, TLS and DTLS close-race, pipe and FIFO line-acknowledgement, telemetry and CNN-training tests. The CNN loop checks byte-identical output across all runs and across core kinds (`tools/ml/cnn_repeat.sh`). Race cases driven by pause points run through `run_vm_flag_tests.py`, and the evidence records that each pause point and its competing operation were reached.
- Loader and `.obe` fuzzing: the mutation campaign (`tools/fuzz/adhoc/obe_campaign.py`, pinned seed, mutant count and seed images) fails on any crash signature that is not in the accepted list (`obe_accepted_crashes.json`), rather than on a count; and the corpus gate (`tools/fuzz/adhoc/obe_corpus_gate.py`), which uses fresh output directories, accounts for every source and configuration pair (loaded, expected compile refusal, or named exclusion) and records attempted and completed counts.

### Procedures that exist but are not part of this release's evidence

These are available to run, but no result for v2026.11.4 is recorded, so the plan does not count them: AddressSanitizer and UndefinedBehaviorSanitizer builds of `obr` and `obc` over the full regression; Valgrind over a sample of programs; a flake census (repeated full regressions in stressed modes, with 50 reruns of any single failure); a timed libFuzzer run on the loader (`tools/fuzz/loader/`).

## 3. Language and compiler checks

- **Compile behavior against the previous release.** Every corpus program (regression, examples, deploy, tools) is compiled at `-opt s0` and `s3` by the previous release's compiler with its own library tree and by the candidate with its own (the image layout changed, so raw `.obe` identity across releases means nothing). The comparison is of behavior (regression outputs, decoded instruction streams where the format allows), with a reviewed list of intentional differences. Separately, old-image refusal tests, and the 64 candidate libraries rebuilt twice from clean outputs, recording the optimizer profile and file hashes.
- The compiler checks: `check_nesting_limit.py`, `check_compile_time_ceiling.py`, `check_dead_store_chain.py`, `check_loop_condition_postfix.py`, `check_conditional_operand_postfix.py`, `check_match_lowering.py`, `check_lib_generic_inference.py`, `check_lib_enum_consts.py`, `check_obe_version_mismatch.py` (all in `programs/regression/`), `tools/cicd/check_obl_versions.py`, `tools/cicd/gen_trap_signatures.py --check` and the diagnostics tests.
- Each new behavior in the release has a test that fails on the previous release (loop-condition `i++`, `{$` inside `{$`, `match` subject forms, postfix updates under `?:`, `??` and `?->`, boxed indices, `select` and `match` on call chains, String literals of more than 6 elements, interpolation error positions).
- The postfix, guarded-index, loop-invariant-motion and dead-store cases also run at `-opt s1` and `s2`, with exact asserted results (aliased ternary assignment, a callee reading the updated field, a skipped guarded subscript, a float-zero fallback), and as source versus linked `.obl`, including a debug-built library.
- On native Windows ARM64, Linux ARM64 and macOS arm64: the targeted methods are shown to compile to native code (`OBJECK_JIT_REPORT`), with concurrent call-site publication, branch-reach fallback and register preservation across calls; thread join and restart on both Windows architectures; the forced DTLS hand-off and descriptor-reuse case on macOS as well as Linux.

## 4. Libraries, MCP and agents

- The MCP and agent tests: `mcp_launch_test`, `mcp_stdio_test`, `mcp_stubs_test`, `mcp_tool_tags_diag_test`, `json_class_diag_test`, `agent_decl_diag_test`, `prompt_literal_diag_test`.
- MCP cancellation (a named session over HTTP, a rejected-call cancel, stdio); a sessionless call never cancels and carries the `_meta` note; generated entry selection by metadata (a look-alike class, an instance `McpMain`).
- Agent scopes: ancestry capture, a late worker, the deadline clock, the reaper, one-shot agents repeated.
- Networking: WebSocket (TCP and TLS) pings, handshake CR/LF, TLS and DTLS races, UTF-8 and NUL reads, OpenAI and Ollama status gates, JSON number grammar against a bignum reference, HTTP and HTTPS body limits, the TLS receive timeout.
- A Nil-receiver probe over every trap-bodied library method: 0 segfaults.
- Recorded separately: `cipher_aes_versioned`, the `api_key_insecure_tls_*` tests (dummy credentials), console end-of-file, Windows console wide-mode `Char[]` reads at nonzero offsets, and the `tools/llm_eval/run_tests.py` suite.

## 5. Examples, documentation and packaging

- `programs/deploy/build_examples.py --run --opt s0,s3` on a fresh deploy tree: every runnable example is compared strictly with its stated output; the network, display, key and database examples are compiled only.
- `tools/cicd/check_site_examples.py`, the documentation link and anchor checks, `tools/docs/guides_to_html.py --check`, the editor API index, the formatter sync check, `tools/cicd/check_docs_deps.py --docs`, and the formatter regression and corpus run (`tools/lsp/tests/format_corpus.py`: reuse, idempotence, meaning preserved).
- The portable Linux archive for x64 and arm64 (`tools/packaging/build_portable_linux.sh`): the candidate archive is unpacked into a fresh tree and checked with `check_docs_deps.py --portable`, smoke-tested on the distribution matrix (`test_portable_linux.sh`), and its hash is recorded with the results; an ELF gate runs on the artifacts; `.deb` package tests; and a forced-failure build (`test_build_portable_failure.sh`) leaves the previous good archive and unrelated archives intact.
- A macOS `.pkg` clean-machine install test and a Windows installer and ZIP install test.
- A release dry run: `release-build.yml` dispatched from a non-tag branch at the frozen commit with the real version, with every job green including the macOS install test; then one nightly hardening run.
- Performance claims in the changelog are given named workloads and tolerances and checked by `perf-gate.yml`. Benchmark numbers on [the performance page](../performance.md) are re-measured after the final gates.

## 6. Static analysis and reviews

- A Coverity scan of the frozen commit: every new defect fixed or annotated with a reason, and the outstanding count recorded. CodeQL: no new alerts. Secret scan: clean.
- The independent reviewer's delta round over the commits after its last pin, and the independent tester round ([REVIEW_LEDGER.md](REVIEW_LEDGER.md)).

## 7. Evidence kept

For each row: the commit, the machine, the command, the counts and the log. The release evidence comment lists them and the `rc-results/2026.11.4/*.txt` files are attached. A row without evidence is not done.

Before the tag, every required row is reconciled against the frozen commit, the actual test identities, the platform and mode, and the artifact hash where one applies. A missing row, an unexplained failure or an unobserved required interleaving leaves the gate open.

## 8. How the plan itself is reviewed

The plan is reviewed against the release's change list before the run starts, with four questions:

1. Is there a change in the release (the changelog and the merged fix list) that no row exercises?
2. Is there a row whose pass criterion can be met without running its case (an empty list, a zero count, a skipped phase, a marker in a comment)?
3. Is a platform, optimization level, JIT mode or library mix missing for a change that is architecture- or mode-specific (ARM64 JIT patching, macOS socket shutdown semantics, Windows handle handling, `-opt s1` and `s2` passes)?
4. Are the flake and skip rules strict enough to keep an unexplained failure from shipping?

The first round of this review found rows that could go green without proving their cases ran (a gate that accepted a summary without counts, a differential run over an empty suite, a crash allowance by count instead of by signature, commands in the plan that did not yet exist in the tree). The rules in sections 0 to 2 are the result.
