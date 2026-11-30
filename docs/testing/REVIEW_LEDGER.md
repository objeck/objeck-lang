# Independent review ledger (release v2026.11.4)

This page records what a second AI reviewer, OpenAI Codex, found when it read Objeck's release candidate in numbered rounds, and what happened to each report. It is built from the review briefs, the v2026.11.4 [CHANGELOG](../../CHANGELOG.md), pull request bodies and commit messages, and every confirmed row of [review_ledger.csv](review_ledger.csv) cites the pull request that carries its fix. A `fix_pr` is blank by design for a refuted report (nothing changed), a documented limit (nothing fixed) and a `pending` row (reported, not yet reproduced or fixed). The status counts below are generated from the CSV by [summarize_ledger.py](summarize_ledger.py), so they cannot drift from it. Where the repository does not record a number, the cell says so; nothing here is estimated. The overview is [How Objeck is tested](../TESTING.md#5-independent-review-ledger); the stories behind eight of the rows are in [CASE_STUDIES.md](CASE_STUDIES.md).

## How a round runs

1. The controller (Claude Code, the coordinator) pins a commit and writes a brief: a fixed prompt, a table of slices (a slice is a set of files with a focus), and a list of known and accepted limits the reviewer must not report.
2. The reviewer (Codex) gets a read-only checkout of the pinned commit, no network, no API keys, and one slice per session. For each finding it must give `file:line`, a concrete failing scenario or input, a severity (crash, wrong result, hang, leak, other), a confidence, and a minimal fix. A finding without a scenario is labelled a lead.
3. The controller does not trust a report. A Claude sub-agent reproduces each one (a program, a generated case, a sanitizer build, or a test shim) before any change. A report that cannot be reproduced is not fixed; a reproduced one gets a regression test that fails on the old code, and then a fix.
4. Codex is then sent only the fix diff and asked three questions: is the fix complete in sibling paths, did it add a regression, and does its test fail without it. That is the next round.
5. A fix after a freeze changes the release candidate, so the platform gates for the affected areas run again.

The fixed prompts are in the briefs for each round (`codex_round1` to `codex_round4`, untracked working files); the prompt text of every round has the same shape.

## The rounds

| Round | Pinned commit | What was reviewed | Slices | Reported (with an ID) | Confirmed by reproduction | Refuted | Accepted as a documented limit | Fixed (merged PRs) | Source of the numbers |
|---|---|---|---|---|---|---|---|---|---|
| 1 | `15a6fe58e1` | the stable code merged since v2026.11.3: launcher and loader, JIT, parser, MCP, agents, provider libraries, natives | 7 | about 44 (the round-2 brief's figure); not itemised by ID | all of those, per the brief; 24 are counted explicitly in commit messages and the CHANGELOG | not recorded | not recorded | all, per the brief | [round 1 notes](#round-1) |
| 2 | `c4cfb088ab` | the release candidate: new syntax, compiler analysis, verifier, JIT, natives, MCP and agents, libraries, CI | 8 | 58 IDs seen (R2-S1-1 to R2-S8-8) | 57 | 1 (R2-S8-3) | 0 recorded | 57; 70 commits carry an `R2-S` ID | `review_ledger.csv`, commits `94fab795fa` and the batch pull requests #1888 to #1891 |
| 3, first pass | not recorded in the repository | the round-2 fixes, one slice (A to G) per area | 7 | 47 IDs have a fix commit (R3-A-1 to R3-G-9); R3-C-2 and R3-C-3 have none and their outcome is not recorded | 47 | not recorded | not recorded | 47; 50 commits carry an `R3-` ID | `review_ledger.csv`, pull requests #1893, #1894, #1896, #1898, #1901 |
| 3, second pass | `dc6a63375f` | the same fixes as they stood at the first frozen candidate | 7 (A to G; the 11 findings come from slices A, B, D, E, F and G) | 11 (A-1, B-1, D-1, D-2, E-1, E-2, E-3, F-1, F-2, G-1, G-2) | 11 | 0 | 1 (E-1) | 10, all merged (A-1, B-1 in #1910; F-1, F-2, G-1, G-2 in #1908; D-1, D-2, E-2, E-3 in #1912) | PR bodies #1908, #1910, #1912 |
| 4 | `cf80c37b2e` for the second look; the first look of slices 3 and 4 was against the merged round-3 fixes | the round-3 fixes | 4 | 35 (first look: 6 in slice 3, 8 in slice 4; later: 4 in slice 1, 4 in slice 2, 6 in slice 3, 7 in slice 4) | 35 | 0 | 0 | 35 merged (#1913, #1914, #1919 to #1924) | PR bodies #1913, #1914; the 21 later findings are described in the CSV |
| 5, third look | `f17ef0098c` | the round-4 fixes: VM Select and line ends (slice 2), libraries (slice 3), tooling and docs (slice 4); slice 1 is not in the ledger | 3 | 14 (5 in slice 2, 3 in slice 3, 6 in slice 4) | 14 | 0 | 0 | 14 merged (#1927 to #1930) | the CSV and the PR bodies #1927 to #1930 |
| 6 | `7b4e2db006` | the unary-minus change (#1941) and the flag test of #1939 | not recorded | 5 | 3 | 1 (R6-3) | 1 (R6-2) | 3 merged (#1942, #1944) | PR bodies #1942, #1944 |
| Final fix review | `82c1d5bd33` | the fixes of rounds 4 and 5 and the compiler lookahead of #1923 | not recorded | 9 (FINAL-1 to FINAL-9) | 7 | 0 | 2 (FINAL-5, FINAL-7) | 7 merged (#1933, #1935, #1936, #1937) | PR bodies #1933, #1935, #1936, #1937 |

**Status of every row of the CSV** (generated; the round and pass labels are the CSV's: round 4 pass 1 is the first look at slices 3 and 4 plus the first reports of slices 1 and 2, pass 2 is the later second look at slices 3 and 4; round 5 pass 3 is the third look, pinned at `f17ef0098c`; rounds 6 and final have no pass):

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

Reading the table:

- **Round 3 has two rows.** The repository's commit messages label two separate sets of findings as round 3: forty-odd findings with IDs from `R3-A-1` to `R3-G-9`, fixed on 27 November, and eleven findings with IDs `A-1` to `G-2`, fixed on 28 November (the pull request for the latter calls it "the third independent review, second round"). The briefs describe round 3 as the review of the round-2 fixes and name `dc6a63375f` as its pin. The two sets reuse the same IDs, so `review_ledger.csv` prefixes them `R3.1-` and `R3.2-`. Which commit the first pass pinned is not recorded in the repository.
- **"Confirmed" means the author reproduced it.** It does not mean it was severe. The kind of each defect (the `kind` column) is assigned from the fix's commit text, not from the reviewer's ranking.
- **The count of refutations is a lower bound on false positives, not an estimate of them.** A report that was dismissed with no commit leaves nothing in the history. Only R2-S8-3 is recorded as refuted. The CSV has no row for a report that left no trace.
- **Round 1 has no per-finding IDs.** The sources that count them are: commit `a4fc2910d4` (3 findings, slice 1), the CHANGELOG entries for slice 3 (4 findings), slice 4 (9 findings, commit `7921516f23`) and slice 6 (8 findings). Slice 5 (AgentScope and run control) is one CHANGELOG entry whose findings are not counted, and slices 2 and 7 are not counted either. The sum of what is counted, 24, is therefore below the 44 of the brief, and the brief is the only source for 44.
- **Status of the pull requests is a snapshot.** At the first writing, #1912, #1913 and #1914 were open. At the pin `cf80c37b2e` their merge commits (`2cd0d92d60`, `493ce35da1`, `4d53414808`) are all ancestors of it, as are #1915 (`466066cfa7`) and #1916 (`f8bb32a183`) (checked with `git merge-base --is-ancestor`). #1917 (nlp lazy tables) was open and #1918 (a test stopwatch) merged after the pin. The CSV's `fix_pr_state` column was refreshed after the final fix review: every merged pull request named in it is merged on `master`, and no row is `pending`.

## Round 1

Pinned at `15a6fe58e154685843a3533ec56d4172f2529f01`. Slices: (1) loader, launcher and the verifier's stack walk; (2) JIT bounds-fault stubs and the interpreter (ARM64 flagged for scrutiny); (3) compiler front end for `@tool`, `@resource` and `@prompt`; (4) the MCP library; (5) agents and `AgentScope`; (6) OpenAI, Ollama, `llm_util` and telemetry; (7) the native readers and the signal dispatcher. Fixes landed through [PR #1884](https://github.com/objeck/objeck-lang/pull/1884), which combined about 40 branches into one verified tree.

## Round 2

Pinned at `c4cfb088ab63220f41d5bfe4469dce72cba9cbb4`, reading the diff from round 1's pin. Eight slices, highest risk first: new syntax in the parser; semantic analysis and the optimizer; the loader and verifier; the JIT and interpreter; natives; MCP and agents; JSON, network and provider libraries; tooling and CI. The 58 findings by slice:

| Slice | Area | IDs | Refuted |
|---|---|---|---|
| S1 | parser and new syntax | 8 | 0 |
| S2 | semantic analysis and optimizer | 9 | 0 |
| S3 | loader and verifier | 5 | 0 |
| S4 | JIT and interpreter | 5 | 0 |
| S5 | natives | 7 | 0 |
| S6 | MCP and agents | 7 | 0 |
| S7 | JSON, network, provider libraries | 9 | 0 |
| S8 | tooling, CI, packaging | 8 | 1 |

One finding, R2-S6-2 (a sessionless HTTP MCP server cannot tell whose call a cancellation names), ended as a design decision by the maintainer, recorded in commits `c0c57a94be` and `1e96fe4c06`: a sessionless server no longer guesses.

## Round 3

First pass: 47 findings with fixes (A parser 6, B compiler middle 10, C image format 3 of 5 IDs, D JIT and interpreter 5, E natives 6, F libraries 8, G tooling 9). Second pass at `dc6a63375f`: 11 findings.

The second pass, as reproduced:

| Finding | Reproduced | Outcome |
|---|---|---|
| A-1 `match` or `prompt` used as a name before the next statement | yes, at every `-opt` level | fixed, [#1910](https://github.com/objeck/objeck-lang/pull/1910) |
| B-1 `a[k++]++` updates the wrong element; jagged form crashes | yes (exit 139 on jagged) | fixed, #1910 |
| D-1 a `Thread` restarted without `Join` keeps the earlier thread | yes: 598 more mappings over 300 restarts on Linux x64; 6,016 handles after 6,000 restarts on Windows | fixed in [#1912](https://github.com/objeck/objeck-lang/pull/1912); a thread never joined and never restarted stays a documented limit |
| D-2 two interpreters store one call site's refused mark at once | yes, by a ThreadSanitizer build | fixed in #1912, suppression narrowed |
| E-1 a plain-socket read paused before `recv` reads a new connection that reused the closed descriptor | only with a test shim that holds the reader 800 ms | documented limit (a fix would touch every plain-socket operation) |
| E-2 Windows `Pipe->ReadLine` returns everything one write held | yes | fixed in #1912 |
| E-3 a line ending in a bare CR waits for another byte | yes (a POSIX pipe waits for good) | fixed in #1912 for pipes, TCP and TLS |
| F-1 a bounded tool that cancelled the run was reported ok | yes | fixed, [#1908](https://github.com/objeck/objeck-lang/pull/1908) |
| F-2 `PingSocket` dropped a message that came before the Pong | yes | fixed, #1908 |
| G-1 gate judge accepted a run with zero passes and a missing named baseline | yes | fixed, #1908 |
| G-2 portable gate accepted a native library that was not a shared ELF for the target | yes | fixed, #1908 |

## Round 4

Reviews only the round-3 fixes, in four slices (parser and compiler; VM threads, call-site marks and line reads; libraries; tooling and docs). First look: slice 3 (against #1908) 6 findings, merged as [#1914](https://github.com/objeck/objeck-lang/pull/1914); slice 4 8 findings, R4-S4-1 to 4 in code, gates and tests and R4-S4-5 to 8 corrections to this documentation, merged as [#1913](https://github.com/objeck/objeck-lang/pull/1913). Later reports: slice 1 (4 findings), slice 2 (4), and a second look at slice 3 (6) and slice 4 (7), 21 in all. They are in the CSV as `pending`, each with the reviewer's severity, confidence and a one-line description; none is reproduced or fixed yet as far as the file knows, and the two documentation findings of slice 4 are addressed in #1919. Reproduction may refute some of them, as it did R2-S8-3.

## What kinds of defects were found

Counted from `review_ledger.csv`, classified by the author from each fix's commit text. "gate" means a check or script that could pass without proving what it claimed; "test-gap" a test that did not pin what it claimed; "docs" a statement in the documentation that did not match the repository.

<!-- ledger-summary:kinds:begin -->
| Kind of confirmed finding | 2 | 3, pass 1 | 3, pass 2 | 4, pass 1 | 4, pass 2 | 5, pass 3 | 6 | final | all |
|---|---|---|---|---|---|---|---|---|---|
| wrong-result | 35 | 23 | 5 | 8 | 5 | 6 | 1 | 4 | 87 |
| race | 5 | 7 | 1 | 0 | 0 | 0 | 0 | 0 | 13 |
| hang | 3 | 2 | 1 | 2 | 1 | 2 | 0 | 1 | 12 |
| leak | 2 | 3 | 1 | 2 | 0 | 0 | 0 | 0 | 8 |
| crash | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 |
| gate | 5 | 11 | 2 | 3 | 0 | 0 | 0 | 1 | 22 |
| test-gap | 0 | 0 | 0 | 3 | 5 | 5 | 1 | 1 | 15 |
| docs | 0 | 0 | 0 | 4 | 2 | 1 | 1 | 0 | 8 |
| other | 5 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 6 |
| **confirmed** | **57** | **47** | **10** | **22** | **13** | **14** | **3** | **7** | **173** |
<!-- ledger-summary:kinds:end -->

The table counts confirmed rows only; a pending row would not be classified as a finding until reproduced (none is pending now).

Three observations, each with the caveat that the slices differ between rounds and the numbers are small:

- **Most reports are wrong results, not crashes.** Wrong results (compiler lowering, a library returning the wrong answer, a valid program refused) are the largest kind in the table, and crashes the smallest. Crashes were found largely by other means (fuzzers, sanitizers, the platform gates); see [MECHANISMS.md](MECHANISMS.md).
- **The reviewer's attention moved from the product to the checks.** Gates, test-gaps and documentation are a small share of round 2 and most of the first look of round 4 (see the table). This is what the round-3 and round-4 prompts asked for (a check that can only pass is a finding), so it shows what was looked at as much as what was there.
- **Fixes need review too.** The round-4 findings against #1908 include four defects in the code that pull request added (R4-S3-1 to 4: any Pong accepted, no timeout, an unbounded queue, a sibling path of F-1), and the bash 3.2 failure (R4-S4-1) was introduced by the fix for G-1, in commit `6d83d03a3b`. A fix is another change, and its author has the same blind spot as the original.

## What the ledger does not say

- It does not say how many defects the reviewer missed. There is no measured recall; see [open questions](../TESTING.md#9-open-research-questions).
- It does not say whether a different model, or the same model, would have found the same items. The Claude author agents and Codex may share failure modes through training data and conventions.
- It does not compare the cost of a confirmed finding. Tokens, wall-clock time and maintainer time are not tracked per finding, so no cost figure is given.
- Reviewer severity and confidence are stored only in the `note` of the later round-4 and round-5 rows; the `kind` column is the author's classification, not the reviewer's ranking.
- A report that was dismissed without a commit is absent.
