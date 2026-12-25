#!/usr/bin/env python3
"""Makes programs/regression/data/json_strict_golden.txt, the list that json_python_differential_test reads.

JsonParser's strict mode (JsonParser->TextToElementStrict, BytesToElementStrict, Strict(true)) is meant to accept and
refuse the same documents as Python's json.loads. This script builds a corpus of documents (cases written by hand, in the
style of the RFC 8259 test suites, and mutations of real provider replies from programs/regression/data/live_captures),
reads each with json.loads, and writes down what Python did: `err`, or `ok` and a fingerprint of the value.

A document is bytes, read as json.loads(bytes) reads them (so one UTF-8 byte order mark at the start is skipped); a row whose
name starts with "text " is text, read as json.loads(str) reads it (U+FEFF at the start is refused). The test reads the first
kind with BytesToElementStrict and StreamParser, the second with TextToElementStrict.

The test does the same with the strict mode and compares. Where the two differ on purpose, the row names the reason in KNOWN
and carries what the strict mode is expected to do instead (the fourth column); the rows are listed in
docs/AI.md and CHANGELOG.md for a decision.

Run from the repository root, with Python: python3 -I tools/cicd/json_strict_golden.py [--check]
--check makes no file and fails when the one on disk is not what this script would write (a changed corpus or Python).
The golden file is the same on every Python 3 that has a json module of the same grammar; CPython 3.8 to 3.13 all agree.
"""
import hashlib
import json
import os
import random
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "programs", "regression", "data", "json_strict_golden.txt")
CAPTURES = os.path.join(ROOT, "programs", "regression", "data", "live_captures")


class Num(str):
    """a number as it was written"""


def fingerprint(v):
    """a canonical text of a value that the test makes the same way: numbers as written, strings as the hex of their UTF-8,
    members sorted, an unpaired surrogate escape as U+FFFD (what the library reads it as)"""
    if isinstance(v, Num):
        return "n" + str(v)
    if isinstance(v, str):
        text = "".join("\ufffd" if 0xD800 <= ord(c) <= 0xDFFF else c for c in v)
        return "s" + text.encode("utf-8").hex()
    if v is True:
        return "t"
    if v is False:
        return "f"
    if v is None:
        return "z"
    if isinstance(v, tuple):
        # NaN, Infinity and -Infinity: numbers in Python, kept as written like every number (NaN != NaN, so not by value)
        return "n" + v[1]
    if isinstance(v, list):
        return "[" + ",".join(fingerprint(e) for e in v) + "]"
    if isinstance(v, dict):
        keys = []
        for k, e in v.items():
            text = "".join("\ufffd" if 0xD800 <= ord(c) <= 0xDFFF else c for c in k)
            keys.append(text.encode("utf-8").hex() + ":" + fingerprint(e))
        return "{" + ",".join(sorted(keys)) + "}"
    raise ValueError(type(v))


def has_nul_string(v):
    if isinstance(v, str) and not isinstance(v, Num):
        return "\x00" in v
    if isinstance(v, list):
        return any(has_nul_string(e) for e in v)
    if isinstance(v, dict):
        return any(has_nul_string(k) or has_nul_string(e) for k, e in v.items())
    return False


def has_constant(v):
    if isinstance(v, tuple):
        return True
    if isinstance(v, list):
        return any(has_constant(e) for e in v)
    if isinstance(v, dict):
        return any(has_constant(e) for e in v.values())
    return False


def python_says(raw, is_text=False):
    """err, or ok and the first 16 hex digits of the SHA-256 of the fingerprint; ok~ for a value the test cannot compare.
    A document is bytes, read as json.loads(bytes) reads them: one UTF-8 byte order mark at the start is skipped (utf-8-sig, which
    json.detect_encoding picks); a second one stays and is refused. A document whose name starts with "text " is text, read as
    json.loads(str) does: U+FEFF at the start is refused."""
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        return "err", False
    if not is_text and text.startswith("\ufeff"):
        text = text[1:]
    try:
        v = json.loads(text, parse_int=Num, parse_float=Num, parse_constant=lambda name: ("C", name))
    except (ValueError, RecursionError):
        return "err", False
    if has_nul_string(v):
        return "ok~", has_constant(v)
    return "ok " + hashlib.sha256(fingerprint(v).encode("ascii")).hexdigest()[:16], has_constant(v)


def depth(raw):
    best = cur = 0
    in_string = False
    escaped = False
    for ch in raw.decode("utf-8", "replace"):
        if in_string:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                in_string = False
        elif ch == '"':
            in_string = True
        elif ch in "[{":
            cur += 1
            best = max(best, cur)
        elif ch in "]}":
            cur -= 1
    return best


# What the strict mode is expected to do where it does not follow Python, and why (see the docs of Strict())
KNOWN = {
    "depth": ("err", "the parser stops at 64 levels of nesting, where Python goes on to about 1000 (the recursion limit)"),
}


def hand_written():
    docs = []

    def add(name, text):
        if isinstance(text, str):
            text = text.encode("utf-8", "surrogatepass")
        docs.append((name, text))

    # white space: each character before, between and after the tokens
    for label, ch in [("space", " "), ("tab", "\t"), ("lf", "\n"), ("cr", "\r"), ("crlf", "\r\n"),
                      ("ff", "\f"), ("vt", "\v"), ("nbsp", "\u00a0"), ("nel", "\u0085"), ("em space", "\u2003"),
                      ("ls", "\u2028"), ("ps", "\u2029"), ("ideographic", "\u3000"), ("bom", "\ufeff"),
                      ("zwsp", "\u200b"), ("nul-like soh", "\x01"), ("fs", "\x1c"), ("us", "\x1f"), ("del", "\x7f")]:
        add("ws before " + label, ch + '{"a":1}')
        add("ws after " + label, '{"a":1}' + ch)
        add("ws inside " + label, '{' + ch + '"a"' + ch + ':' + ch + '[1' + ch + ',' + ch + '2]' + ch + '}')
        add("ws only " + label, ch)
        add("ws between literal " + label, "[true" + ch + "]")

    # comments
    for label, text in [
        ("line before", '// c\n{"ok":1}'), ("line after", '{"ok":1} // {"error":"x"}'), ("line after nl", '{"ok":1}\n// x\n'),
        ("line inside", '{"ok":1, // c\n"b":2}'), ("line at end no nl", '[1] //'), ("line only", "// x"),
        ("block before", '/* c */{"ok":1}'), ("block after", '{"ok":1}/* c */'), ("block inside", '{"ok":/* c */1}'),
        ("hash after", '{"ok":1} # c'), ("hash before", '# c\n{"ok":1}'), ("slash alone", "/"), ("two slashes", "//"),
        ("slash in array", "[1,/2]"), ("slash star unclosed", "/* x"), ("comment in string", '{"a":"// not a comment"}'),
        ("comment in key", '{"//":1}'), ("comment after colon", '{"a"://x\n1}'), ("comment after comma", '[1,//x\n2]'),
        ("comment before colon", '{"a"//x\n:1}'), ("comment cr", '[1]//x\r[2]'), ("slash star in string", '"/*x*/"'),
    ]:
        add("comment " + label, text)

    # numbers
    for text in ["0", "-0", "1", "-1", "10", "-10", "123456789012345678901234567890", "0.0", "-0.0", "0.5", "-0.5", "1.5",
                 "1e5", "1E5", "1e+5", "1e-5", "1E+5", "1E-5", "0e0", "0E0", "-0e-0", "1.5e3", "1.5E-3", "12e2", "0.1e1",
                 "1e999", "-1e999", "1e-999", "9" * 400, "0." + "0" * 400 + "1",
                 "01", "-01", "00", "0123", "+1", "+0", "1.", "-1.", ".5", "-.5", "1.e5", "1e", "1e+", "1e-", "1.5e", "e5",
                 "1.2.3", "1-2", "1+2", "--1", "- 1", "-", "-x", "0x10", "0b1", "1_000", "1,000", "1 2", "٣", "１",
                 "1.0E+02", "0.00000000000000000000000001", "123e-2", "2e", "1ee5", "1e5.5", "0e", "-e5"]:
        add("number " + text[:40], text)
        add("number in array " + text[:40], "[" + text + "]")
        add("number in object " + text[:40], '{"n":' + text + "}")
    for text in ["NaN", "Infinity", "-Infinity", "+Infinity", "nan", "inf", "infinity", "-NaN", "Inf", "INFINITY"]:
        add("constant " + text, text)
        add("constant in array " + text, "[" + text + "]")
    for text in ["[NaN,Infinity,-Infinity]", '{"a":NaN,"b":-Infinity,"c":[Infinity]}', " NaN ", "\tInfinity\n", "[-Infinity]", "-Infinity2",
                 "[Infinity-1]", "[- Infinity]", "[--Infinity]", "[NaNNaN]", "[NaN NaN]", "[NaN,]", "[,NaN]", "-Infinityx", "Infinityx",
                 "[Infinit]", "[infinity]", "[Nan]", "[NAN]", "[INFINITY]", "[-infinity]", "[-Inf]", "NaN//c", "NaN // c", "{NaN:1}", '{"NaN":NaN}',
                 '["NaN","Infinity","-Infinity"]', "[+NaN]", "[NaN\x00]", "[Infinity\x0c]", "\x0cNaN", "[1,NaN,2]", "[NaN:1]", "{\"a\":NaN,}",
                 "[-Infinity,-Infinity]", "[Infinity\u00a0]", "-Infinity-Infinity", "NaN NaN", "[1e999,NaN]"]:
        add("constant case " + text.replace("\n", " "), text)

    # literals
    for text in ["true", "false", "null", "True", "False", "None", "TRUE", "NULL", "nul", "tru", "truee", "nulll", "falsey",
                 "undefined", "t", "n", "f", "[true,false,null]", '{"a":true,"b":false,"c":null}', "[truefalse]", "[true false]"]:
        add("literal " + text, text)

    # strings and escapes
    for text in ['""', '"a"', '"a b"', '"\\n"', '"\\t"', '"\\r"', '"\\b"', '"\\f"', '"\\/"', '"\\\\"', '"\\""', '"\\u0041"', '"\\u00e9"',
                 '"\\u00E9"', '"\\u20ac"', '"\\ud83d\\ude00"', '"\\ud83d"', '"\\ude00"', '"\\ud83dx"', '"\\ud83d\\u0041"',
                 '"\\ude00\\ud83d"', '"\\uD83D\\uDE00"', '"\\u0000"', '"a\\u0000b"', '"\\u2028"', '"\\u007f"',
                 '"\\a"', '"\\x41"', '"\\u"', '"\\u1"', '"\\u12"', '"\\u123"', '"\\u123g"', '"\\uzzzz"', '"\\U0041"', '"\\0"', '"\\\n"',
                 '"\\', '"abc', '"abc\\"', 'abc"', '"a"b"', "'a'", "'a", '"a\'b"', '"\\\'"', "\"\u00e9\"", "\"\u20ac\"", "\"\U0001F600\"",
                 "\"\u2028\"", "\"\u2029\"", "\"\u007f\"", "\"\u0080\"", "\"\u00a0\"", "\"\ufeff\"", "\"\ud7ff\"", "\"\ue000\"",
                 "\"\uffff\"", "\"\ufffe\"", '"\\u00zz"', '"\\ud800\\ud800"', '"\\udc00\\ud800"', '"\\ud800\\udc00"', '"\\uD800\\uDBFF"']:
        add("string " + text[:40], text)
    for code in range(0, 32):
        add("raw control %02x in string" % code, '"a' + chr(code) + 'b"')
        add("raw control %02x in key" % code, '{"a' + chr(code) + 'b":1}')
        add("raw control %02x nested" % code, '{"a":["x",{"b":"c' + chr(code) + '"}]}')
        add("raw control %02x at end of string" % code, '["' + chr(code) + '"]')
    add("raw del in string", '"a\x7fb"')
    add("string with newline escape pair", '"line1\\nline2"')
    add("key with escapes", '{"a\\nb":1,"\\u00e9":2,"\\ud83d\\ude00":3}')
    add("empty key", '{"":1}')
    add("duplicate keys", '{"a":1,"a":2}')
    add("duplicate keys escaped", '{"a":1,"\\u0061":2}')
    add("duplicate keys nested", '{"a":{"b":1,"b":2},"a":{"c":3}}')

    # structure
    for text in ["{}", "[]", "[[]]", "[{}]", '{"a":{}}', '{"a":[]}', "[1,2,3]", '{"a":1,"b":2}', '{"a":[1,{"b":[2,3]}]}',
                 "{", "}", "[", "]", "{]", "[}", "{[}]", "[{]}", '{"a"}', '{"a":}', '{"a":1,}', '{,"a":1}', '{"a":1,,"b":2}', '{"a" 1}',
                 '{"a":1 "b":2}', '{1:2}', '{true:1}', '{null:1}', "{'a':1}", "{a:1}", '{"a"::1}', '{"a":1:2}', "[,]", "[1,]", "[,1]", "[1,,2]",
                 "[1 2]", "[1;2]", "[1 , 2]", "[ ]", "{ }", "[1]]", "[[1]", "{}{}", "[][]", "{} {}", "1 2", '"a" "b"', "{}x", "x{}", "{} x",
                 "[1]x", "[1] 2", '{"a":1}}', '{"a":[1}', '{"a":[1]', '{"a":"b', '[1,2', '[1,"a', "", " ", "\n", "x", "{\"a\":1}\x00",
                 "\x00{}", "{\x00}", '{"a":1\x00}', '"\x00"', "[\x00]", "[1]\x00"]:
        add("structure " + text.replace("\x00", "<NUL>")[:40], text)

    # top-level scalars
    for text in ["0", "1", '"a"', "true", "false", "null", "[]", "{}", '""', "-1", "1.5"]:
        add("scalar " + text, text)
        add("scalar spaced " + text, " " + text + " ")

    # nesting
    for n in [1, 10, 32, 63, 64, 65, 66, 100, 200]:
        add("depth array %d" % n, "[" * n + "]" * n)
        add("depth object %d" % n, '{"a":' * n + "1" + "}" * n)
        add("depth array unclosed %d" % n, "[" * n)
    add("depth mixed 64", '[{"a":' * 32 + "1" + "}]" * 32)

    # bytes that are not text
    docs.append(("bytes invalid utf8 continuation", b'{"a":"\x80"}'))
    docs.append(("bytes invalid utf8 lead", b'{"a":"\xc3("}'))
    docs.append(("bytes overlong", b'{"a":"\xc0\xaf"}'))
    docs.append(("bytes surrogate", b'{"a":"\xed\xa0\x80"}'))
    docs.append(("bytes past 10ffff", b'{"a":"\xf4\x90\x80\x80"}'))
    docs.append(("bytes truncated sequence", b'{"a":"\xe2\x82"}'))
    docs.append(("bytes bom", b'\xef\xbb\xbf{"a":1}'))
    docs.append(("bytes two boms", b'\xef\xbb\xbf\xef\xbb\xbf{"a":1}'))
    docs.append(("bytes bom space", b'\xef\xbb\xbf {"a":1}'))
    docs.append(("bytes space bom", b' \xef\xbb\xbf{"a":1}'))
    docs.append(("bytes bom only", b'\xef\xbb\xbf'))
    docs.append(("bytes bom comment", b'\xef\xbb\xbf// c\n{"a":1}'))
    docs.append(("bytes bom number", b'\xef\xbb\xbf1.5e3'))
    docs.append(("bytes bom nan", b'\xef\xbb\xbfNaN'))
    docs.append(("bytes bom in string", b'\xef\xbb\xbf{"a":"\xef\xbb\xbf"}'))
    docs.append(("bytes bom after value", b'{"a":1}\xef\xbb\xbf'))
    docs.append(("bytes bom half", b'\xef\xbb{"a":1}'))
    docs.append(("bytes bom wrong third byte", b'\xef\xbb\xbe{"a":1}'))
    # text: json.loads(str) refuses U+FEFF at the start; the same characters as bytes (above) are read
    docs.append(("text bom", '\ufeff{"a":1}'.encode("utf-8")))
    docs.append(("text two boms", '\ufeff\ufeff{"a":1}'.encode("utf-8")))
    docs.append(("text bom space", '\ufeff {"a":1}'.encode("utf-8")))
    docs.append(("text bom only", '\ufeff'.encode("utf-8")))
    docs.append(("text bom in string", '{"a":"\ufeff"}'.encode("utf-8")))
    docs.append(("text bom after value", '{"a":1}\ufeff'.encode("utf-8")))
    docs.append(("text no bom", '{"a":1}'.encode("utf-8")))
    docs.append(("text no bom nan", 'NaN'.encode("utf-8")))
    docs.append(("bytes utf16 bom", b'\xff\xfe{\x00}\x00'))
    docs.append(("bytes latin1", b'{"a":"\xe9"}'))
    docs.append(("bytes ok 2 3 4", '{"a":"\u00e9\u20ac\U0001F600"}'.encode("utf-8")))
    return docs


MUTATIONS = 6


def from_captures(rng):
    docs = []
    if not os.path.isdir(CAPTURES):
        return docs
    for name in sorted(os.listdir(CAPTURES)):
        if not name.endswith(".txt"):
            continue
        events = []
        with open(os.path.join(CAPTURES, name), encoding="utf-8", errors="replace") as f:
            for line in f:
                at = line.find("{")
                if at < 0:
                    continue
                body = line[at:].rstrip("\r\n")
                try:
                    json.loads(body)
                except ValueError:
                    continue
                if 40 <= len(body) <= 600:
                    events.append(body)
        if not events:
            continue
        picks = [events[0], events[len(events) // 2]] if len(events) > 1 else events
        for k, body in enumerate(picks):
            base = "%s#%d" % (name[:-4], k)
            docs.append((base + " as it came", body))
            spots = [i for i, c in enumerate(body) if c in ",:{[ "]
            for m in range(MUTATIONS):
                kind = m
                if kind == 0:
                    text = body + " // " + '{"error":{"message":"x"}}'
                elif kind == 1:
                    text = "// c\n" + body
                elif kind == 2 and spots:
                    i = rng.choice(spots)
                    text = body[:i + 1] + " // c\n" + body[i + 1:]
                elif kind == 3 and spots:
                    i = rng.choice(spots)
                    text = body[:i + 1] + "\f" + body[i + 1:]
                elif kind == 4:
                    i = rng.randrange(1, len(body) - 1)
                    text = body[:i]
                else:
                    i = rng.randrange(1, len(body) - 1)
                    text = body[:i] + body[i + 1:]
                docs.append(("%s mutation %d" % (base, kind), text))
    return docs


SEEDS = ['{"a":1,"b":[true,false,null],"c":{"d":"e\\n\\u00e9"}}', '[1,-2.5e+3,"x",{"k":[]}]', '{"s":"\\ud83d\\ude00 \\/ \\\\ \\""}',
         '[0,-0,0.0,1E5,12e-2]', ' { "a" : [ 1 , 2 ] , "b" : { } } ', '"a\\tb"', '[[[[1]]],[[]],{"a":{"b":{}}}]',
         '{"é":"€","😀":"x"}']
ALPHABET = list('{}[]",:\\ \t\n\r\f\v/\'#-+.eE0123456789tfnulsarx') + ["\u00a0", "\u2028", "\x01", "\x7f", "\ufeff", "//", "/*", "NaN", "\\u12", "\\ud800"]


def fuzz(rng):
    docs = []
    for k, seed in enumerate(SEEDS):
        docs.append(("fuzz seed %d" % k, seed))
        for m in range(70):
            text = seed
            for _ in range(rng.choice([1, 1, 1, 2, 3])):
                if not text:
                    break
                i = rng.randrange(len(text))
                op = rng.randrange(3)
                if op == 0:
                    text = text[:i] + rng.choice(ALPHABET) + text[i:]
                elif op == 1:
                    text = text[:i] + text[i + 1:]
                else:
                    text = text[:i] + rng.choice(ALPHABET) + text[i + 1:]
            docs.append(("fuzz %d.%d" % (k, m), text))
    return docs


def escape(raw):
    out = []
    for b in raw:
        if b == 0x5C:
            out.append("\\\\")
        elif 0x20 <= b < 0x7F and b != 0x09:
            out.append(chr(b))
        else:
            out.append("\\x%02x" % b)
    return "".join(out)


def rows():
    rng = random.Random(8259)
    docs = hand_written() + from_captures(rng) + fuzz(rng)
    result = []
    seen = set()
    for name, raw in docs:
        if isinstance(raw, str):
            raw = raw.encode("utf-8", "surrogatepass")
        is_text = name.startswith("text ")
        key = (raw, is_text)
        if key in seen:
            continue
        seen.add(key)
        says, constant = python_says(raw, is_text)
        ours = says
        why = ""
        if says != "err" and depth(raw) > 64:
            ours, why = KNOWN["depth"]
        short = "".join(c if 0x20 <= ord(c) < 0x7F and c not in "\t|\\" else "_" for c in name)[:60]
        result.append((short, escape(raw), says, ours, why))
    return result


def render():
    lines = ["# json_strict_golden.txt, made by tools/cicd/json_strict_golden.py: do not edit",
             "# name TAB document TAB what Python's json.loads did TAB what the strict mode must do TAB why they differ",
             "# a document is its bytes, with \\\\ for a backslash and \\xNN for every byte that is not printable ASCII"]
    for name, doc, says, ours, why in rows():
        lines.append("\t".join([name, doc, says, ours, why]))
    return "\n".join(lines) + "\n"


def main():
    text = render()
    if "--check" in sys.argv:
        with open(OUT, encoding="utf-8", newline="") as f:
            have = f.read()
        if have != text:
            print("json_strict_golden.txt is not what json_strict_golden.py writes: run it and commit the file")
            return 1
        print("json_strict_golden.txt is current (%d documents)" % (text.count("\n") - 3))
        return 0
    with open(OUT, "w", encoding="utf-8", newline="") as f:
        f.write(text)
    count = text.count("\n") - 3
    known = sum(1 for line in text.split("\n")[3:] if line.count("\t") == 4 and line.split("\t")[4])
    print("wrote %s: %d documents, %d where the strict mode differs from Python on purpose" % (OUT, count, known))
    return 0


if __name__ == "__main__":
    sys.exit(main())
