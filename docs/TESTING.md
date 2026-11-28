# How Objeck is tested (release v2026.11.4)

This page is for engineers and security reviewers who want to judge how Objeck is tested and verified before a release. It describes what exists in this repository at the release candidate, how to run each check, and what each check cannot find. It does not claim more than the files show; where a result is not in yet, the results table says `pending`.

- **Frozen commit.** `dc6a63375f99b6a6c11b80bc3ba9169f757f5708` (`origin/master` when this page was written). Counts below were read from that tree.
- **Companion pages.** [TESTING_AND_ASSURANCE.md](TESTING_AND_ASSURANCE.md) is the catalogue of every mechanism (its counts were written against an older commit and drift). [SECURITY_MODEL.md](SECURITY_MODEL.md) says what the VM trusts. [NEGATIVE_AND_FUZZ_TESTING_2026_11.md](NEGATIVE_AND_FUZZ_TESTING_2026_11.md) is a dated snapshot of a negative and fuzz run. [CI_CD.md](CI_CD.md) and [release_process.md](release_process.md) describe the pipeline. This page is the release view: what was run on the release candidate, in what order, and why a green result can be trusted.

## Contents

1. [At a glance](#1-at-a-glance)
2. [Positive tests](#2-positive-tests)
3. [Negative tests](#3-negative-tests)
4. [Differential and equivalence testing](#4-differential-and-equivalence-testing)
5. [Concurrency, GC and soak](#5-concurrency-gc-and-soak)
6. [Static analysis and supply chain](#6-static-analysis-and-supply-chain)
7. [Gate integrity](#7-gate-integrity)
8. [Independent review](#8-independent-review)
9. [Results for v2026.11.4](#9-results-for-v2026114)
10. [Known limits](#10-known-limits)
11. [How to reproduce](#11-how-to-reproduce)

## 1. At a glance

Objeck is a compiler (`obc`), a virtual machine with an interpreter and a JIT for AMD64 and ARM64 (`obr`), a generational garbage collector, and a standard library, about half of it written in Objeck itself (64 `.obl` files in [core/lib](../core/lib)). The tests are layered:

- **Every push and pull request** runs five native platform legs (Windows x64, Windows ARM64, Linux x64, Linux ARM64, macOS arm64) plus a build-free `tools` job and a library rebuild job ([ci-build.yml](../.github/workflows/ci-build.yml)).
- **Every night** a second workflow runs the long checks CI cannot afford per push: differential testing, a program fuzzer, the suite under the heap verifier, GC stress loops and a loader fuzzer ([nightly-hardening.yml](../.github/workflows/nightly-hardening.yml)).
- **Before a tag** the exact commit goes through one scripted gate per platform ([verify_platform.sh](../tools/cicd/verify_platform.sh), [verify_platform.cmd](../tools/cicd/verify_platform.cmd)), a soak, a Coverity scan, independent code review and a release dry run, and the automatic publish path takes only a tag (a maintainer can dispatch a manual publish, section 7).

```mermaid
flowchart LR
    A["Commit / pull request"] --> B["ci-build: 5 platform legs,<br/>tools job, libs job,<br/>CodeQL, gitleaks"]
    B --> C["Merge to master"]
    C --> D["Nightly hardening<br/>(differential, fuzz, GC verifier,<br/>stress loops, loader fuzz)"]
    C --> E["Freeze a release candidate"]
    E --> F["verify_platform on<br/>5 platforms at one commit"]
    E --> G["Soak, Coverity,<br/>independent review"]
    F --> H["Release dry run<br/>(branch, cannot publish)"]
    G --> H
    H --> I["Tag vYYYY.M.P"]
    I --> J["release-build, release-publish<br/>(tag only), signing"]
```

Two rules run through everything below. A check must be able to fail (section 7), and a skipped test is not a pass unless the skip was declared in advance and reviewed.

## 2. Positive tests

### Regression suite

- **What it is.** Self-asserting programs in [programs/regression](../programs/regression): language, generics, closures, records, strings, collections, exceptions, JIT code generation (`jit_*`, `arm64_*`), minor and major collection, threads, JSON, XML, regex, networking and TLS, ML, MCP and agents. The generated [inventory](../programs/regression/TESTS.md) lists each test and states the current runtime and debugger test counts; the figures below are the results of the frozen commit `dc6a63375f`, which had 1266 runtime tests, and the inventory has grown since.
- **How a result is decided.** Each `.obs` is compiled with `obc -opt s3 -lib cipher,collect,xml,json` (plus its `# EXTRA_LIBS:` line) and run once with `obr`. Exit 0 passes; a printed `SKIP:` line makes it a skip; a run past `TEST_TIMEOUT` fails. Negative tests have their own rules (section 3). The full rules and directives are in the [suite README](../programs/regression/README.md).
- **How counts are made.** The runner prints a `Results:` line; since this release no gate accepts that line alone. [gate_manifest.py](../tools/cicd/gate_manifest.py) reads the runner's log into a per-test, per-mode manifest and checks that the tests named agree with the counts (section 7). On the frozen commit `dc6a63375f` the totals are 1266 on every platform (passed plus skipped plus failed): 1250 + 16 + 0 on Windows x64 and macOS, 1252 + 14 + 0 on Linux ARM64.
- **Two passes, always.** CI and every platform gate run the suite as is (the default JIT compiles a method on its tenth call, or on entry if it has a loop) and again with `OBJECK_JIT_THRESHOLD=1`, which compiles every method on its first call. The second pass exists because a JIT bug in a method called a few times never runs compiled in the first. The ci-build step comments explain the history.
- **Run it locally.** Build or download a deploy tree, then:

  ```bash
  cd programs/regression
  ./run_regression.sh x64                              # or arm64; REGRESSION_SHARD=i/n shards it
  OBJECK_JIT_THRESHOLD=1 ./run_regression.sh x64       # every method compiled
  ```

  ```cmd
  cd programs\regression
  run_regression.cmd x64
  ```

  Windows CI splits the suite into 6 shards per pass; [check_windows_shards.py](../tools/cicd/check_windows_shards.py) proves the shards together ran exactly the tests in the directory, by name (section 7).

### Other positive runners

| Runner | What it checks | Where |
|---|---|---|
| [run_vm_flag_tests.py](../programs/regression/run_vm_flag_tests.py) | VM and compiler behaviour the regression runner cannot see: flag validation, identical output under `--jit=off`, default and `--jit=1`, exit status of a dying VM, the heap verifier and its fault injection, GC reference-map audits, loader refusals, one mutated operand per verifier rule. Numbered sections; the script header describes each and the defect that motivated it. | every CI leg; every platform gate |
| [run_debugger_tests.sh](../programs/regression/run_debugger_tests.sh) / `.cmd` | 14 `obd` command-line scenarios (`expect` on POSIX) | every CI leg; every gate |
| [run_dap_tests.py](../programs/regression/run_dap_tests.py) | Debug Adapter Protocol sessions over stdio: breakpoints, stepping, variables, `setVariable`, logpoints, restart, threads, data breakpoints, non-ASCII names | every CI leg; every gate |
| [build_examples.py](../programs/deploy/build_examples.py) `--run --opt s0,s3` | every shipped example compiles with its documented libraries and prints what its own header says (`output:` block; `<int>`/`<any>` mark varying fields; an example with no block fails). Examples needing a display, a database, a key or the internet are compiled only. Fixtures: [test_build_examples.py](../tools/cicd/test_build_examples.py) | Linux x64 leg of ci-build |
| [check_site_examples.py](../tools/cicd/check_site_examples.py) | the code samples on objeck.org compile, run and print what the pages show | Linux x64 leg |
| `check_*.py` in [programs/regression](../programs/regression) | compiler behaviours that need generated programs: nesting limit, stack depth, dead-store chains, loop-condition and conditional-operand postfix updates (thousands of generated statements checked against a rule written in Python), match lowering, library generics and enums, console offsets, `Nil` receivers on every trap-bodied library method | ci-build steps; three of them in every gate |
| Library tests | `.obs` regression tests per library (`collect_*`, `json_*`, `tls_*`, `mcp_*`, `agent_*`, `ml_*`, `nlp_*`, `rag_*`) and the tool tests under [tools/](../tools) (LSP, formatter, updater, mock inference server) | ci-build `tools` job and legs |

The editor tooling is tested too: the formatter must return the program it was given for every example and regression program that compiles ([format_corpus.py](../tools/lsp/tests/format_corpus.py), run by hand after a formatter change).

### Tests that skip, and why a skip must be declared

Some tests need something a machine may not have: an API key, a model server, a GPU, an OpenGL 3.3 context, a database data source, a native library. They print `SKIP:` and exit 0. A skip is not a pass, and a silent skip would let a broken environment look green, so:

- A test that can skip must say so in its first lines with `# SKIP_ALLOWED: <reason>` (40 tests at the frozen commit). A `SKIP:` print without the declaration fails the lint in the pull request; a declaration with no print fails too ([check_windows_shards.py](../tools/cicd/check_windows_shards.py) `--lint-skips`).
- [skip_allowlist.json](../tools/cicd/skip_allowlist.json) is the single reviewed list the gates accept (42 entries: the 40 `SKIP_ALLOWED` tests and the two `GC_STRESS_SKIP` tests that time out under a forced 64 KB threshold), each with a reason, platform glob and mode glob. `gate_manifest.py lint` keeps it in step with the sources in the `tools` job.
- A skip not on the list fails the gate. A test on the list that stops skipping is fine. A test that is missing from the log, or whose PASS became a skip, fails the gate **only when a baseline manifest for the platform is present** (`tools/cicd/gate_baselines/<platform>.json`; none is committed at this release). With no baseline, `judge` still fails a skip that is not allowlisted, a log with no `Results:` line, counts that disagree with the tests named, a test run twice or one that never reported, and a run in which no case passed; but a log that omits a test the previous gate ran, or reports an allowlisted skip where the test used to pass, is accepted if its totals agree and another case passed. The inventory and prior-outcome guarantees begin when the first baseline is recorded.
- Three tests always skip in CI because they need a key or a server: `api_openai_test`, `api_gemini_test`, `api_ollama_test`. `OBJECK_GL_REQUIRED=1` and `OBJECK_REQUIRE_ODBC=1` turn the OpenGL and ODBC skips into failures on the legs that have those.

## 3. Negative tests

Negative testing asks whether Objeck refuses what it should, with a useful message and without crashing.

### Refusal tests in the regression suite

- 265 files are named `bad_*.obs`. At the frozen commit 251 files carry `# EXPECT_COMPILE_ERROR: <message>` and 27 carry `# EXPECT_RUNTIME_ERROR` (counted with `grep` on the tree); 140 add `# EXPECT_ERROR_COUNT: <n>`.
- A compile-error test passes only if the compile fails, the log is non-empty and contains the message; with an error count, exactly that many error lines. A runtime-error test passes on a non-zero exit with output. The suite README states the weakness: the message match is a substring, and a runtime-error test does not pin the exit code, so [VM flag tests](#other-positive-runners) check status and text where it matters.
- Where a limit exists, the test also runs the same input without the defect, so a limit that refuses everything cannot pass (for example [http_request_hardening.obs](../programs/regression/http_request_hardening.obs)).
- [run_compiler_robustness.py](../programs/regression/run_compiler_robustness.py) breaks valid programs sixteen ways (a token deleted, a name misspelled, a string left open, a truncated file) and feeds hostile files (NUL bytes, random bytes, deep nesting, a 2 MB string, 20000 errors). Gates: no crash or hang, at least 80% of errors reported at or within two lines of the fault, at most 5% cascading, at most 5% reported only far away, at most 15% compiling with no error. Seed and count are fixed, so a failure reruns identically.
- Compile-error and diagnostics tests run as their own steps: [check_nesting_limit.py](../programs/regression/check_nesting_limit.py) (deep nesting is compiled or refused, never a crash), [check_stack_depth.py](../programs/regression/check_stack_depth.py), the MCP, JSON-class, prompt and agent diagnostics tests, truncated and version-mismatched `.obl` and `.obe` files, a lost or duplicated jump label.

### The load-time verifier

An `.obe` program file is untrusted input to `obr` ([SECURITY_MODEL.md](SECURITY_MODEL.md)). After loading and before any code runs, `Loader::Verify` walks each method and refuses, with `>>> Invalid bytecode: <method>, instruction <n>: <rule> <<<` and exit status 1, among other things: a number used as a reference or the reverse, a float used as an integer, stack underflow, stack heights that differ where control flow joins, a method that can hold more than 1,000 operand words, a trap whose arguments do not match the generated table [trap_signatures.h](../core/shared/trap_signatures.h), a function value naming no method, and (new in this release, `CLASS_RULES`) a reference whose class the image spells being used as an unrelated class. The CHANGELOG entries for v2026.11.4 give each rule and its cost: under 1% more instructions per load.

How it is tested in both directions:

- **It must refuse bad programs.** Sections 30 and 34 of `run_vm_flag_tests.py` hold loader refusals and one mutated operand per rule, each required to be refused at `-opt s0` and `s3` in every JIT mode.
- **It must not refuse good programs.** [obe_corpus_gate.py](../tools/fuzz/adhoc/obe_corpus_gate.py) compiles every program in the tree at each `-opt` level (and `-debug`), plus one whole-library program per library, and loads each image with `OBJECK_VERIFY_ONLY=1` (load and verify, do not run). Every source and configuration pair must end as loaded, an expected compile refusal (listed in [obe_corpus_expected_refusals.json](../tools/fuzz/adhoc/obe_corpus_expected_refusals.json) with a reason), or a named exclusion ([obe_corpus_exclusions.json](../tools/fuzz/adhoc/obe_corpus_exclusions.json)); anything else fails, as does any loader refusal of an image the compiler wrote. A ledger is written. The CHANGELOG records the first full Linux x64 run: 8,899 pairs, 7,953 loaded, 946 expected refusals, 0 unaccounted, 0 loader refusals. The gate also checks that `obc` and the loader count each method's operand stack identically.
- **Mutation campaign.** [obe_campaign.py](../tools/fuzz/adhoc/obe_campaign.py) changes a compiled program one opcode, operand, literal, instruction or record field at a time (and some at byte level) and runs each mutant with the default JIT, `--jit=off` and `OBJECK_JIT_THRESHOLD=1`. A mutant must run, be refused, or stop with a runtime error; a crash fails unless its signature (the faulting function) is in [obe_accepted_crashes.json](../tools/fuzz/adhoc/obe_accepted_crashes.json) (8 signatures at this commit, each with a reason and the class from the [verifier design](design/OBE_TYPE_VERIFIER.md)). The campaign pins and prints its inputs (seed, count, hash of the seed list, modes), fails if fewer mutants completed than requested, and for the pinned inputs requires a crash to be one of the recorded witness mutants, so a new crash at a known site cannot hide behind an old one.
- **The 15 residual crashes.** On the run recorded in the file (30,000 one-change copies of 344 compiled programs, seed 2), 19 mutants still crashed the VM before the final rules; with the `Nil` receiver fix and the class rules, 15 remain. They are accepted, not fixed, because rejecting them needs the static class of each object declaration, which the `.obe` format does not carry; that format change is designed in [OBE_TYPE_VERIFIER.md](design/OBE_TYPE_VERIFIER.md) and not made. The CHANGELOG notes that ten of the 15 go through a reference whose class no image records. Consequence, stated in the security model: a crafted `.obe` is still equivalent to native code. For comparison, SECURITY_MODEL.md ("How this is measured") records 582 crashes of 30,000 changes on an earlier set of programs before this release's verification rules were added, and 45 after them; those are other programs, so the figures are not one continuous series.
- **libFuzzer on the loader.** [tools/fuzz/loader](../tools/fuzz/loader/README.md) builds two targets (`loader_fuzz` on a decompressed image, `loader_file_fuzz` on a file as `obc` writes it) with clang, AddressSanitizer and UBSan, seeded with every compiled regression program. It runs for 30 minutes in the nightly (own job, linux-x64 only) and as an advisory 5-minute job in ci-build (`continue-on-error`, never blocks a merge; skipped for pull requests touching nothing under `core/`, `programs/regression/`, `tools/fuzz/` or the workflow).

### Hostile input to network, MCP, JSON and WebSocket code

These are ordinary regression tests that send bad input to a loopback server or client and require a clean refusal and a still-working peer:

- HTTP server: [http_request_hardening.obs](../programs/regression/http_request_hardening.obs) (header size and count limits, oversized request line, malformed headers, missing Host, path traversal in many spellings), [http_body_limit.obs](../programs/regression/http_body_limit.obs), [http_header_validation_test.obs](../programs/regression/http_header_validation_test.obs); [http_fuzz.py](../tools/fuzz/adhoc/http_fuzz.py) is a raw-socket mutation fuzzer for the server, run by hand.
- WebSocket: [websocket_handshake.obs](../programs/regression/websocket_handshake.obs) (the client checks status, `Upgrade`, `Connection` and the `Sec-WebSocket-Accept` value, new in this release), [websocket_secure_frames.obs](../programs/regression/websocket_secure_frames.obs).
- MCP and JSON-RPC: [mcp_server_malformed_requests.obs](../programs/regression/mcp_server_malformed_requests.obs) (a malformed body gets the JSON-RPC error, not a dead server), [mcp_stdio_test.py](../programs/regression/mcp_stdio_test.py) (a scripted client sends malformed JSON, megabyte messages and in-flight cancellations over stdio), the cancellation tests (`mcp_cancel_before_validation_test`, `mcp_http_*`).
- JSON: [json_number_grammar.obs](../programs/regression/json_number_grammar.obs) and the escape and codec tests.
- Compressed and truncated input: `lang_inflate_limit`, `ml_load_truncated_model`, `check_obl_truncated.py`, `check_loader_alloc_failure.py`.
- Credentials: the OpenAI, Gemini and Anthropic clients return no API key while TLS verification is off (`api_key_insecure_tls_*`), and `Cipher.Decrypt` returns `Nil` for a wrong password or a modified message (`cipher_aes_versioned`).

## 4. Differential and equivalence testing

A differential test needs no expected output: it runs one program several ways and requires the same answer.

- **[run_differential.py](../programs/regression/run_differential.py).** Compiles every regression test at `-opt s0` and `-opt s3` and runs it as `s0/off` (the reference: no optimizer, no JIT), `s3/off`, `s3/default`, `s3/jit1`, and with `--rotate` `s0/jit1`. The oracle is exact stdout plus a zero or non-zero exit status. **stderr is saved but never compared**, and the exit code is not compared exactly (an escaped VM error is -1 from the interpreter and 1 from the JIT bridge). The rule that follows: a test that prints a timing or any run-dependent number must print it to stderr (`->ErrorLine()`), keeping stdout for what must not change; v2026.11.4 moved four tests (`actor_core_test`, `actor_mailbox_test`, `actor_supervisor_test`, `ml_boost_perf`) to that rule. Markers that remove coverage (`NONDETERMINISTIC_OUTPUT`, `DIFF_CONFIGS`, `DIFF_REQUIRES_JIT`) need a stated reason and `NONDETERMINISTIC_OUTPUT` is capped at 5% of the suite ([check_diff_markers.py](../tools/cicd/check_diff_markers.py)). It exits non-zero on an empty suite or zero comparisons, and counts `SKIP:` tests apart from comparisons. Runs nightly on all five legs.
- **Program fuzzer.** [run_fuzz.py](../tools/fuzz/run_fuzz.py) generates deterministic programs (integers, floats, calls and virtual dispatch, `select` and strings, closures, allocation-heavy graphs) and compares a digest and exit status across the same five configurations. It fails if fewer than 70% of generated methods are reported compiled by the JIT (when at least 20 were sampled), so a fuzzer whose code never reached the JIT cannot pass. 200 programs per leg per night; the seed is the UTC date.
- **EMI.** [emi.py](../tools/fuzz/emi.py) ("equivalence modulo inputs") turns regression tests into variants (dead code behind a guard the optimizer cannot fold, blocks a probe run never executes, identity rewrites) that must print what the original prints. It is not scheduled in any workflow; it runs by hand. It exits 2 when too few tests are eligible (fewer than 677 on a whole-suite run) and 3 when it made no effective comparison, so it cannot pass on nothing.
- **Compiler old versus new.** The release plan compares the previous release's compiler with the candidate over the corpus (behaviour and decoded instruction streams, with a reviewed list of intended differences). It is a manual step with no script in the repository; its outcome is not yet in the results table.
- **Libraries rebuilt from source.** [libs.yml](../.github/workflows/libs.yml) runs per push: [obl_from_source.sh](../tools/cicd/obl_from_source.sh) `build --in-place` deletes the committed `core/lib/*.obl`, rebuilds all of them (64 libraries) with the toolchain built from the same tree, and `compare` fails on any byte that differs, any committed library not produced, or any produced library not committed. [check_obl_versions.py](../tools/cicd/check_obl_versions.py) then requires each to carry the toolchain version. Windows additionally checks that its `lang.obl` equals the Linux build.
- **Loader corpus gate.** Described in section 3: images loaded, 0 refused, ledger, and equal operand-stack depth between `obc` and the loader.
- **Deterministic output.** [check_obc_debug_reproducible.py](../programs/regression/check_obc_debug_reproducible.py): `obc` output is reproducible with and without `-debug`.

## 5. Concurrency, GC and soak

Races and collector bugs are the hardest to see, so they get the most dedicated machinery. A failure rate of 0.1% needs thousands of runs; "no failure in n runs" bounds the rate at about 3/n (the rule of three, printed by [stress_probe.py](../tools/cicd/stress_probe.py)), not at zero.

- **Heap verifier.** `OBJECK_GC_VERIFY=1` checks inside every stop-the-world collection: the write-barrier remembered set, old-generation headers, that typed references are zero or live objects of the right type, that nothing old points into the nursery after a collection, frame slots, array terminators. `OBJECK_GC_VERIFY_INJECT=field|barrier|mark|terminator` plants a fault so the verifier can be shown to catch one (tested in `run_vm_flag_tests.py`). `OBJECK_GC_ROOTS=audit` checks the operand-stack reference maps against live stacks. The knobs are tabulated in [TESTING_AND_ASSURANCE.md](TESTING_AND_ASSURANCE.md#9-gc-stress-and-the-objeck_gc_-verification-modes).
- **JIT patch verify.** `OBJECK_JIT_PATCH_VERIFY=1` (see [jit_common.cpp](../core/vm/arch/jit/jit_common.cpp), [JIT_CALL_SITE_PATCHING.md](design/JIT_CALL_SITE_PATCHING.md)) re-runs the whole-program call-site walk that a lookup table replaced in this release and requires the same sites.
- **Nightly stress.** The whole suite under `OBJECK_NURSERY=256k OBJECK_GC_VERIFY=1` (collections every few allocations) and under `--gc-threshold=64k OBJECK_GC_VERIFY=1` (frequent major collections), then three stress tests (`minor_gc_stress`, `core_thread_gc_stress`, `jit_gc_stress`) looped 20 times each in `--jit=off` and `--jit=1`. Each step writes an "unfinished" marker first, so a hang is a recorded failure. The nightly requires the knob to exist in the binary (`--require-text`), so an `obr` that ignores `OBJECK_GC_VERIFY` cannot run the suite unverified and report green.
- **Nightly schedule and triage.** Daily 07:23 UTC and on dispatch, against the binaries of the latest successful master ci-build run. A triage job ([nightly_triage.py](../tools/cicd/nightly_triage.py)) sorts every failure into infrastructure, known ([known.json](../tools/fuzz/known.json)) or new; a missing or off-schema `known.json` is itself reported as new. New failures open one tracking issue per run plus one per cross-leg signature (crash or verifier violation); a green run closes the tracking issue. Time budgets per step are in the workflow (differential 90 minutes, fuzzer 45, each verifier pass 50, stress loops 50, loader fuzz job 80).
- **Stress probe.** [stress-probe.yml](../.github/workflows/stress-probe.yml) (push to `probe/**` branches, or dispatch) loops the GC and JIT fixtures in four modes (default, `jit1`, `nursery256k`, `verify256k`) on all five platforms and reports runs, failures and the 3/n bound per cell. If its time budget runs out, the remaining cells are reported not run and the leg fails.
- **Soak.** [soak.yml](../.github/workflows/soak.yml) is dispatch only, on the commit about to be tagged: 330 minutes per leg (the job limit is 360) of the objeck.org site server under steady client load (whole-file GETs, ranges, bad ranges, missing paths, traversal attempts, bodies compared byte for byte, resident memory sampled) beside loops of the regression suite, the GC stress loop and the program fuzzer. It stops at the first failure. It is the longest job in the workflows.
- **Thread-fault and race tests.** Regression tests for thread behaviour include `thread_fault_isolation`, `thread_fault_registry`, `thread_fault_join_own`, `thread_fault_join_many`, `thread_restart_join`, `thread_raise_exit`, the TLS and DTLS close and accept races (`tls_close_races`, `dtls_close_races`, `tls_listen_close_race`, `dtls_accept_handoff`), `socket_readline_bare_cr`, `tls_select_read`, the agent worker and reaper tests, and `static_files_test`. A flake is not accepted on one clean rerun: it is reproduced alone, classified (bug, environment, or flake with a measured rate and a stated cause) and, when the cause is a race, the fixed code is looped. For this release the pre-tag loops ran each of these in all three JIT modes where the result table says so; the loop commands are in [section 11](#11-how-to-reproduce). Do not run loops on a machine that is busy: a loaded host produces false timeouts, and a quiet machine is part of the procedure.
- **ThreadSanitizer.** [tools/tsan](../tools/tsan/README.md): `run_tsan.sh` builds `obr` with `-fsanitize=thread` and runs the thread-using regression tests (Linux x64, about five minutes on a quiet 32-thread machine). It is not in any workflow. On 2026-11-27 it covered 181 tests, 109 of which had at least one report before fixes; the README tabulates each class (a lock-order inversion that could not deadlock, a benign compare-and-swap read, two real faults fixed: a one-time initialization race on a socket timeout and a teardown race with ending threads, later also a double `close` race on a socket descriptor). Remaining suppressions live in [tsan.supp](../tools/tsan/tsan.supp), each with a reason; the README states what the tool cannot see (compiled JIT code is not instrumented).

## 6. Static analysis and supply chain

- **Coverity Scan.** Run by hand: `core/release/cov_scan.sh` (POSIX) and `cov_scan.cmd` (Windows) rebuild under `cov-build` and upload the capture; the token is read from the environment. Workflows run only [cov_scan_test.py](../core/release/cov_scan_test.py), the large-submission flow against a mock server (the script once printed "Submitted" for an upload Coverity had refused; the response body is now required to say it succeeded). The results page is external, so the findings themselves are not reproducible from this repository. Triage uses Coverity's own classifications: a defect is fixed in the code, or classified (for example False Positive when the analyser's path cannot happen, or Intentional when the behaviour is deliberate), with the reason recorded in Coverity. In this release the CHANGELOG lists fixed batches, among them an MCP batch of 10 findings (`Loader::SelectMcpEntry` null method slot, copies turned into moves in `@tool` generation) and "batch 3" (a signal-dispatcher `fcntl` result, an unsigned wrap in `Cfg::Verify`, null CUDA entry points in the `matrix` library, copies turned into moves, documented lock protocol of `Pool`). The subsection below gives this release's scans.
- **CodeQL.** [codeql.yml](../.github/workflows/codeql.yml): C/C++ (built manually on Linux x64), JavaScript/TypeScript and Python, default query suite, on push and pull request to master and weekly (Monday 13:39 UTC). Findings land in GitHub code scanning. It sees only the Linux x64 build of the C++.
- **Secret scan.** [secret-scan.yml](../.github/workflows/secret-scan.yml) runs gitleaks on the tree and on the release scripts at HEAD, on push, pull request, weekly, and by dispatch. Three agent tests build their fake `sk-` strings from two pieces so no source literal has the shape of a key.
- **Sanitizer builds.** AddressSanitizer and UBSan are used on the loader fuzz targets in CI; the full regression under ASan/UBSan builds of `obr` and `obc`, and ThreadSanitizer, are run by hand and are not scheduled.
- **Dependencies and licenses.** [runtime_deps.json](../core/release/runtime_deps.json) lists what Objeck needs from the operating system. [check_docs_deps.py](../tools/cicd/check_docs_deps.py) has three modes: `--docs` (every package an install instruction names must be listed), `--artifacts <tree> --platform ...` (the libraries the built tree links must match the manifest, both ways), and `--portable <tree>` (the release tree needs no glibc symbol newer than 2.28, the binaries link only the C and C++ runtime and zlib, and keep PIE, full RELRO and a non-executable stack). Third-party components and licenses are listed in [third_party_dependencies.md](third_party_dependencies.md). The runtime_deps drift is a gate on every push (Linux and macOS legs).
- **Workflow hygiene.** GitHub Actions are pinned by commit SHA and moved by weekly Dependabot pull requests ([dependabot.yml](../.github/dependabot.yml)); [check_workflow_yaml.py](../tools/cicd/check_workflow_yaml.py) parses every workflow file (a step name ending in `:` once stopped every CI run from starting, silently) and has a self-test proving it can fail; the CI package installs retry network failures ([apt_harden.sh](../tools/cicd/apt_harden.sh)).
- **Signing and provenance, as present.** macOS: Developer ID signing and notarization in `release-build.yml`. Windows: Authenticode signing is a local step with a hardware token ([sign_release.cmd](../tools/cicd/sign_release.cmd)), not CI. All assets: `SHA256SUMS`, signed with minisign (`SHA256SUMS.minisig`) by `release-publish.yml`, verified by the updater `obu` before it trusts a line ([release_integrity.md](release_integrity.md), [SIGNING.md](../SIGNING.md)); a check fails if anything replaces a published `SHA256SUMS` without re-signing it. **Not present:** SBOM generation and build-provenance attestations (no workflow produces them), and reproducible builds of the native binaries. The `.obl` libraries are reproducible from source (section 4).

### Coverity this release

- **Procedure.** A clean `git archive` export of the exact commit, built under `cov-build` on Linux x64 (WSL): 77 translation units captured, an archive of about 222 MB (the service limit is 500 MB), submitted with the upload script.
- **Release-candidate round.** 19 defects reported, all fixed in code: `std::move` on by-value parameters (the MCP entry refusal, the CNN and tensor wrappers, the debugger's step-in targets, the CFG builder), a loop restructured in the parser's lookahead, an atomic for a counter used across threads, and sleep-under-lock annotations on test pauses. Coverity later reported them fixed.
- **Mid-release scan** of an earlier master: 4 new items, handled the same way.
- **Final scan of `dc6a63375f`:** 6 new items. Four are socket handle conversions where a negative return is stored deliberately as the all-ones "not open" handle (classified Intentional). One is a `size_t` decrement guarded by an invariant, since the counter only decrements for items that incremented it (False Positive). One is a library-internal `try_lock` on a stack-local `unique_lock` inside a standard header (False Positive).
- **One more item, also fixed:** a null check after a dereference in the compiler's `InvalidStatic` (CID 1689699) was classified and also given a null guard in code; that change is PR #1905, **still open (not merged) when this page was written**.
- **Third party:** one item from 2022 in Eigen (matrix-multiply blocking, "argument cannot be negative") is classified False Positive.
- **Policy.** Fix when the defect is real or the fix is cheap. Annotate with `// coverity[...]` and a written reason only for proven false positives and test pauses. Classify the rest on the dashboard with a written reason. Every CID has a classification before tagging.

## 7. Gate integrity

A green result is worth only as much as the check's ability to fail. The release gates are built around that.

- **Gate manifests.** A line such as "1250 passed, 16 skipped" does not show that the same tests ran. [gate_manifest.py](../tools/cicd/gate_manifest.py) `judge` builds a per-test, per-mode manifest from the regression log and fails on: no `Results:` line on exit 0 (the POSIX gate once recorded `PASS (counts not found)`), a test that started and never reported, a test run twice, counts that disagree with the tests named, and a skip not on the allowlist. `compare` fails on a test missing from a candidate manifest, a PASS that is no longer a PASS, and an unlisted skip. Baselines (`tools/cicd/gate_baselines/<platform>.json`) must come from the previous passing gate and are never written by hand; none are committed yet, so at this release the comparison step is inactive and the gate says so (section 10). Unit tests: [test_gate_manifest.py](../tools/cicd/test_gate_manifest.py).
- **Exact-test-identity shard checker.** Windows CI runs the suite as 6 parallel shards per pass. A matrix whose shards were skipped can still report success, so [check_windows_shards.py](../tools/cicd/check_windows_shards.py) fails unless each shard's counts file exists, each shard's total equals the tests it was handed, the shards add up to the tests in the directory, and the tests named in the shard logs are by name exactly the tests in the directory, each once. It has a self-test ("can still detect a bad run") in CI.
- **Negative controls.** Many checks carry a `--test` or `--self-test` mode or a companion test that feeds them a known-bad input: the link checker, the API index check, the native write-barrier scan, the workflow YAML check, the EMI zero-comparison rule, the loader gates, the differential runner (a deliberately divergent fake `obc`/`obr` in [tools/fuzz/faults](../tools/fuzz/faults)), the heap verifier (fault injection). `local_ci.py --self-test` fails if a check a workflow runs is not listed locally.
- **Zero-count refusals.** Differential: empty suite or zero comparisons fails. EMI: exit 2 and 3 above. Campaign: fewer mutants than requested fails. Corpus gate: an unaccounted pair, a stray `.obe`, or a library with no classes linked fails. Stress probe: a time-out leaves the leg failed. Nightly: a tool missing from the checkout fails its step instead of skipping.
- **verify_platform scripts.** Each platform's gate ([.sh](../tools/cicd/verify_platform.sh) for Linux x64, Linux ARM64, macOS arm64; [.cmd](../tools/cicd/verify_platform.cmd) for Windows) must run from a clean checkout, builds the deploy tree as the release does, and records one `key=value` line per phase (tree, version, prereqs, build, regression, regression_jit1, vm_flags, debugger, dap, nesting_limit, dead_store_chain, stack_depth) into `rc-results/<VERSION>/<platform>.txt` with `commit=<sha>` and `verdict=PASS|FAIL`. Any phase that is not PASS, including a skipped one, makes the verdict FAIL; the one exception is `build=SKIPPED`, which both wrappers record under `--skip-build` (testing an existing deploy tree) without failing the verdict. The [verify-platforms.yml](../.github/workflows/verify-platforms.yml) summary fails unless every requested leg reports PASS **at the same commit**; it was written after a release candidate had one platform passing at one commit and another at a different one.
- **What each of the five gates runs.** Per-push CI (all five legs): build, library link checks, regression twice (Windows: sharded), VM flag tests, debugger and DAP tests; Linux, macOS and ARM64 legs add the POSIX-only steps (ODBC DSN, OpenGL required, ONNX where the runtime exists); the Linux x64 leg also runs the shipped-example and site-sample checks and the API docs build. The release gate on each of Windows x64, Windows ARM64, Linux x64, Linux ARM64 and macOS arm64 runs `verify_platform` at the release commit: all phases listed above on that machine's native architecture (the Windows script refuses to test another architecture; the macOS script refuses a shell under Rosetta).
- **Portable Linux build.** The Linux release is built in an AlmaLinux 8 container with static C++ and TLS libraries ([build_portable_linux.sh](../tools/packaging/build_portable_linux.sh)), then [test_portable_linux.sh](../tools/packaging/test_portable_linux.sh) runs the tarball in clean containers on every image in `runtime_deps.json`: ubuntu 22.04, 24.04 and 26.04, debian 12 and 13, fedora (latest), archlinux (latest), almalinux 8. Two exclusions come from `runtime_deps.json`: archlinux is x64 only, so on ARM64 it is left out of **both** the smoke pass and the native-bindings pass; almalinux 8 is left out of the native-bindings pass only. In each, the smoke test resolves every tool's libraries, compiles and runs a program, makes an HTTPS request to a local TLS server (accepted when trusted, refused when not), runs the first 20 shipped examples, inspects the native libraries' dependencies with `ldd` (step 5: `crypto`, `diags`, `ml` and `onnx` must resolve with nothing outside the tree; for `odbc`, `lame`, `sdl` and `opencv` it lists the system libraries they wait on and fails on a too-old one; none of them is loaded or run in this pass, and only when unixODBC is absent does it also run an ODBC program and check it is refused with a message, not a crash), and runs `obd` without readline. First it unpacks the archive into a fresh tree and holds it to `check_docs_deps.py --portable`, printing the archive's sha256. [portable-linux.yml](../.github/workflows/portable-linux.yml) runs this on pull requests that touch what the release links; a forced-failure build test ([test_build_portable_failure.sh](../tools/packaging/test_build_portable_failure.sh)) shows a failed build leaves the previous good archive alone. The separate `--natives` pass (not the smoke pass) installs the tarball's own dependencies with `install_deps.sh`, runs `ldd -r` on every native library, and runs three binding programs (OpenCV, LAME, ONNX). A `.deb` is built and installed on the Debian and Ubuntu images.
- **Release dry run and the tag-only publish guard.** [release-build.yml](../.github/workflows/release-build.yml) triggers on a `v*.*.*` tag or on dispatch; a dispatch from a branch is a dry run that builds everything and cannot publish. [release-publish.yml](../.github/workflows/release-publish.yml) starts on completion of Release Build and automatically publishes only when the build's head ref matches `^v[0-9]+\.[0-9]+\.[0-9]+$` and it succeeded; any other ref (including `master`, or a pre-release tag such as `-rc1`) is skipped by that automatic path, a guard added after a dispatch from `master` once published a release named `master`. There is a separate, deliberate override: an authorized maintainer can dispatch Release Publish by hand with a `version` and a Release Build `run_id`; that path skips the automatic head-ref and conclusion checks, so publishing a build the automatic path refused is a maintainer decision, not something a branch name can trigger. The dry run must be green at the exact commit before the tag ([release_process.md](release_process.md)).

## 8. Independent review

Code review by the author and the assistants that helped write the change is not independent, so this release adds two outside reads of the release candidate:

- **Cross-review by a second AI reviewer, in rounds.** A different model reviewed read-only checkouts pinned to a stated commit, one slice of files per session, with a fixed prompt (correctness, memory safety, concurrency, resource leaks, undefined behaviour, error paths, behaviour change for existing programs) and a ranked report (crash, wrong result, hang, leak, other). Every finding had to come with a scenario; the author reproduced it, fixed the real ones and sent the reviewer only the fix diff. Round 1 reviewed the already-merged code and the review notes record about 44 real defects, all fixed. Round 2 reviewed the release candidate in eight slices (parser and new syntax, semantic analysis and optimizer, loader and verifier, JIT and interpreter, natives, MCP and agents, JSON/network/provider libraries, tooling and CI) and its fixes, roughly 70 commits, are what round 3 (fix diffs only: did a fix introduce a new bug or miss a sibling case) reviews. Round 3 is pending.
- **Independent tester.** A tester outside the author's team is given the frozen commit, a brief (what to aim at, known limits, safety rules: sandbox only, local servers only, no real keys, report only) and a report format that demands a minimal reproduction per finding. That round is pending.

What the reviews found, from the v2026.11.4 CHANGELOG (which credits "an independent review" in each entry): agent run-control faults (a cancelled `tools/call` that ran anyway, one HTTP client cancelling another's call, a bounded tool running outside its `AgentScope`, scope limits lost when a parent was left first, a leaked worker thread), MCP findings (request ids kept per connection, cancellation races, schema bounds), WebSocket handshake and frame handling, JSON number and escape edge cases, OpenAI and Ollama status handling, a formatter that changed programs it should have preserved, and a gate that could report green without proving its cases ran (which produced the manifest work in section 7). Several of these were then re-reviewed: the CHANGELOG has "five more faults from the review of those fixes" for the agent and MCP fixes. Findings are bugs in code written with automated help; the point of the process is that a different reader disagreed with the author and was reproduced, not that review is complete.

## 9. Results for v2026.11.4

Frozen candidate: `dc6a63375f`. `Counts` are passed / skipped / failed for regression, and each is the same number in the default and `OBJECK_JIT_THRESHOLD=1` pass unless stated. The platform rows are the maintainers' recorded gate results (`rc-results` files); rows that are not in are `pending`.

| Check | Commit | Result | Counts |
|---|---|---|---|
| Windows x64 `verify_platform` | dc6a63375f | PASS | regression 1250 / 16 / 0, default and jit1 |
| Windows x64 loops: `thread_fault_join_many` | dc6a63375f | 0 failures | x100 in each of 3 modes |
| Windows x64 loops: `dtls_close_races` | dc6a63375f | 0 failures | x100 alone and x6 in parallel |
| Windows x64 loops: `socket_readline_bare_cr`, `agent_worker_release_test`, `tls_select_read`, `static_files_test` | dc6a63375f | 0 failures | repeat counts not recorded on this page |
| Windows ARM64 `verify_platform` | | pending | |
| Linux x64 `verify_platform` | | pending | |
| Linux ARM64 `verify_platform` | dc6a63375f | PASS | regression 1252 / 14 / 0, default and jit1 |
| Linux ARM64 loops (18-test set) | dc6a63375f | 0 failures | 30 runs, 3 modes: 54/54 (18 tests x 3 modes) |
| macOS arm64 gate | dc6a63375f | PASS | regression 1250 / 16 / 0, default and jit1 |
| macOS arm64 loops | | pending | |
| Per-push CI Build on master (all legs, tools, libs) | dc6a63375f | success | GitHub Actions run 46125153530 |
| CodeQL on master | dc6a63375f | success | run 46125153485 |
| Secret scan on master | dc6a63375f | success | run 46125153505 |
| Coverity Scan of the frozen commit | dc6a63375f | final scan submitted and analysed; 0 open code defects (all classified or fixed) | 6 new items in the final scan; see Coverity this release (PR #1905 open) |
| Nightly hardening on the candidate | | pending | |
| Release dry run (branch dispatch) | | pending | a dispatch was running when this page was written |
| Codex round 3 (fix diffs) | | pending | |
| Independent tester round | | pending | |

How to read this table:

- It is regenerated from the `rc-results/2026.11.4/*.txt` files and the workflow run records before the tag. A row is filled only from a recorded result at a named commit; a result at another commit does not count.
- The final tagged commit may differ from `dc6a63375f` by test-only or documentation-only commits (this page is one). If it does, the difference will be stated here, and any code change after the freeze restarts review and the affected platform gates.

## 10. Known limits

Stated so that absence is not read as coverage.

- **A crafted `.obe` can reach native code.** 15 of 30,000 mutants in the pinned campaign still crash the VM (section 3). The verifier closes many classes and refuses no valid program in the corpus, but it is not complete; do not run an `.obe` you would not run as an executable.
- **Some tests are deliberately weak or timing-sensitive.** `agent_reaper_idle_test` uses a relaxed assertion (the worker thread's resources must return "near where they were", read from `/proc/self/maps` on Linux and skipped elsewhere, because an exact count is not stable). `static_files_test` has a rare flake on macOS that has not been root-caused. Loopback tests can fail on a machine whose DNS or ad filter intercepts loopback traffic ([windows_loopback_sockets.md](windows_loopback_sockets.md)); such a failure is classified as environment, not accepted silently.
- **Thread-fault tests: stderr is not byte-stable.** Their stdout and exit status are compared; the fault text on stderr contains thread identifiers and ordering that vary, so it is not compared (consistent with the differential runner's rule).
- **A guard for a `Nil` HTTP verb in the HTTP/2 and HTTP/3 clients was verified by reading the code only.** No test in the suite exercises it.
- **No gate baselines are committed.** `tools/cicd/gate_baselines/` does not exist, so the manifest `compare` step (a test that disappeared or changed outcome since the last gate) is inactive; the gate still checks counts against tests named and every skip against the allowlist.
- **ARM64 coverage is a few machines.** Windows ARM64 and Linux ARM64 run on one hosted runner type each in CI, and the release gate on a small number of local machines; macOS has one hosted arm64 runner.
- **The JIT does not compile a method that contains a `try` region** (`TRY_START` is absent from both backends' compile lists, AMD64 and ARM64; [TRY_IN_JIT_DESIGN.md](TRY_IN_JIT_DESIGN.md)). Such methods run interpreted, so JIT-specific bugs in them cannot occur, and JIT correctness for them is not tested.
- **Not measured or not done:** no code-coverage measurement; no second implementation to compare against (every differential test compares configurations of one toolchain); no formal verification of the verifier, collector or JIT; no SBOM or provenance attestation; the program fuzzer covers only a generated language subset (no threads, I/O or exceptions); EMI and TSan runs are by hand; ThreadSanitizer cannot see JIT-compiled code; the soak is 5.5 hours, so a slower leak is not covered; the API-key tests skip in CI, so real cloud services are not tested against.
- **Network behaviour against real servers** (HTTP/2 and HTTP/3, cloud AI APIs) is tested against local fixtures and non-gating network tests only.

## 11. How to reproduce

All commands run from the repository root unless a `cd` is shown. Build a deploy tree first (`core/release/deploy_posix.sh x64|arm64`, `core/release/deploy_macos_arm64.sh`, or `core/release/deploy_windows.cmd x64|arm64` under a Visual Studio prompt), or take one from a CI run's `objeck-<platform>` artifact. Each tool below exists in the frozen tree.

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
python3 tools/cicd/gate_manifest.py lint                 # the skip allowlist agrees with the test sources (a CI tools-job step)

# Differential, fuzzer, EMI
python3 programs/regression/run_differential.py core/release/deploy-x64/bin -j 4 [--rotate]
python3 tools/fuzz/run_fuzz.py --bin core/release/deploy-x64/bin --count 200 --seed 1 -j 6
python3 tools/fuzz/emi.py --bin core/release/deploy-x64/bin --variants 10 --seed 1 -j 8

# Loader: mutation campaign, corpus gate, libFuzzer (clang and libclang-rt needed for the last)
python3 tools/fuzz/adhoc/obe_campaign.py --obr core/release/deploy-x64/bin/obr --seeds <dir of .obe> --out <dir> --count 30000 --seed 2 --modes default,off,jit1 --gdb
python3 tools/fuzz/adhoc/obe_corpus_gate.py . core/release/deploy-x64 <out dir>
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
```

Nightly and the other long workflows by hand (GitHub CLI): `gh workflow run nightly-hardening.yml` (inputs: `ci_run_id`, `seed`, `fuzz_count`, `stress_runs`), `gh workflow run soak.yml -f minutes=330`, `gh workflow run verify-platforms.yml -f version=2026.11.4 -f platforms=all`, and for the dry run `gh workflow run release-build.yml --ref <branch> -f version=2026.11.4` (a branch, never a tag: the automatic publish path takes only a tag).

Advice that applies to all of them: run stress and loops on a quiet machine; record the commit, seed, platform and mode for anything probabilistic (the fuzzers print their seed); compare suite totals, not just whether the run finished; and treat a check you have never seen fail with suspicion until you have fed it a known-bad input.
