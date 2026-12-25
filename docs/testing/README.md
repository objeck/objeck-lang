# docs/testing

Detail pages behind [How Objeck is tested](../TESTING.md), the release view of Objeck's testing.

| File | What it holds |
|---|---|
| [MECHANISMS.md](MECHANISMS.md) | every kind of check: positive, negative, differential, concurrency and soak, static analysis, gate integrity |
| [TEST_PLAN.md](TEST_PLAN.md) | the release test plan: rules, platform gates, extra modes, pass criteria, negative controls and the evidence kept |
| [PLATFORMS.md](PLATFORMS.md) | the five release targets, what a cloud leg and a release gate each run, the portable Linux archive, the release dry run |
| [REVIEW_LEDGER.md](REVIEW_LEDGER.md) | the independent cross-review rounds, with counts and sources |
| [CASE_STUDIES.md](CASE_STUDIES.md) | eight defects followed from report to regression test |
| [review_ledger.csv](review_ledger.csv) | one row per itemised reviewer finding; the data behind the ledger tables |
| [AI_LIVE_TESTS.md](AI_LIVE_TESTS.md) | the numbered checks of the AI libraries against the real providers, run by hand (they need keys and cost money) |

## review_ledger.csv

One row per finding that has an identifier in the repository's commit messages or pull request bodies, plus the later round-4 reports (slice 1, slice 2 and a second look at slices 3 and 4: 21 rows), which were reported at the pin `cf80c37b2e` by a static read (the reviewer's severity and confidence are in the `note` column) and have since been reproduced and fixed (#1919 to #1924). It also has the round-5 findings of slice 2, the round-6 findings and the final fix review; at the writing of this page no row is `pending`. Round 1 is not in the file: its findings were not itemised by identifier (see [REVIEW_LEDGER.md](REVIEW_LEDGER.md#the-rounds)). A finding that left no trace in the history, such as a report dismissed without a commit, is not in the file either, so the `refuted` count is a lower bound.

| Column | Meaning |
|---|---|
| `round` | review round: 2, 3, 4 or 5 |
| `pass` | for round 5: 3, the third look (pinned at `f17ef0098c`). For round 4: 1 for the first look (slices 3 and 4 against the merged round-3 fixes, and the first reports of slices 1 and 2), 2 for the later second look at slices 3 and 4. For round 3: 1 for the first set of findings (identifiers `R3-A-1` to `R3-G-9`), 2 for the second set, made at the frozen candidate `dc6a63375f` (identifiers `A-1` to `G-2`). The two sets reuse identifiers; the file prefixes them `R3.1-` and `R3.2-` |
| `slice` | the slice of files the reviewer was given: `S1` to `S8` in round 2, `A` to `G` in round 3, `1` to `4` in round 4 |
| `finding_id` | unique key in this file: `R2-S<slice>-<n>`, `R3.1-<slice>-<n>`, `R3.2-<id>`, `R4-S<slice>-<n>` |
| `source_id` | the identifier as it appears in commit messages and pull requests |
| `kind` | the author's classification when the file was built, from the fix's commit text: `crash`, `wrong-result` (including a valid program refused), `hang`, `leak`, `race`, `gate` (a check that could pass vacuously or accept the wrong thing), `test-gap`, `docs`, `other`. It is not the reviewer's own severity ranking, which is not stored in the repository |
| `status` | `confirmed` (reproduced by the author), `refuted` (reproduction showed the report was wrong), `limit` (reproduced and accepted as a documented limit) or `pending` |
| `area` | the part of the product or tooling the slice covers |
| `reviewer` | the reviewer: OpenAI Codex for every row |
| `found_by` | how it was found and how it was confirmed |
| `fix_pr` | the pull request or requests (separated by `;`) that carry the fix. Blank by design for a `refuted`, `limit` or `pending` row: a refuted report changed nothing, a limit is not fixed, and a pending row has been reported but not yet reproduced or fixed |
| `fix_pr_state` | `merged` or `open`, as of the commit `f17ef0098c` (the merge commits of every pull request named were checked as its ancestors with `git merge-base --is-ancestor`); a snapshot, refreshed by hand |
| `note` | what was reported, where the repository records something specific |

How the file was built: the identifiers come from `git log v2026.11.3..origin/master --no-merges` subjects (`R2-S*`, `R3-*`), mapped to the pull request whose merge brought each commit in; the second pass of round 3 and round 4 come from the bodies of pull requests #1908, #1910, #1912, #1913 and #1914; the refuted report from the body of commit `94fab795fa`. The `kind` column is a judgement and may be revised. The four documentation findings R4-S4-5 to 8 are described in one list in the body of #1913; which of its six items belongs to which ID follows that list's order and is an inference, so treat the split as approximate. The file is edited by hand: refresh `fix_pr_state` when a fix pull request merges, add rows when a round reports, then run `summarize_ledger.py --write`.

The status and kind tables in [REVIEW_LEDGER.md](REVIEW_LEDGER.md) and [TESTING.md](../TESTING.md) are generated from this file by `summarize_ledger.py` (`python3 docs/testing/summarize_ledger.py` prints them, `--write` refreshes the pages, `--check` fails on an inconsistent row or a stale table; it is one of the `local_ci.py` checks). After editing the CSV run `--write`.

Two counts for a quick check:

```bash
python3 -c "import csv,collections as c;r=list(csv.DictReader(open('docs/testing/review_ledger.csv')));print(c.Counter((x['round'],x['pass'],x['status']) for x in r))"
```
