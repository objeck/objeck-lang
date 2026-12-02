#!/usr/bin/env python3
"""Dumps the complete trap mapping, one line per trap, from the sources.

The oracle for the trap-table refactor (docs/ADDING_AN_INTRINSIC.md): run it before
and after a change that moves where a trap is declared and diff the two dumps; they
must be identical. It reads BOTH layouts, so one dump can be compared across the
change:

  * the hand-written layout: the `Traps` enum in core/shared/traps.h, the scanner's
    `ident_map`, the `case`s of Parser::ParseStatement, EmitSystemDirective's cases;
  * the table layout: core/shared/trap_table.h (one OBJK_TRAP entry per trap), the
    hand-written parser/emitter cases that remain for the custom traps.

Columns (tab separated), sorted by wire id:

  id  name  keyword  parser  emit  handler  signature  loader

  keyword    the `_SYSTEM` scanner keyword the name is mapped from ("-" if none)
  parser     the instructions:: name Parser::ParseStatement builds for it ("-" if none)
  emit       what EmitSystemDirective writes: op, operand count, argument words
             (tools/cicd/trap_shapes.py), "-" if the emitter writes none for it
  handler    the VM: the function ProcessTrap's `case` returns, "inline" for a
             case with its body in the switch, "-" for none
  signature  the row of core/shared/trap_signatures.h (rtrn, count, pushes, ...)
  loader     "in" if Loader::Verify's FIRST_TRAP..LAST_TRAP accepts the id

Usage: dump_trap_mapping.py [tree] > dump.tsv
"""

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import trap_shapes  # noqa: E402

FIRST_ID = -4000


def read(tree, rel):
    with open(os.path.join(tree, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def table_entries(tree):
    """The trap table's entries, in order, or None where the tree has no table:
    [(name, keyword, emit, shape)]."""
    path = os.path.join(tree, "core", "shared", "trap_table.h")
    if not os.path.exists(path):
        return None
    text = strip_comments(read(tree, "core/shared/trap_table.h"))
    out = []
    for m in re.finditer(r'^\s*OBJK_TRAP(?:_FIRST)?\(\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*"([^"]*)"\s*\)', text, flags=re.M):
        out.append((m.group(1), m.group(2), m.group(3), m.group(4)))
    return out


def old_enum(tree):
    text = read(tree, "core/shared/traps.h")
    body = text[text.index("enum Traps"):]
    body = strip_comments(body[body.index("{") + 1:body.index("}")])
    out, value = [], FIRST_ID
    for item in body.split(","):
        item = item.strip()
        if not item:
            continue
        if "=" in item:
            name, num = item.split("=")
            value = int(num.strip(), 0)
            item = name.strip()
        out.append((item, value))
        value += 1
    return out


def function_body(text, header_re):
    m = re.search(header_re, text, flags=re.M)
    end = re.search(r"^}", text[m.end():], flags=re.M)
    return text[m.end():m.end() + end.start()]


def scanner_keywords(tree):
    text = strip_comments(read(tree, "core/compiler/scanner.cpp"))
    body = function_body(text, r"^void Scanner::LoadKeywords\(\)\s*\n?\{")
    body = body[body.index("#ifdef _SYSTEM"):]
    return set(n for n, _ in re.findall(r'ident_map\[L"(\w+)"\]\s*=\s*(\w+)\s*;', body))


def parser_cases(tree):
    text = strip_comments(read(tree, "core/compiler/parser.cpp"))
    body = function_body(text, r"^Statement\* Parser::ParseStatement\([^)]*\)\s*\n?\{")
    out = {}
    for m in re.finditer(r"\bcase\s+(\w+)\s*:\s*statement\s*=\s*TreeFactory::Instance\(\)->MakeSystemStatement"
                         r"\([^;]*?instructions::(\w+)\s*\)\s*;\s*NextToken\(\);\s*break;", body, flags=re.S):
        out[m.group(1)] = m.group(2)
    return out


def handlers(tree):
    text = strip_comments(read(tree, "core/vm/common.cpp"))
    body = function_body(text, r"^bool TrapProcessor::ProcessTrap\([^)]*\)\s*\{")
    out = {}
    for m in re.finditer(r"\bcase\s+(\w+)\s*:\s*(return\s+(\w+)\(|\{|[^{}\n]*)", body):
        name = m.group(1)
        if name in out:
            continue
        out[name] = m.group(3) if m.group(3) else "inline"
    return out


def signature_rows(tree):
    out = {}
    for line in read(tree, "core/shared/trap_signatures.h").splitlines():
        m = re.match(r"\s*\{ instructions::(\w+), L\"\w+\", (.*) \},?\s*$", line)
        if m:
            out[m.group(1)] = re.sub(r"\s+", " ", m.group(2))
    return out


def loader_range(tree, ids):
    text = read(tree, "core/vm/loader.cpp")
    first = re.search(r"\bFIRST_TRAP\s*=\s*(?:instructions::)?(\w+)\s*;", text)
    last = re.search(r"\bLAST_TRAP\s*=\s*(?:instructions::)?(\w+)\s*;", text)
    if first and last and first.group(1) in ids and last.group(1) in ids:
        return ids[first.group(1)], ids[last.group(1)]
    # the table layout derives the bounds from the table, so they are the table's
    return None


def main(argv):
    tree = os.path.abspath(argv[1]) if len(argv) > 1 else os.path.normpath(os.path.join(HERE, "..", ".."))
    table = table_entries(tree)
    if table is not None:
        traps = [(n, FIRST_ID + i) for i, (n, _, _, _) in enumerate(table)]
        kw_of = dict((n, k) for n, k, _, _ in table)
        keywords = set(n for n, k in kw_of.items() if k in ("PARSED", "SCANNED"))
    else:
        traps = old_enum(tree)
        keywords = scanner_keywords(tree)
    ids = dict(traps)
    parsed = parser_cases(tree)
    shapes, problems = trap_shapes.shapes()
    if problems:
        sys.stderr.write("trap_shapes problems: %r\n" % problems)
    hand = handlers(tree)
    rows = signature_rows(tree)
    lr = loader_range(tree, ids)
    lo, hi = lr if lr else (traps[0][1], traps[-1][1])
    if table is not None:
        # the parser cases the table generates are not in parser.cpp's text
        parsed = dict(parsed)
        for n, k, _, _ in table:
            if k == "PARSED":
                parsed[n] = n

    for name, tid in sorted(traps, key=lambda t: t[1]):
        sh = shapes.get(name)
        emit = "-" if sh is None else "%s,%d,%s" % (sh["op"], sh["count"], sh["args"])
        print("\t".join([
            str(tid), name,
            name if name in keywords else "-",
            parsed.get(name, "-"),
            emit,
            hand.get(name, "-"),
            rows.get(name, "-"),
            "in" if lo <= tid <= hi else "OUT",
        ]))
    # the ids the compiler writes that are not in Traps (instrs.h), and what the VM does with them
    for name in ("SET_SIGNAL", "RAISE_SIGNAL"):
        sh = shapes.get(name)
        emit = "-" if sh is None else "%s,%d,%s" % (sh["op"], sh["count"], sh["args"])
        print("\t".join(["instr", name, "-", "-", emit, hand.get(name, "-"), rows.get(name, "-"), "-"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
