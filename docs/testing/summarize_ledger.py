#!/usr/bin/env python3
"""Summaries of docs/testing/review_ledger.csv, so the numbers in the prose cannot drift.

    python3 docs/testing/summarize_ledger.py            print the two tables
    python3 docs/testing/summarize_ledger.py --check    fail if the CSV is inconsistent or a page
                                                        carries a stale table
    python3 docs/testing/summarize_ledger.py --write    rewrite the tables in the pages

A page carries a generated table between the lines
    <!-- ledger-summary:status:begin -->  and  <!-- ledger-summary:status:end -->
(or ...:kinds:...). --check compares each such block with what this script prints; --write replaces it.

The pages that carry blocks are listed in PAGES. `fix_pr_state` in the CSV is a snapshot at the commit
named in docs/testing/README.md; this script does not query GitHub.

Consistency rules (--check):
  * every row has all 13 columns and a known status (confirmed, refuted, limit, pending);
  * a confirmed row has a fix_pr and a fix_pr_state of merged or open;
  * a refuted, limit or pending row has a blank fix_pr (a pending row has no fix yet, a limit is not
    fixed, a refuted report changed nothing);
  * finding_id is unique.
"""
import csv
import os
import re
import sys
from collections import Counter, OrderedDict

HERE = os.path.dirname(os.path.abspath(__file__))
CSV_PATH = os.path.join(HERE, "review_ledger.csv")
PAGES = [os.path.join(HERE, "REVIEW_LEDGER.md"), os.path.join(HERE, "..", "TESTING.md")]
# Each page declares the blocks it MUST contain: a deleted marker must fail, not make the block vanish.
REQUIRED_BLOCKS = {"REVIEW_LEDGER.md": ["status", "kinds"], "TESTING.md": ["status"]}
COLUMNS = ["round", "pass", "slice", "finding_id", "source_id", "kind", "status", "area", "reviewer",
           "found_by", "fix_pr", "fix_pr_state", "note"]
STATUSES = ("confirmed", "refuted", "limit", "pending")
KINDS = ["wrong-result", "race", "hang", "leak", "crash", "gate", "test-gap", "docs", "other"]


def load():
    with open(CSV_PATH, encoding="utf8", newline="") as f:
        return list(csv.DictReader(f, restkey="_extra"))


def check_rows(rows):
    errs = []
    seen = set()
    for i, r in enumerate(rows, 2):
        where = "row %d (%s)" % (i, r.get("finding_id"))
        if "_extra" in r or any(r.get(c) is None for c in COLUMNS):
            errs.append(where + ": not 13 columns")
            continue
        if r["finding_id"] in seen:
            errs.append(where + ": duplicate finding_id")
        seen.add(r["finding_id"])
        st = r["status"]
        if st not in STATUSES:
            errs.append(where + ": unknown status %r" % st)
        elif st == "confirmed":
            if not r["fix_pr"]:
                errs.append(where + ": confirmed without a fix_pr")
            if r["fix_pr_state"] not in ("merged", "open"):
                errs.append(where + ": confirmed with fix_pr_state %r" % r["fix_pr_state"])
        elif r["fix_pr"]:
            errs.append(where + ": %s row with a fix_pr" % st)
    return errs


def group(r):
    return (r["round"], r["pass"])


def label(g):
    rnd, ps = g
    return "%s" % rnd if not ps else "%s, pass %s" % (rnd, ps)


def groups(rows):
    return list(OrderedDict((group(r), 1) for r in rows))


def status_table(rows):
    gs = groups(rows)
    out = ["| Round | Rows | Confirmed | Refuted | Documented limit | Pending | Fix merged | Fix open |",
           "|---|---|---|---|---|---|---|---|"]
    tot = Counter()
    for g in gs:
        sub = [r for r in rows if group(r) == g]
        c = Counter(r["status"] for r in sub)
        m = sum(1 for r in sub if r["fix_pr"] and r["fix_pr_state"] == "merged")
        o = sum(1 for r in sub if r["fix_pr"] and r["fix_pr_state"] == "open")
        out.append("| %s | %d | %d | %d | %d | %d | %d | %d |" % (
            label(g), len(sub), c["confirmed"], c["refuted"], c["limit"], c["pending"], m, o))
        tot.update(c)
        tot["rows"] += len(sub)
        tot["m"] += m
        tot["o"] += o
    out.append("| **all** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** | **%d** |" % (
        tot["rows"], tot["confirmed"], tot["refuted"], tot["limit"], tot["pending"], tot["m"], tot["o"]))
    return "\n".join(out)


def kinds_table(rows):
    gs = groups(rows)
    out = ["| Kind of confirmed finding | " + " | ".join(label(g) for g in gs) + " | all |",
           "|---|" + "---|" * (len(gs) + 1)]
    conf = [r for r in rows if r["status"] == "confirmed"]
    for k in KINDS:
        cells = [sum(1 for r in conf if group(r) == g and r["kind"] == k) for g in gs]
        if sum(cells):
            out.append("| %s | %s | %d |" % (k, " | ".join(map(str, cells)), sum(cells)))
    cells = [sum(1 for r in conf if group(r) == g) for g in gs]
    out.append("| **confirmed** | %s | **%d** |" % (" | ".join("**%d**" % c for c in cells), sum(cells)))
    return "\n".join(out)


TABLES = {"status": status_table, "kinds": kinds_table}


def block_re(name):
    return re.compile(r"(<!-- ledger-summary:%s:begin -->\n)(.*?)(\n<!-- ledger-summary:%s:end -->)" % (name, name), re.S)


MARKER_RE = re.compile(r"<!--\s*ledger-summary([^>]*?)-->")
MARKER_OK = re.compile(r":([A-Za-z0-9_-]+):(begin|end)\s*$")


def block_errors(page_name, text):
    """Why the markers of this page do not match what it must carry (REQUIRED_BLOCKS): a missing, malformed,
    unbalanced, duplicate or unknown marker. A page that lost one closing marker used to be skipped silently."""
    errs = []
    want = REQUIRED_BLOCKS.get(page_name, [])
    seen = {}
    for m in MARKER_RE.finditer(text):
        ok = MARKER_OK.match(m.group(1))
        name, kind = (ok.group(1), ok.group(2)) if ok else ("", "")
        if name not in TABLES:
            errs.append("%s: malformed or unknown ledger-summary marker %r" % (page_name, m.group(0)))
            continue
        seen.setdefault(name, []).append((kind, m.start()))
    for name in want:
        marks = seen.get(name, [])
        begins = [p for k, p in marks if k == "begin"]
        ends = [p for k, p in marks if k == "end"]
        if len(begins) != 1 or len(ends) != 1:
            errs.append("%s: the %s block needs exactly one begin and one end marker (found %d begin, %d end)"
                        % (page_name, name, len(begins), len(ends)))
        elif begins[0] > ends[0]:
            errs.append("%s: the %s block ends before it begins" % (page_name, name))
        elif not block_re(name).search(text):
            errs.append("%s: the %s markers are not each on a line of their own around the table" % (page_name, name))
    for name in seen:
        if name not in want:
            errs.append("%s: carries a %s block that REQUIRED_BLOCKS does not declare for it" % (page_name, name))
    return errs


def main(argv):
    rows = load()
    mode = argv[1] if len(argv) > 1 else ""
    if mode not in ("", "--check", "--write"):
        print(__doc__)
        return 2
    if mode == "":
        for n, fn in TABLES.items():
            print(fn(rows) + "\n")
        return 0
    errs = check_rows(rows)
    for page in PAGES:
        text = open(page, encoding="utf8", newline="").read()
        new = text
        structure = block_errors(os.path.basename(page), text)
        errs += structure
        if structure:
            continue
        for n in REQUIRED_BLOCKS.get(os.path.basename(page), []):
            fn = TABLES[n]
            want = fn(rows)
            m = block_re(n).search(new)
            if mode == "--check" and m.group(2) != want:
                errs.append("%s: the %s table is stale (run --write)" % (os.path.relpath(page), n))
            new = new[:m.start(2)] + want + new[m.end(2):]
        if mode == "--write" and new != text:
            open(page, "w", encoding="utf8", newline="").write(new)
            print("rewrote", os.path.relpath(page))
    for e in errs:
        print("FAIL", e)
    if mode == "--check":
        if not errs:
            print("review ledger: %d rows consistent, summaries current" % len(rows))
        return 1 if errs else 0
    return 1 if errs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
