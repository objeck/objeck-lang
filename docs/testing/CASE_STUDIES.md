# Case studies from the v2026.11.4 review (release v2026.11.4)

Eight defects, chosen to show different ways a bug is found and different ways a check can fail. Every one was reproduced before it was fixed, and every fix came with a test that fails without it. Each entry names who or what found it, as the commit or pull request records it, and cites its source. The full table of reviewer findings is in the [review ledger](REVIEW_LEDGER.md); the method behind these steps is in the [overview](../TESTING.md#2-method).

"Reviewer" below means OpenAI Codex reading a pinned checkout read-only and offline. "Author agents" means Claude Code with Claude sub-agents; the model that wrote each fix is the one in the commit's `Co-Authored-By` trailer.

## 1. `match i++` incremented in one arm only

- **Found.** Review round 2, slice 2 (compiler semantic analysis and optimizer), finding R2-S2-1. Static reading.
- **What was wrong.** `match i++ { 0 => 10, 1 => 20, other => 30 }` queued the increment while the subject was emitted and left it queued across the dispatch, so it was emitted at the head of the first arm only. With `i = 1` the value was 20 and `i` stayed 1. A `select` statement behaved the same.
- **Reproduced.** By the regression test written first: its checks fail on the old compiler at every `-opt` level, in the interpreter and in the JIT.
- **Fix and test.** The three ways a select is emitted (one label, jump table, compare tree) now emit the subject's queued updates between the subject and the dispatch. `match_subject_postfix.obs`: 30 of its checks fail on the old compiler at `-opt s0` to `s3`. Written by Claude Fable 5.2.
- **A sibling it exposed.** R2-S2-2: labels that share an arm (`0 | 1 => i++`) emitted the arm once per label, and only the first copy carried the update. Test `match_shared_arm.obs`, 20 checks failing before.
- **Source.** Commits `80edf0d2b3` and `5364767650`.

## 2. A nine-deep array literal overran an 8-slot buffer

- **Found.** During the loader and verifier work of round 2 (the slice 3 branch). The commit does not name a reviewer finding, so no model is credited here.
- **What was wrong.** The interpreter and the JIT's helpers pop an array's sizes into `size_t indices[8]` without counting them. `obc` holds `Type->New[...]` to 8 sizes but compiles an array literal of any depth, and a literal nested N deep is an array of N dimensions. At 9 levels the program ran over the buffer and printed its output as if nothing had happened; at 100 levels it stopped with an allocation-size error; at 2,000 levels with an operand-stack error. None named the cause.
- **Reproduced.** By generated programs at 9, 100 and 500 levels.
- **Fix and test.** The load-time verifier counts the dimensions of the five array-creating instructions and refuses the program with the count, the limit and what to do; the interpreter and JIT are untouched. `check_nesting_limit.py` runs 8 levels and refuses 9, 100 and 500; before the fix the 9-level program printed `true`. Written by Claude Fable 5.2.
- **Related.** R2-S1-1: `ParseStaticArray` was the one recursive parser function without a depth check, and 100,000 nested `[` ended `obc` with a segmentation fault. It now reports "Nesting is too deep".
- **Source.** Commits `776b9ddaac` and `cbdb9019db`.

## 3. `a[k++]++` updated the wrong element, and crashed on a jagged array

- **Found.** Review round 3, second pass (frozen candidate `dc6a63375f`), slice B, finding B-1, by Codex. Static reading of the postfix-update lowering.
- **What was wrong.** The element's update, made at the end of the statement, evaluated the subscript a second time, after the other updates had run. With `k` at 0 and `a = [10, 20, 30]`, `v := a[k++]++` returned `a[0]`, incremented `a[1]` and left `a[0]`. The jagged form `rows[i][k++]++` stored an `Int` where a row belongs and exited with status 139. `a[F()] += 5` called `F` twice.
- **Reproduced.** Before anything was changed, on the statement shapes tabulated in the pull request.
- **Fix and test.** The subscripts of a target that is read and written are evaluated once into hidden `Int` locals. Four new tests each fail on the old compiler (two refuse to compile, one crashes with 139, one prints 5 mismatches). `check_element_postfix.py` generates 1,600 statements that nest `e[S]++` and `e[S]--` in one another's subscripts and in `?:`, `&`, `|` and calls, and compares them with a rule written in Python at `-opt s0` to `s3` under the interpreter, the default JIT and `OBJECK_JIT_THRESHOLD=1`; the old compiler fails its first statement. Written by Claude Fable 5.2.
- **Source.** [PR #1910](https://github.com/objeck/objeck-lang/pull/1910) (finding A-1 of the same pull request is `match` used as an ordinary name).

## 4. A gate that passed when everything was skipped

- **Found.** Review round 3, second pass, slice G, finding G-1, by Codex; the same class of defect had been found in the release test plan by an earlier independent review (the POSIX gate once recorded `PASS (counts not found)`).
- **What was wrong.** The gate judge accepted a run with no passing case, and a baseline that was named but missing. A machine on which every test skipped could have produced a green verdict.
- **Reproduced.** First, as the pull request states for each of its four findings; the negative controls are logs that must fail.
- **Fix and test.** `gate_manifest.py judge` fails a run in which no case passed and a named baseline that does not exist; the wrappers pass `--baseline` only when the file exists. Negative controls were added: logs that must fail, for the stated reason. Written by Claude Sonnet 5.5.
- **What it led to.** The wrapper change that implemented this introduced case 5.
- **Source.** [PR #1908](https://github.com/objeck/objeck-lang/pull/1908), commit `6d83d03a3b`; [CHANGELOG.md](../../CHANGELOG.md) (gate integrity entry).

## 5. A bash 3.2 bug that would have failed every macOS gate

- **Found.** Review round 4, slice 4, finding R4-S4-1, by Codex, in the code added by the fix in case 4.
- **What was wrong.** `verify_platform.sh` expanded an empty `base_args` array under `set -u`. Bash 3.2, which is what macOS ships, reports an unbound variable, so a passing regression log got a failed verdict whenever no baseline existed, which is every run at this release. Linux and Windows could not show it.
- **Reproduced.** Under bash 3.2.57 in a container (`bash:3.2`) and, as the pull request records it, by the session running on the Mac. The CI step "Shell scripts parse under macOS bash 3.2" checks that scripts parse; it does not run them, so it could not have caught this.
- **Fix and test.** `${a[@]+"${a[@]}"}` here and in every other possibly-empty array expansion in the gate scripts. New: `test_bash_compat.py` (lint for bare expansions and bash 4-only constructs), `test_bash32_arrays.sh` (to run on a Mac) and `test_verify_wrappers.py` (runs the real judge step of both wrappers, with and without a baseline). With the old line restored the no-baseline tests fail under bash 3.2. Written by Claude Sonnet 5.5.
- **Source.** [PR #1913](https://github.com/objeck/objeck-lang/pull/1913); the line was introduced by commit `6d83d03a3b`.

## 6. A PIE executable accepted as a shared library

- **Found.** Review round 4, slice 4, finding R4-S4-2, by Codex.
- **What was wrong.** The portable-archive gate, which was itself the fix for a native library of the wrong format (G-2), checked the ELF type loosely enough to accept the target's own position-independent executable under a `.so` name, and a header with no program headers.
- **Reproduced.** With real binaries built by `gcc -shared`, `-pie` and `-static-pie`, plus archive controls.
- **Fix and test.** `check_docs_deps.py` now requires a parsing `PT_DYNAMIC` and rejects `DF_1_PIE`. The fixtures are the real binaries above, so the check is shown to fail for the stated reason. A neighbouring finding in the same pull request (R4-S4-3) is that `natives.sh` step 2 filtered `ldd -r` before reading its status, so a failing `ldd` read as success; it has its own negative control in `test_natives_step.py`.
- **Source.** [PR #1913](https://github.com/objeck/objeck-lang/pull/1913).

## 7. A macOS-only agent flake that was a real lost-cancel race

- **Found.** `agent_worker_release_test` failed once on the macOS cloud runner, in its model-call part. A run that should have ended with the sink's error ended another way.
- **Why it was not simply retried.** The commit message records the analysis: it is a product race, not only a test race. Under `SetBoundedModelCalls` the agent loop waits for the worker in 10 ms slices and looked at the cancel token only when a slice ended with the reply still missing. When the reply was already there at the loop's first look (a loop thread held up as long as the call took, or a quick call), a cancel that had come before the reply was never looked at; the reply ended the run as completed. The documented rule is that this route hands back no reply after a cancel or the deadline.
- **How it was reproduced.** Not by waiting for the flake. The new test makes the model answer at once, so the reply is always there before the loop's first look: on the old code 0 of 50 runs ended cancelled, with 50 of 50 after the fix, and 50 of 50 end with a raising sink's error.
- **Fix and test.** `ModelCall` looks at the token once more when the wait ends with a reply and drops the reply when the run was cancelled or its deadline passed. Test `agent_bounded_model_cancel_test`. Written by Claude Sonnet 5.5.
- **Source.** Commit `d9b059a108`. The number of local runs that failed to reproduce the flake before the analysis is not recorded in the repository.

## 8. A test whose assertion could not fail

- **Found.** Review round 4, slice 3, findings R4-S3-5 and R4-S3-6, by Codex, against the tests that came with the round-3 fixes. Asking whether a test fails without its fix is part of the reviewer's fixed prompt.
- **What was wrong.** The reviewer reported that two tests added with the round-3 fixes did not pin what they claimed: `agent_bounded_tool_cancel_test` (the F-1 checkpoint) depended on timing, and the EOF and Close fixtures of the WebSocket tests did not catch a library that drops the last queued message.
- **Reproduced.** The pull request states that each finding was reproduced against the libraries of master first.
- **Fix and test.** The first test now counts only runs whose handler finished inside the first wait slice (timer from `tool_start`) and fails deterministically, 30 of 30, on the library without the checkpoint. The fixtures assert both messages and then the end, and were verified to fail on a library that drops the last queued message. Together with R4-S3-1 to 4 (the fix of F-2 accepted any Pong, could wait forever and kept an unbounded queue) this makes slice 3 the clearest case of a round's fixes needing review themselves. Written by Claude Sonnet 5.5.
- **Source.** [PR #1914](https://github.com/objeck/objeck-lang/pull/1914) (open when this page was written).

## A reviewer's mistake

Round 2 finding R2-S8-3 reported a formatter bug for a number written `1e-3`. It is not valid Objeck: `obc` rejects an exponent without a decimal point, so the formatter's rule (exponent only after `.`) already matches the compiler. Reproduction showed the report was wrong and nothing was changed; the commit that fixed the neighbouring finding R2-S8-2 records the verdict (`94fab795fa`). Reproducing before fixing is what made this safe: a change made on the reviewer's word would have made the formatter disagree with the compiler.
