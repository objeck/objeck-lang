#!/usr/bin/env python3
"""Generate the Unicode tables API.LocalModels needs, into
core/compiler/lib_src/local_models_unicode.obs.

The tokenizer tables must agree with Hugging Face's `tokenizers`, whose Unicode versions
are not Python's: its regex engine knows a newer Unicode than Python 3.12's unicodedata,
and its NFC an older one. So `tokenizers` is the oracle here:

  letters, numbers  the characters \\p{L} and \\p{N} match in tokenizers' regex
  alphabetic        the characters \\p{Alphabetic} matches in it
  ccc               a mark's canonical combining class (unicodedata's), for the marks
                    tokenizers' NFC actually reorders; 0 for the ones it does not know
  decompositions    the full canonical decomposition of every character tokenizers'
                    NFD decomposes (Hangul syllables are computed in code)
  compositions      the pairs tokenizers' NFC composes (Hangul is computed in code)

The chat template filters upper, lower and capitalize must agree with Python, which is
what Jinja runs on, so the case tables come from Python's str methods.

After writing, the script runs the same normalization algorithm the Objeck code runs,
over its own tables, against tokenizers on every code point and on random sequences, and
fails if they differ.

usage: python -I tools/local_models/gen_unicode_tables.py          rewrite the file
       python -I tools/local_models/gen_unicode_tables.py --check  fail if it would change
"""
import os
import random
import sys
import unicodedata as ud

import tokenizers
from tokenizers import Regex, normalizers, pre_tokenizers

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TARGET = os.path.join(ROOT, "core", "compiler", "lib_src", "local_models_unicode.obs")
CODE_POINTS = [c for c in range(0x110000) if not 0xD800 <= c <= 0xDFFF]
HANGUL = range(0xAC00, 0xD7A4)

NFC = normalizers.NFC()
NFD = normalizers.NFD()


def regex_class(pattern):
    """The code points a one-character pattern matches, as tokenizers' regex sees them."""
    text = "".join(map(chr, CODE_POINTS))
    pieces = pre_tokenizers.Split(Regex(pattern), behavior="removed").pre_tokenize_str(text)
    kept = set()
    for piece, _ in pieces:
        kept.update(map(ord, piece))
    return set(CODE_POINTS) - kept


def ranges(members):
    out = []
    for cp in sorted(members):
        if out and out[-1][1] == cp - 1:
            out[-1][1] = cp
        else:
            out.append([cp, cp])
    return out


def known_ccc():
    """ccc of every mark tokenizers' NFC reorders."""
    out = {}
    for cp in CODE_POINTS:
        ccc = ud.combining(chr(cp))
        if ccc == 0 or ud.decomposition(chr(cp)):
            continue
        # a mark of a lower class that follows is moved before this one; digits compose
        # with nothing
        if ccc > 1:
            text = "1" + chr(cp) + "\u0334"
            if NFD.normalize_str(text) == "1\u0334" + chr(cp):
                out[cp] = ccc
        else:
            text = "1\u0301" + chr(cp)
            if NFD.normalize_str(text) == "1" + chr(cp) + "\u0301":
                out[cp] = ccc
    return out


def decompositions():
    out = {}
    for cp in CODE_POINTS:
        if cp in HANGUL:
            continue
        ch = chr(cp)
        full = NFD.normalize_str(ch)
        if full != ch:
            out[cp] = [ord(c) for c in full]
    return out


def compositions():
    out = {}
    for cp in CODE_POINTS:
        if cp in HANGUL:
            continue
        parts = ud.decomposition(chr(cp)).split()
        if len(parts) != 2 or parts[0].startswith("<"):
            continue
        first, second = int(parts[0], 16), int(parts[1], 16)
        if NFC.normalize_str(chr(first) + chr(second)) == chr(cp):
            out[(first, second)] = cp
    return out


def case_tables():
    upper, lower, title = {}, {}, {}
    cased, ignorable = set(), set()
    for cp in CODE_POINTS:
        ch = chr(cp)
        u, lo, t = ch.upper(), ch.lower(), ch.title()
        if u != ch:
            upper[cp] = [ord(c) for c in u]
        if lo != ch:
            lower[cp] = [ord(c) for c in lo]
        if t != u:
            title[cp] = [ord(c) for c in t]
        # Python's final sigma rule: a capital sigma is final when a cased character is
        # before it and none is after it, case-ignorable characters skipped. The two
        # probes tell the two properties apart, as str.lower() itself applies them.
        after_cased = ("A" + ch + "\u03a3").lower()[-1] == "\u03c2"
        alone = (ch + "\u03a3").lower()[-1] == "\u03c2"
        if alone:
            cased.add(cp)
        elif after_cased:
            ignorable.add(cp)
    return upper, lower, title, cased, ignorable


# ---------------------------------------------------------------------------------------
# the algorithm the Objeck code runs, over the tables, to check the tables against
# ---------------------------------------------------------------------------------------
def nfc(text, ccc, decomp, comp):
    points = []
    for ch in text:
        cp = ord(ch)
        if cp in HANGUL:
            s = cp - 0xAC00
            points.append(0x1100 + s // 588)
            points.append(0x1161 + (s % 588) // 28)
            if s % 28:
                points.append(0x11A7 + s % 28)
        elif cp in decomp:
            points.extend(decomp[cp])
        else:
            points.append(cp)
    # canonical ordering
    for i in range(1, len(points)):
        k = ccc.get(points[i], 0)
        if k:
            j = i
            while j > 0 and ccc.get(points[j - 1], 0) > k:
                points[j - 1], points[j] = points[j], points[j - 1]
                j -= 1
    # canonical composition
    out = []
    starter = -1
    last = 0
    for cp in points:
        k = ccc.get(cp, 0)
        if starter >= 0:
            adjacent = starter == len(out) - 1
            if adjacent or (last != 0 and last < k):
                a = out[starter]
                made = None
                if 0x1100 <= a < 0x1113 and 0x1161 <= cp < 0x1176:
                    made = 0xAC00 + (a - 0x1100) * 588 + (cp - 0x1161) * 28
                elif a in HANGUL and (a - 0xAC00) % 28 == 0 and 0x11A7 < cp < 0x11C3:
                    made = a + cp - 0x11A7
                else:
                    made = comp.get((a, cp))
                if made is not None:
                    out[starter] = made
                    continue
        if k == 0:
            starter = len(out)
        last = k
        out.append(cp)
    return "".join(map(chr, out))


def verify(ccc, decomp, comp):
    bad = []
    for cp in CODE_POINTS:
        for text in (chr(cp), "a" + chr(cp) + "\u0301\u0316", NFD.normalize_str(chr(cp))):
            if nfc(text, ccc, decomp, comp) != NFC.normalize_str(text):
                bad.append(hex(cp))
                break
    rng = random.Random(1)
    pool = sorted(set(ccc)) + [c for pair in comp for c in pair] + list(range(0x41, 0x7B)) + \
        list(range(0x1100, 0x1113)) + list(range(0x1161, 0x1176)) + list(range(0x11A8, 0x11C3)) + \
        sorted(decomp)[:600] + [0xAC00, 0xAC01]
    for _ in range(200000):
        text = "".join(chr(rng.choice(pool)) for _ in range(rng.randint(2, 7)))
        if nfc(text, ccc, decomp, comp) != NFC.normalize_str(text):
            bad.append(ascii(text))
    return bad


# ---------------------------------------------------------------------------------------
# writing
# ---------------------------------------------------------------------------------------
def array(name, values, out):
    out.append("\t\tfunction : %s() ~ Int[] {" % name)
    out.append("\t\t\treturn [")
    for i in range(0, len(values), 12):
        row = ", ".join("0x%X" % v for v in values[i:i + 12])
        out.append("\t\t\t\t" + row + ("," if i + 12 < len(values) else ""))
    out.append("\t\t\t];")
    out.append("\t\t}")
    out.append("")


def flat(pairs):
    return [v for pair in pairs for v in pair]


def mapped(table):
    """keys, offsets (one more than keys) and values of a code point to code points map"""
    keys, offsets, values = [], [0], []
    for key in sorted(table):
        keys.append(key)
        values.extend(table[key])
        offsets.append(len(values))
    return keys, offsets, values


def generate():
    letters = regex_class(r"\p{L}")
    numbers = regex_class(r"\p{N}")
    alphabetic = regex_class(r"\p{Alphabetic}")
    ccc = known_ccc()
    decomp = decompositions()
    comp = compositions()
    bad = verify(ccc, decomp, comp)
    if bad:
        raise SystemExit("the tables do not reproduce tokenizers' NFC: %d cases, first %s" % (len(bad), bad[:10]))
    upper, lower, title, cased, ignorable = case_tables()

    out = [
        "#~~",
        "# Copyright (c) 2026 Randy Hollines",
        "# Unicode tables for the tokenizers and chat templates of API.LocalModels.",
        "#",
        "# Generated by tools/local_models/gen_unicode_tables.py from tokenizers %s (letters," % tokenizers.__version__,
        "# numbers, alphabetic, NFC) and Python's Unicode %s (case). Do not edit." % ud.unidata_version,
        "~~#",
        "",
        "bundle API.LocalModels {",
        "\t# tables only; the code that reads them is in local_models_tokenizer.obs",
        "\tclass : private : UnicodeData {",
        "\t\t# [start, end] pairs: \\p{L} and \\p{N}",
    ]
    array("Letters", flat(ranges(letters)), out)
    array("Numbers", flat(ranges(numbers)), out)
    out.append("\t\t# [start, end] pairs: \\p{Alphabetic}")
    array("Alphabetic", flat(ranges(alphabetic)), out)
    out.append("\t\t# [start, end, class] triples: the canonical combining classes that are not 0")
    triples = []
    for cp in sorted(ccc):
        if triples and triples[-1][1] == cp - 1 and triples[-1][2] == ccc[cp]:
            triples[-1][1] = cp
        else:
            triples.append([cp, cp, ccc[cp]])
    array("Classes", flat(triples), out)
    for prefix, table in (("Decomposition", decomp), ("Upper", upper), ("Lower", lower), ("Title", title)):
        keys, offsets, values = mapped(table)
        array(prefix + "Keys", keys, out)
        array(prefix + "Offsets", offsets, out)
        array(prefix + "Values", values, out)
    out.append("\t\t# [first, second, composed] triples, sorted by first then second")
    array("Compositions", [v for key in sorted(comp) for v in (key[0], key[1], comp[key])], out)
    out.append("\t\t# [start, end] pairs: cased and case-ignorable characters, for the final sigma")
    array("Cased", flat(ranges(cased)), out)
    array("CaseIgnorable", flat(ranges(ignorable)), out)
    out.pop()
    out.append("\t}")
    out.append("}")
    return "\n".join(out) + "\n"


def main():
    text = generate()
    if "--check" in sys.argv[1:]:
        with open(TARGET, encoding="utf-8", newline="") as handle:
            current = handle.read().replace("\r\n", "\n")
        if current != text:
            raise SystemExit("local_models_unicode.obs is not what the generator writes")
        print("local_models_unicode.obs agrees with its generator")
        return
    with open(TARGET, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)
    print("wrote", TARGET)


if __name__ == "__main__":
    main()
