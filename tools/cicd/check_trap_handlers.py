#!/usr/bin/env python3
"""Every trap the compiler can emit has a handler in the VM, and every intrinsic
the scanner knows is parsed and lowered.

WHY THIS EXISTS
---------------
An intrinsic (a bare keyword such as GC_TEST_ADDRESS in core/compiler/lib_src/*.obs)
is declared once, as an entry of the trap table, and handled once, as a `case` in the
VM. Between them the table is expanded by the enum, the scanner, the parser, the code
generator and the loader (docs/ADDING_AN_INTRINSIC.md); what is still written by hand,
and what nothing connected, is checked here:

  core/shared/trap_table.h        one OBJK_TRAP entry per trap; the position is the wire id
  core/shared/traps.h             the `Traps` enum and the loader's id range, from the table
  core/compiler/scanner.{h,cpp}   the keywords' tokens and ident_map entries, from the table
  core/compiler/parser.cpp        the `case`s of Parser::ParseStatement, from the table
  core/compiler/intermediate.cpp  EmitSystemDirective: the table's shapes, and the hand-written
                                  cases of the traps the table marks CUSTOM
  core/vm/common.cpp              a `case` in TrapProcessor::ProcessTrap, by hand
  core/vm/loader.cpp              FIRST_TRAP / LAST_TRAP, from the table

Forget the handler and the failure is late and quiet: it compiles and links; the VM
reaches the end of the switch, returns false, and the program dies with a stack unwind
(dispatch.cpp, Handle_TRAP) the first time the trap runs. Before the table, forgetting
any of the five other places was just as quiet; and for years Parser::ParseSystemStatement,
a 1,900 line duplicate of the live parsing that had no caller, collected edits that changed
nothing (deleted in the change that added this check; docs/ADDING_AN_INTRINSIC.md).

WHAT IT CHECKS
--------------
0. The table is well formed: every entry parses; kw, emit and shape are legal and agree
   (a shape only for TRAP/RTRN; a keyword for every TRAP/RTRN/CUSTOM entry); no name twice;
   and the ids are append-only: tools/cicd/trap_ids_pinned.txt lists the names the last
   release shipped, in order, and the table must begin with them (an inserted, reordered
   or deleted entry renumbers every trap after it and breaks every compiled .obl).
   `--pin` rewrites that file after a release.
1. Each trap of the table has a `case NAME:` in ProcessTrap, unless it is in
   NOT_VM_TRAPS below with a written reason. The allowlist cannot rot:
     * an entry that has gained a handler, or is no longer in the table, fails;
     * a "dead" entry (never emitted) fails once anything else mentions it;
     * a "pseudo-op" entry (rewritten by the compiler) fails if the code
       generator emits it as an operand, which is precisely a trap the VM rejects.
2. Each trap keyword is parsed and lowered: the parser's generated case builds the SystemStatement
   for the SAME name (the macro is checked), a CUSTOM trap has its hand-written case in
   EmitSystemDirective, and a trap with a shape has none (a leftover hand-written case would win
   over the table). SCANNED keywords (no parser case) need a reason in NOT_PARSED_INTRINSICS. The
   few keywords still written by hand (S2I, CPY_BYTE_ARY, ...) are checked as they always were:
   an ident_map entry, a parser case that builds the same name, and an emitter case.
3. Each id EmitSystemDirective writes ahead of a TRAP has a `case` in ProcessTrap. A few traps
   (SET_SIGNAL, RAISE_SIGNAL, ...) take their id from instrs.h rather than from `Traps`; they are
   fine so long as the VM handles them.
4. The loader's verification pass (core/vm/loader.cpp) accepts every trap id a program can
   carry: FIRST_TRAP and LAST_TRAP come from the table's bounds (traps.h), and IsTrapId has a
   `case` for each id EmitSystemDirective writes that is not in `Traps`.

Usage: check_trap_handlers.py          (from anywhere in the tree)
       check_trap_handlers.py --test   (negative controls)
       check_trap_handlers.py --pin    (after a release: pin the table's current order)
"""

import os
import re
import sys

TABLE_H = "core/shared/trap_table.h"
TRAPS_H = "core/shared/traps.h"
SCANNER_H = "core/compiler/scanner.h"
SCANNER_CPP = "core/compiler/scanner.cpp"
PARSER_CPP = "core/compiler/parser.cpp"
EMITTER_CPP = "core/compiler/intermediate.cpp"
VM_CPP = "core/vm/common.cpp"
LOADER_CPP = "core/vm/loader.cpp"
PINNED = "tools/cicd/trap_ids_pinned.txt"

KEYWORDS = ("PARSED", "SCANNED", "HIDDEN")
EMITS = ("TRAP", "RTRN", "CUSTOM", "NONE")

# Enumerators of `Traps` the VM does not implement, and why. "dead" means nothing
# emits or handles it; "pseudo-op" means the compiler rewrites it before the VM sees
# it. Neither can simply be deleted: the id is the entry's position, so removing an
# entry renumbers every trap after it and breaks every compiled .obl.
NOT_VM_TRAPS = {
    "LOAD_CLS_BY_NAME": (
        "dead",
        "no parser, emitter or VM reference since the enumerator was added; kept so "
        "later ordinals do not shift"),
    "FILE_LOGGER_DIR": (
        "dead",
        "no parser, emitter or VM reference; kept so later ordinals do not shift"),
    "LOAD_INST_UID": (
        "pseudo-op",
        "the keyword behind Base->GetInstanceID(); EmitSystemDirective lowers it to "
        "LOAD_INST_MEM + INST_STABLE_ID, so the VM only ever sees INST_STABLE_ID"),
}


# Intrinsics the scanner, emitter and VM know but the parser cannot build (kw SCANNED in the
# table), and why. The keyword lexes, and then ParseStatement has no case for it, so a program
# that writes it gets a parse error: unreachable, not a run-time failure.
NOT_PARSED_INTRINSICS = {
    "SOCK_TCP_SSL_SRV_CERT": (
        "scanner token, EmitSystemDirective shape and TrapProcessor::SockTcpSslCertSrv exist, but "
        "neither parser copy ever had the case and no lib_src method uses it; the server "
        "certificate is not reachable from Objeck. Make it PARSED in the table together with a "
        "lib_src method, or delete the three other sites"),
}


def repo_root():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.abspath(os.path.join(here, "..", ".."))


def read(root, rel):
    with open(os.path.join(root, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def function_body(text, header_re):
    """Text of the function whose definition line matches header_re, up to the first
    closing brace in column 0 (this tree's functions are all written that way)."""
    m = re.search(header_re, text, flags=re.M)
    if not m:
        return None
    end = re.search(r"^}", text[m.end():], flags=re.M)
    return text[m.end():m.end() + end.start()] if end else text[m.end():]


ENTRY = re.compile(r'^[ \t]*(OBJK_TRAP(?:_FIRST)?)\(\s*(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*,\s*"([^"]*)"\s*\)[ \t]*$', flags=re.M)


def table_entries(text):
    """[(name, kw, emit, shape)] in order, plus the problems with the lines that look like entries
    but do not parse."""
    code = strip_comments(text)
    entries = [(m.group(2), m.group(3), m.group(4), m.group(5)) for m in ENTRY.finditer(code)]
    stray = [l for l in code.splitlines()
             if re.match(r"\s*OBJK_TRAP", l) and not ENTRY.match(l) and not l.lstrip().startswith("#")]
    first = [m.group(1) for m in ENTRY.finditer(code)]
    return entries, stray, first


def case_labels(body):
    return set(re.findall(r"\bcase\s+(?:instructions::)?(\w+)\s*:", body))


def hand_keywords(scanner_text):
    """The intrinsics still written by hand: ident_map entries between `#ifdef _SYSTEM` and `#endif` in
    Scanner::LoadKeywords."""
    body = function_body(scanner_text, r"^void Scanner::LoadKeywords\(\)\s*\n?\{")
    if body is None or "#ifdef _SYSTEM" not in body:
        return None
    body = body[body.index("#ifdef _SYSTEM"):]
    return re.findall(r'ident_map\[L"(\w+)"\]\s*=\s*(\w+)\s*;', strip_comments(body))


def pinned_names(text):
    return [l.strip() for l in text.splitlines() if l.strip() and not l.lstrip().startswith("#")]


def analyze(sources):
    """sources: dict of the files' text. Returns (problems, stats)."""
    problems = []

    entries, stray, firsts = table_entries(sources[TABLE_H])
    vm_body = function_body(sources[VM_CPP], r"^bool TrapProcessor::ProcessTrap\([^)]*\)\s*\{")
    parse_body = function_body(sources[PARSER_CPP], r"^Statement\* Parser::ParseStatement\([^)]*\)\s*\n?\{")
    emit_body = function_body(sources[EMITTER_CPP], r"^void IntermediateEmitter::EmitSystemDirective\([^)]*\)\s*\n?\{")
    keywords = hand_keywords(sources[SCANNER_CPP])
    loader_ids = function_body(sources[LOADER_CPP], r"^static bool IsTrapId\([^)]*\)\s*\n?\{")
    for what, value in (("the OBJK_TRAP entries in " + TABLE_H, entries),
                        ("TrapProcessor::ProcessTrap in " + VM_CPP, vm_body),
                        ("Parser::ParseStatement in " + PARSER_CPP, parse_body),
                        ("EmitSystemDirective in " + EMITTER_CPP, emit_body),
                        ("the _SYSTEM keywords in " + SCANNER_CPP, keywords),
                        ("IsTrapId in " + LOADER_CPP, loader_ids)):
        if not value:
            problems.append("could not find %s: the check's patterns no longer match "
                            "the source, so it would pass vacuously" % what)
    if problems:
        return problems, {}

    # 0. the table is well formed, and append-only
    names = [e[0] for e in entries]
    for l in stray:
        problems.append("%s: a line that looks like a trap entry does not parse "
                        "(OBJK_TRAP(NAME, KW, EMIT, \"shape\")): %s" % (TABLE_H, l.strip()))
    if firsts[:1] != ["OBJK_TRAP_FIRST"] or firsts.count("OBJK_TRAP_FIRST") != 1:
        problems.append("%s: exactly the first entry must be OBJK_TRAP_FIRST (it takes the id -4000 in traps.h)" % TABLE_H)
    seen = set()
    for name, kw, emit, shape in entries:
        if name in seen:
            problems.append("%s: %s is declared twice" % (TABLE_H, name))
        seen.add(name)
        if kw not in KEYWORDS:
            problems.append("%s: %s has kw %s, which is none of %s" % (TABLE_H, name, kw, "/".join(KEYWORDS)))
        if emit not in EMITS:
            problems.append("%s: %s has emit %s, which is none of %s" % (TABLE_H, name, emit, "/".join(EMITS)))
        if not re.fullmatch(r"[Sif0]*", shape):
            problems.append("%s: %s has shape %r; the words are S, i, f and 0" % (TABLE_H, name, shape))
        if shape and emit not in ("TRAP", "RTRN"):
            problems.append("%s: %s has a shape and emit %s; only TRAP and RTRN take one" % (TABLE_H, name, emit))
        if emit in ("TRAP", "RTRN", "CUSTOM") and kw == "HIDDEN":
            problems.append("%s: %s is emit %s but kw HIDDEN: nothing can write the keyword that reaches "
                            "that code" % (TABLE_H, name, emit))
        if kw in ("PARSED", "SCANNED") and emit == "NONE":
            problems.append("%s: %s is a keyword (kw %s) with emit NONE: it parses and then emits nothing"
                            % (TABLE_H, name, kw))
    if entries and entries[0][0] == "":
        problems.append("%s: empty first entry" % TABLE_H)
    pinned = pinned_names(sources[PINNED])
    if not pinned:
        problems.append("%s is empty: the append-only check would pass vacuously" % PINNED)
    for k, name in enumerate(pinned):
        if k >= len(names) or names[k] != name:
            problems.append("trap id %d was %s when %s was written and is %s now: an entry was inserted, "
                            "reordered or deleted, which renumbers every trap after it and breaks every "
                            "compiled .obl and .obe. Append new traps at the END of %s"
                            % (-4000 + k, name, PINNED, names[k] if k < len(names) else "missing", TABLE_H))
            break

    handled = case_labels(vm_body)
    emit_cases = case_labels(emit_body)
    parse_labels = case_labels(parse_body)
    parse_cases = {}
    for m in re.finditer(r"\bcase\s+(\w+)\s*:\s*statement\s*=\s*TreeFactory::Instance\(\)->MakeSystemStatement"
                         r"\([^;]*?instructions::(\w+)\s*\)\s*;", parse_body, flags=re.S):
        parse_cases[m.group(1)] = m.group(2)

    # the compiler's other mentions of a trap: every id EmitSystemDirective writes ahead of a TRAP
    emitted = set()
    for m in re.finditer(r"MakeIntLitInstruction\([^;]*?instructions::(\w+)\s*\)", emit_body, flags=re.S):
        emitted.add(m.group(1))
    shaped = set(n for n, _, e, _ in entries if e in ("TRAP", "RTRN"))
    emitted |= shaped
    outside_compiler = None  # (kept for symmetry with older versions)

    # the generated sites are intact: each consumer of the table still expands it the way this
    # check assumes (a hand edit that broke one would pass every other check)
    scanner_h = sources[SCANNER_H]
    if not re.search(r"#define OBJK_TOKEN_PARSED\(name\) name,", scanner_h) or \
       not re.search(r"#define OBJK_TOKEN_SCANNED\(name\) name,", scanner_h) or \
       not re.search(r'#define OBJK_TRAP\(name, kw, emit, shape\) OBJK_TOKEN_##kw\(name\)\s*\n#include "\.\./shared/trap_table\.h"', scanner_h):
        problems.append("%s no longer expands the trap table into the scanner's tokens (PARSED and SCANNED "
                        "entries must each add the token NAME)" % SCANNER_H)
    scanner_cpp = sources[SCANNER_CPP]
    for kw in ("PARSED", "SCANNED"):
        if not re.search(r'#define OBJK_KEYWORD_%s\(name\) ident_map\[OBJK_WIDE\(#name\)\] = name;' % kw, scanner_cpp):
            problems.append("%s no longer maps every %s trap's name to its token (OBJK_KEYWORD_%s)" % (SCANNER_CPP, kw, kw))
    if not re.search(r'#define OBJK_TRAP\(name, kw, emit, shape\) OBJK_KEYWORD_##kw\(name\)\s*\n#include "\.\./shared/trap_table\.h"', scanner_cpp):
        problems.append("%s no longer expands the trap table into ident_map" % SCANNER_CPP)
    pm = re.search(r"#define OBJK_CASE_PARSED\(name\)\s*\\\s*\n\s*case name:\s*\\\s*\n\s*statement = TreeFactory::Instance\(\)->"
                   r"MakeSystemStatement\([^;]*?instructions::name\);\s*\\\s*\n\s*NextToken\(\);\s*\\\s*\n\s*break;",
                   sources[PARSER_CPP])
    if not pm or not re.search(r'#define OBJK_TRAP\(name, kw, emit, shape\) OBJK_CASE_##kw\(name\)\s*\n#include "\.\./shared/trap_table\.h"',
                               sources[PARSER_CPP]):
        problems.append("%s: the generated parser case must be `case name:` building the SystemStatement for "
                        "`instructions::name` (the same name), and be expanded from the table" % PARSER_CPP)
    if not re.search(r"#define OBJK_EMIT_TRAP\(name, shape\) \{ instructions::name, shape, false \},", sources[EMITTER_CPP]) or \
       not re.search(r"#define OBJK_EMIT_RTRN\(name, shape\) \{ instructions::name, shape, true \},", sources[EMITTER_CPP]) or \
       not re.search(r'#define OBJK_TRAP\(name, kw, emit, shape\) OBJK_EMIT_##emit\(name, shape\)\s*\n#include "\.\./shared/trap_table\.h"',
                     sources[EMITTER_CPP]):
        problems.append("%s: EmitSystemDirective's generic trap code must be built from the table's TRAP and RTRN "
                        "entries, ids as instructions::name" % EMITTER_CPP)
    traps_h = strip_comments(sources[TRAPS_H])
    if not re.search(r"#define OBJK_TRAP_FIRST\(name, kw, emit, shape\) name = -4000,", traps_h) or \
       not re.search(r'#define OBJK_TRAP\(name, kw, emit, shape\) name,\s*\n#include "trap_table\.h"', traps_h):
        problems.append("%s: the Traps enum must be the table's entries, the first = -4000" % TRAPS_H)
    if not re.search(r"TRAPS_LAST_ID\s*=\s*TRAPS_FIRST_ID\s*\+\s*TRAPS_COUNT\s*-\s*1", traps_h) or \
       not re.search(r"TRAPS_FIRST_ID\s*=\s*LOAD_CLS_INST_ID", traps_h) or \
       not re.search(r"TRAPS_COUNT\s*=\s*0\s*\n#define OBJK_TRAP\(name, kw, emit, shape\) \+ 1\s*\n#include \"trap_table\.h\"", traps_h):
        problems.append("%s: TRAPS_FIRST_ID/TRAPS_LAST_ID must be the table's bounds (the loader's range)" % TRAPS_H)
    loader = strip_comments(sources[LOADER_CPP])
    if not re.search(r"\bFIRST_TRAP\s*=\s*instructions::TRAPS_FIRST_ID\s*;", loader) or \
       not re.search(r"\bLAST_TRAP\s*=\s*instructions::TRAPS_LAST_ID\s*;", loader):
        problems.append("FIRST_TRAP and LAST_TRAP in %s must be instructions::TRAPS_FIRST_ID and TRAPS_LAST_ID: "
                        "otherwise the loader refuses every program that uses a trap after the one it names" % LOADER_CPP)

    # 1. every trap has a handler or a written reason
    trap_set = set(names)
    for name in names:
        if name in NOT_VM_TRAPS:
            continue
        if name not in handled:
            problems.append("trap %s has no `case %s:` in TrapProcessor::ProcessTrap (%s): a program "
                            "that reaches it dies at run time. Add the handler, or list it in "
                            "NOT_VM_TRAPS with the reason it needs none" % (name, name, VM_CPP))
    for name, (kind, why) in sorted(NOT_VM_TRAPS.items()):
        if name not in trap_set:
            problems.append("NOT_VM_TRAPS lists %s, which is not in the trap table: remove the entry" % name)
            continue
        if name in handled:
            problems.append("NOT_VM_TRAPS lists %s but ProcessTrap handles it: remove the entry" % name)
        if name in emitted:
            problems.append("%s is on NOT_VM_TRAPS yet EmitSystemDirective emits it as a trap id: the "
                            "VM rejects it at run time" % name)
        if kind == "dead":
            others = [k for k in sources if k not in (TABLE_H, TRAPS_H, PINNED)
                      and re.search(r"\b%s\b" % name, strip_comments(sources[k]))]
            if others:
                problems.append("%s is listed as dead but %s mentions it: give it a handler or change "
                                "its entry" % (name, ", ".join(others)))
        elif kind != "pseudo-op":
            problems.append("NOT_VM_TRAPS entry %s has unknown kind %r" % (name, kind))
        if not why.strip():
            problems.append("NOT_VM_TRAPS entry %s has no reason" % name)

    # 2. every intrinsic is parsed and lowered
    # 2a. the table's keywords
    for name, kw, emit, shape in entries:
        if kw == "PARSED" and name in NOT_PARSED_INTRINSICS:
            problems.append("NOT_PARSED_INTRINSICS lists %s but the table has it PARSED: remove the entry" % name)
        if kw == "SCANNED" and name not in NOT_PARSED_INTRINSICS:
            problems.append("intrinsic %s is SCANNED in the table (no parser case) and has no reason in "
                            "NOT_PARSED_INTRINSICS: make it PARSED, or write why it cannot be" % name)
        if kw != "HIDDEN" and name in parse_labels:
            problems.append("intrinsic %s has a hand-written `case %s:` in ParseStatement as well as its table entry: "
                            "delete the hand-written one" % (name, name))
        if emit == "CUSTOM" and name not in emit_cases:
            problems.append("intrinsic %s is CUSTOM in the table but has no `case` in "
                            "IntermediateEmitter::EmitSystemDirective (%s): it parses and then emits nothing"
                            % (name, EMITTER_CPP))
        if emit in ("TRAP", "RTRN") and name in emit_cases:
            problems.append("intrinsic %s has a shape in the table and a hand-written `case` in EmitSystemDirective: "
                            "the case wins and the shape is ignored; delete one, or mark it CUSTOM" % name)
    # 2b. the keywords still written by hand
    for name, token in keywords:
        if name != token:
            problems.append("scanner maps %r to the token %s: keep the two names identical so the "
                            "other sites can be found by grep" % (name, token))
        if name in trap_set:
            problems.append("scanner.cpp maps %s by hand as well as through the trap table: delete the hand-written "
                            "ident_map entry" % name)
            continue
        if name not in parse_labels:
            problems.append("intrinsic %s (scanner.cpp ident_map) has no `case %s:` in Parser::ParseStatement"
                            % (name, name))
        elif name not in parse_cases:
            problems.append("intrinsic %s: its `case %s:` in ParseStatement does not build a SystemStatement "
                            "the usual way (statement = ...MakeSystemStatement(... instructions::%s))"
                            % (name, name, name))
        elif parse_cases[name] != name:
            problems.append("intrinsic %s: ParseStatement builds the SystemStatement for instructions::%s "
                            "(a pasted case that kept its neighbour's name)" % (name, parse_cases[name]))
        if name not in emit_cases:
            problems.append("intrinsic %s has no `case` in IntermediateEmitter::EmitSystemDirective (%s): "
                            "it parses and then emits nothing" % (name, EMITTER_CPP))

    # 3. every id the emitter writes ahead of a TRAP is one the VM handles. (Some come from instrs.h,
    # not Traps; what matters is the case label, so this is the check on what the compiler can emit.)
    for name in sorted(emitted - handled):
        problems.append("EmitSystemDirective writes instructions::%s as a trap id, but ProcessTrap has no "
                        "`case %s:` for it: the VM rejects it at run time" % (name, name))

    # 4. the loader's verification pass accepts every trap id (bounds: checked above)
    for name in sorted(emitted - trap_set - case_labels(loader_ids)):
        problems.append("EmitSystemDirective writes instructions::%s as a trap id, but IsTrapId in %s has no "
                        "`case instructions::%s:`: the loader refuses every program that uses it"
                        % (name, LOADER_CPP, name))

    known = set(n for n, k, _, _ in entries if k != "HIDDEN") | set(n for n, _ in keywords)
    for name, why in sorted(NOT_PARSED_INTRINSICS.items()):
        if name not in known:
            problems.append("NOT_PARSED_INTRINSICS lists %s, which is not a _SYSTEM keyword: remove the entry"
                            % name)
        if not why.strip():
            problems.append("NOT_PARSED_INTRINSICS entry %s has no reason" % name)

    stats = {"traps": len(names), "handled": len(trap_set & handled), "allowlisted": len(NOT_VM_TRAPS),
             "intrinsics": len(known), "shaped": len(shaped)}
    return problems, stats


def load(root):
    out = {k: read(root, k) for k in (TABLE_H, TRAPS_H, SCANNER_H, SCANNER_CPP, PARSER_CPP, EMITTER_CPP, VM_CPP,
                                       LOADER_CPP, PINNED)}
    return out


def report(problems, stats):
    if problems:
        print("%d problem(s):" % len(problems))
        for p in problems:
            print("  " + p)
        return 1
    print("%(traps)d traps: %(handled)d handled by ProcessTrap, %(allowlisted)d allowlisted with a reason; "
          "%(intrinsics)d intrinsics scanned, parsed and lowered (%(shaped)d from a table shape; some "
          "allowlisted with a reason)" % stats)
    return 0


def self_test(root):
    """Negative controls: each mutation of the real sources must be reported, or the
    check's patterns have stopped seeing the thing they guard."""
    base = load(root)
    problems, stats = analyze(base)
    if problems:
        print("self-test: the unmodified tree must pass first:")
        for p in problems:
            print("  " + p)
        return 1

    def mutate(key, old, new, count=1):
        out = dict(base)
        if old not in out[key]:
            raise SystemExit("self-test: %r not found in %s; update the control" % (old, key))
        out[key] = out[key].replace(old, new, count)
        return out

    def mutate_all(*edits):
        out = dict(base)
        for key, old, new in edits:
            if old not in out[key]:
                raise SystemExit("self-test: %r not found in %s; update the control" % (old, key))
            out[key] = out[key].replace(old, new, 1)
        return out

    last = 'OBJK_TRAP(STRING_COMPARE, PARSED, RTRN, "Si")\n'
    controls = [
        ("a trap with its VM case removed",
         mutate(VM_CPP, "  case GC_TEST_ADDRESS: {", "  case NO_SUCH_TRAP_FOR_TEST: {"),
         "GC_TEST_ADDRESS has no `case"),
        ("a new trap nobody handles",
         mutate(TABLE_H, last, last + 'OBJK_TRAP(A_NEW_TRAP_FOR_TEST, HIDDEN, NONE, "")\n'),
         "A_NEW_TRAP_FOR_TEST has no `case"),
        ("a new keyword whose handler is missing",
         mutate(TABLE_H, last, last + 'OBJK_TRAP(A_NEW_TRAP_FOR_TEST, PARSED, RTRN, "Si")\n'),
         "A_NEW_TRAP_FOR_TEST has no `case"),
        ("a keyword the parser cannot build and nobody explained",
         mutate(TABLE_H, 'OBJK_TRAP(GC_TEST_ADDRESS, PARSED,', 'OBJK_TRAP(GC_TEST_ADDRESS, SCANNED,'),
         "intrinsic GC_TEST_ADDRESS is SCANNED in the table"),
        ("a stale NOT_PARSED_INTRINSICS entry (the table gave it a parser case)",
         mutate(TABLE_H, 'OBJK_TRAP(SOCK_TCP_SSL_SRV_CERT, SCANNED,', 'OBJK_TRAP(SOCK_TCP_SSL_SRV_CERT, PARSED,'),
         "NOT_PARSED_INTRINSICS lists SOCK_TCP_SSL_SRV_CERT but the table has it PARSED"),
        ("a parser macro that builds another trap's statement",
         mutate(PARSER_CPP, "instructions::name);", "instructions::THREAD_IS_ALIVE);"),
         "the generated parser case must be"),
        ("a parser that no longer expands the table",
         mutate(PARSER_CPP, "OBJK_CASE_##kw(name)", "OBJK_CASE_HIDDEN(name)"),
         "the generated parser case must be"),
        ("a scanner that no longer expands the table",
         mutate(SCANNER_CPP, "OBJK_KEYWORD_##kw(name)", "OBJK_KEYWORD_HIDDEN(name)"),
         "no longer expands the trap table into ident_map"),
        ("a scanner that stopped mapping the PARSED names",
         mutate(SCANNER_CPP, "#define OBJK_KEYWORD_PARSED(name) ident_map[OBJK_WIDE(#name)] = name;",
                "#define OBJK_KEYWORD_PARSED(name) ident_map[OBJK_WIDE(#name)] = THREAD_IS_ALIVE;"),
         "no longer maps every PARSED trap"),
        ("scanner tokens that no longer come from the table",
         mutate(SCANNER_H, "#define OBJK_TOKEN_PARSED(name) name,", "#define OBJK_TOKEN_PARSED(name)"),
         "no longer expands the trap table into the scanner's tokens"),
        ("an emitter that stopped writing the table's shapes",
         mutate(EMITTER_CPP, "OBJK_EMIT_##emit(name, shape)", "OBJK_EMIT_NONE(name, shape)"),
         "generic trap code must be built from the table"),
        ("a CUSTOM trap with no emitter case",
         mutate(EMITTER_CPP, "  case instructions::HTTP2_REQUEST:", "  case instructions::NO_SUCH_FOR_TEST:"),
         "intrinsic HTTP2_REQUEST is CUSTOM in the table but has no `case`"),
        ("a shaped trap that also has a hand-written emitter case",
         mutate(EMITTER_CPP, "  case instructions::HTTP2_REQUEST:", "  case instructions::GC_TEST_ADDRESS:\n  case instructions::HTTP2_REQUEST:"),
         "intrinsic GC_TEST_ADDRESS has a shape in the table and a hand-written `case`"),
        ("a keyword with a hand-written parser case beside its table entry",
         mutate(PARSER_CPP, "    case SET_SIGNAL:\n", "    case GC_TEST_ADDRESS:\n    case SET_SIGNAL:\n"),
         "intrinsic GC_TEST_ADDRESS has a hand-written `case GC_TEST_ADDRESS:` in ParseStatement"),
        ("a hand-written keyword with no parser case",
         mutate(PARSER_CPP, "    case SET_SIGNAL:\n", "    case NO_SUCH_TOKEN_FOR_TEST:\n"),
         "intrinsic SET_SIGNAL (scanner.cpp ident_map) has no"),
        ("a hand-written keyword whose parser case builds its neighbour's statement",
         mutate(PARSER_CPP, "instructions::SET_SIGNAL);", "instructions::THREAD_IS_ALIVE);"),
         "builds the SystemStatement for instructions::THREAD_IS_ALIVE"),
        ("a hand-written keyword with no emitter case",
         mutate(EMITTER_CPP, "  case SET_SIGNAL:", "  case NO_SUCH_FOR_TEST:"),
         "intrinsic SET_SIGNAL has no `case` in IntermediateEmitter::EmitSystemDirective"),
        ("a hand-written ident_map entry for a table trap",
         mutate(SCANNER_CPP, '  ident_map[L"SET_SIGNAL"] = SET_SIGNAL;', '  ident_map[L"SET_SIGNAL"] = SET_SIGNAL;\n  ident_map[L"GC_TEST_ADDRESS"] = GC_TEST_ADDRESS;'),
         "scanner.cpp maps GC_TEST_ADDRESS by hand as well"),
        ("a stale allowlist entry (the trap gained a handler)",
         mutate(VM_CPP, "  case GC_TEST_ADDRESS: {", "  case GC_TEST_ADDRESS: case FILE_LOGGER_DIR: {"),
         "NOT_VM_TRAPS lists FILE_LOGGER_DIR but ProcessTrap handles it"),
        ("a 'dead' trap that something started to use",
         mutate(PARSER_CPP, "    case SET_SIGNAL:\n", "    case SET_SIGNAL:\n      (void)LOAD_CLS_BY_NAME;\n"),
         "LOAD_CLS_BY_NAME is listed as dead"),
        ("an allowlisted trap the code generator emits",
         mutate(EMITTER_CPP, "instructions::INST_STABLE_ID))", "instructions::LOAD_INST_UID))"),
         "LOAD_INST_UID is on NOT_VM_TRAPS yet EmitSystemDirective emits it"),
        ("an id the emitter writes that the VM does not handle",
         mutate(EMITTER_CPP, "instructions::INST_STABLE_ID))", "instructions::LOAD_ARY_SIZE))"),
         "writes instructions::LOAD_ARY_SIZE as a trap id"),
        ("a loader whose LAST_TRAP is not the table's last id",
         mutate(LOADER_CPP, "instructions::TRAPS_LAST_ID;", "instructions::STRING_COMPARE;"),
         "FIRST_TRAP and LAST_TRAP in core/vm/loader.cpp must be"),
        ("a Traps enum that is not the table",
         mutate(TRAPS_H, "#define OBJK_TRAP(name, kw, emit, shape) name,", "#define OBJK_TRAP(name, kw, emit, shape)"),
         "the Traps enum must be the table's entries"),
        ("bounds that are not the table's count",
         mutate(TRAPS_H, "TRAPS_FIRST_ID + TRAPS_COUNT - 1", "TRAPS_FIRST_ID + TRAPS_COUNT"),
         "TRAPS_FIRST_ID/TRAPS_LAST_ID must be the table's bounds"),
        ("an instruction id written as a trap id that the loader does not accept",
         mutate(LOADER_CPP, "  case instructions::RAISE_SIGNAL:\n", ""),
         "IsTrapId in core/vm/loader.cpp has no `case instructions::RAISE_SIGNAL:`"),
        ("a trap inserted in the middle of the table (every later id shifts)",
         mutate(TABLE_H, 'OBJK_TRAP(GMT_TIME,', 'OBJK_TRAP(A_NEW_TRAP_FOR_TEST, HIDDEN, NONE, "")\nOBJK_TRAP(GMT_TIME,'),
         "an entry was inserted, reordered or deleted"),
        ("a trap deleted from the table",
         mutate(TABLE_H, 'OBJK_TRAP(FILE_LOGGER_DIR, HIDDEN, NONE, "")\n', ""),
         "an entry was inserted, reordered or deleted"),
        ("two traps swapped",
         mutate_all((TABLE_H, 'OBJK_TRAP(GMT_TIME,', 'OBJK_TRAP(SWAP_FOR_TEST,'),
                    (TABLE_H, 'OBJK_TRAP(SYS_TIME,', 'OBJK_TRAP(GMT_TIME,'),
                    (TABLE_H, 'OBJK_TRAP(SWAP_FOR_TEST,', 'OBJK_TRAP(SYS_TIME,')),
         "an entry was inserted, reordered or deleted"),
        ("an empty pin file",
         dict(base, **{PINNED: "# nothing pinned\n"}),
         "the append-only check would pass vacuously"),
        ("a trap declared twice",
         mutate(TABLE_H, last, last + 'OBJK_TRAP(STRING_EQUALS, HIDDEN, NONE, "")\n'),
         "STRING_EQUALS is declared twice"),
        ("an entry the macro cannot read",
         mutate(TABLE_H, last, last + 'OBJK_TRAP(BROKEN_FOR_TEST PARSED, RTRN, "")\n'),
         "does not parse"),
        ("a shape with an unknown word",
         mutate(TABLE_H, 'OBJK_TRAP(GC_TEST_ADDRESS, PARSED, RTRN, "i")', 'OBJK_TRAP(GC_TEST_ADDRESS, PARSED, RTRN, "iX")'),
         "has shape 'iX'"),
        ("a shape on a CUSTOM trap",
         mutate(TABLE_H, 'OBJK_TRAP(HTTP2_REQUEST, PARSED, CUSTOM, "")', 'OBJK_TRAP(HTTP2_REQUEST, PARSED, CUSTOM, "Si")'),
         "only TRAP and RTRN take one"),
        ("a keyword that emits nothing",
         mutate(TABLE_H, 'OBJK_TRAP(HTTP2_REQUEST, PARSED, CUSTOM, "")', 'OBJK_TRAP(HTTP2_REQUEST, PARSED, NONE, "")'),
         "parses and then emits nothing"),
        ("an unknown column value",
         mutate(TABLE_H, 'OBJK_TRAP(GC_TEST_ADDRESS, PARSED,', 'OBJK_TRAP(GC_TEST_ADDRESS, PARSD,'),
         "GC_TEST_ADDRESS has kw PARSD"),
        ("patterns that no longer match the source",
         mutate(VM_CPP, "TrapProcessor::ProcessTrap(", "TrapProcessor::ProcessTrapRenamed("),
         "could not find TrapProcessor::ProcessTrap"),
    ]
    failed = 0
    for label, sources, expect in controls:
        found, _ = analyze(sources)
        if any(expect in p for p in found):
            print("ok   caught: " + label)
        else:
            failed += 1
            print("FAIL not caught: %s (expected %r; got %r)" % (label, expect, found))
    if failed:
        return 1
    print("self-test: all %d negative controls caught" % len(controls))
    return 0


def pin(root):
    entries, _, _ = table_entries(read(root, TABLE_H))
    with open(os.path.join(root, PINNED), "w", encoding="utf-8", newline="\n") as f:
        f.write(PINNED_HEADER)
        for name, _, _, _ in entries:
            f.write(name + "\n")
    print("pinned %d traps in %s" % (len(entries), PINNED))
    return 0


PINNED_HEADER = """# The trap table's names in id order (the first is -4000, each next is one more), as of the last
# release. tools/cicd/check_trap_handlers.py fails when core/shared/trap_table.h does not begin
# with exactly these: an inserted, reordered or deleted entry renumbers every trap after it and
# breaks every compiled .obl and .obe. Traps added since are appended there and need no entry
# here; after a release run `python3 tools/cicd/check_trap_handlers.py --pin` to pin them too.
"""


def main(argv):
    root = repo_root()
    if "--test" in argv:
        return self_test(root)
    if "--pin" in argv:
        return pin(root)
    problems, stats = analyze(load(root))
    return report(problems, stats)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
