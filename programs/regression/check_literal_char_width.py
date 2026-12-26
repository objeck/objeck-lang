#!/usr/bin/env python3
"""
A string literal with a character past U+FFFF, in a program compiled on a
machine of the other character width.

Usage: check_literal_char_width.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory.

A character is 16 bits on Windows and 32 elsewhere, so a character past U+FFFF
is two characters of a String on Windows (a surrogate pair) and one on Linux
and macOS. The text of a literal is stored as UTF-8 and is the same in both;
the size of the array it is copied into is a number the compiler wrote, counted
in the compiler's own characters. A program compiled on Windows was refused on
Linux ("literal copy larger than its literal"), and one compiled on Linux lost
the end of each such literal on Windows: "<U+1F600>B" was two characters, no
'B'. The loader now gives such an array the length the literal has where it
runs, for exactly the length the other width has and no other.

This cannot compile on the other kind of machine, so it writes the file that
machine would have: the two files differ in those sizes and nothing else
(compared by hand, both ways, when this was fixed). A plain literal, an
interpolated one, one with a NUL (made by String->New(chars, 0, length), whose
length is such a number too) and the elements of a String[] are each printed as
their size and their UTF-8 bytes, by the program as compiled here and by the
rewritten one, under the default, the JIT on every call and the interpreter
alone. A size one past the literal is still refused.

A 'select' label is matched by a hash of its text taken by the compiler, and
the subject's is taken where the program runs: over two characters on one kind
of machine and one on the other. A label with such a character carries both
hashes. Its text is also the text the program holds: the escapes of "a\\tb"
were hashed as written, backslash and all, and such a label matched nothing.

That the second hash leads to the label's own arm cannot be asked with a
string: no string here hashes to it. The hash is replaced in the file by that
of a plain word chosen to sort where it did among the labels, and the word,
given as an argument, reaches the arm; before the change it reaches 'other'.
"""

import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180
WIDE = os.name != "nt"  # a character is 32 bits

FACE = "\U0001F600"
CLEF = "\U0001D11E"


def fill(count, start):
    return "".join(chr(ord("a") + (start + i) % 26) for i in range(count))


# name -> text; each has a length no other literal of the program is likely to
# share, in either width, so its array can be found in the file
PLAIN = FACE + fill(149, 0) + "B"
TWICE = "x" + FACE + fill(170, 3) + CLEF + "y"
ONLY = FACE * 57
WITH_NUL = FACE + fill(88, 5) + "\\0" + CLEF + fill(99, 7) + "\\0"
HEAD = FACE + fill(121, 9)
TAIL = fill(133, 11) + CLEF + FACE
FIRST = FACE + fill(105, 13)
SECOND = fill(111, 15) + FACE + CLEF + FACE

PROGRAM = '''class CharWidth {
  function : Show(name : String, s : String) ~ Nil {
    line := "{$name}: size=";
    line += s->Size();
    line += " bytes=";
    bytes := s->ToByteArray();
    each(i : bytes) {
      line += (bytes[i]->As(Int) + 256) %% 256;
      line += ",";
    };
    line->PrintLine();
  }

  function : Pick(s : String) ~ String {
    select(s) {
      label "%(face)sB": { return "face"; }
      label "a%(clef)s": { return "clef"; }
      label "a\\tb": { return "tab"; }
      label "q\\"x": { return "quote"; }
      label "a\\u00e9": { return "accent"; }
      label "plain": { return "plain"; }
      other: { return "other"; }
    };
    return "none";
  }

  function : Main(args : String[]) ~ Nil {
    Show("plain", "%(plain)s");
    Show("twice", "%(twice)s");
    Show("only", "%(only)s");
    Show("nul", "%(with_nul)s");
    v := 7;
    Show("interpolated", "%(head)s{$v}%(tail)s");
    lines := ["%(first)s", "%(second)s", "c"];
    each(i : lines) {
      Show("element", lines[i]);
    };

    a := "%(face)sB";
    b := "a%(clef)s";
    c := "a\\tb";
    d := "q\\"x";
    e := "a\\u00e9";
    f := "B";
    Pick(a)->PrintLine();
    Pick(b)->PrintLine();
    Pick(c)->PrintLine();
    Pick(d)->PrintLine();
    Pick(e)->PrintLine();
    Pick("plain")->PrintLine();
    Pick(f)->PrintLine();

    each(i : args) {
      arm := Pick(args[i]);
      "{$arm}"->PrintLine();
    };
  }
}
''' % {"face": FACE, "clef": CLEF, "plain": PLAIN, "twice": TWICE, "only": ONLY, "with_nul": WITH_NUL,
       "head": HEAD, "tail": TAIL, "first": FIRST, "second": SECOND}


def text_of(literal):
    return literal.replace("\\0", "\0")


def units(text, wide):
    return len(text) if wide else len(text.encode("utf-16-le")) // 2


def shown(name, text):
    return "%s: size=%d bytes=%s" % (name, units(text, WIDE), "".join("%d," % b for b in text.encode("utf-8")))


EXPECTED = [
    shown("plain", text_of(PLAIN)),
    shown("twice", text_of(TWICE)),
    shown("only", text_of(ONLY)),
    shown("nul", text_of(WITH_NUL)),
    shown("interpolated", HEAD + "7" + TAIL),
    shown("element", FIRST),
    shown("element", SECOND),
    shown("element", "c"),
    "face", "clef", "tab", "quote", "accent", "plain", "other",
]

# the literals whose arrays are sized: (text, holds a NUL)
SIZED = [(PLAIN, False), (TWICE, False), (ONLY, False), (WITH_NUL, True), (HEAD, False), (TAIL, False),
         (FIRST, False), (SECOND, False)]

# the texts of the select's labels, as the program holds them
LABELS = [FACE + "B", "a" + CLEF, "a\tb", "q\"x", "a\u00e9", "plain"]

MODES = [("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])]


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def describe(code):
    if code < 0:
        return "died on signal %d" % -code
    return "exit %d" % code


def run(argv, cwd, env, what, refused=None):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT,
                              stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    out = proc.stdout.decode("utf-8", "replace").strip()
    if refused is not None:
        if proc.returncode == 0 or refused not in out:
            fail("%s was not refused with '%s': %s\n%s" % (what, refused, describe(proc.returncode), out))
        return out
    if proc.returncode != 0:
        fail("%s %s\n%s" % (what, describe(proc.returncode), out))
    return out


def read_image(path):
    """A .obe is the length of its image and the image, compressed."""
    with open(path, "rb") as handle:
        data = handle.read()
    return zlib.decompress(data[4:])


def write_image(path, image):
    with open(path, "wb") as handle:
        handle.write(struct.pack("<i", len(image)) + zlib.compress(image, 9))


def resize(image, size, to, with_nul, what, found_in=None):
    """
    The one literal of 'size' characters, given 'to': an integer literal (a zero
    byte and eight of value), the array's allocation with one dimension, the
    literal's index, the copy's trap id and the trap with three arguments.
    The opcodes are not spelled out; the shape is. It is looked for in
    'found_in', the file before any size was changed, when one is given.
    """
    shape = (b"\x00" + re.escape(struct.pack("<q", size)) + b".\x01\x00\x00\x00" +
             b"\x00.{8}" + b"\x00.{8}" + b".\x03\x00\x00\x00")
    if with_nul:
        # 'String->New(chars, 0, length)': the offset and the length follow
        shape += b"\x00" + re.escape(struct.pack("<q", 0)) + b"\x00" + re.escape(struct.pack("<q", size))
    found = list(re.finditer(shape, image if found_in is None else found_in, re.DOTALL))
    if len(found) != 1:
        fail("%s: %d arrays of %d characters in the program, expected the literal's one "
             "(if a library gained a literal of this length, change the test's)" % (what, len(found), size))
    at = found[0].start() + 1
    image = image[:at] + struct.pack("<q", to) + image[at + 8:]
    if with_nul:
        at = found[0].end() - 8
        image = image[:at] + struct.pack("<q", to) + image[at + 8:]
    return image


def fnv(values):
    h = 14695981039346656037
    for v in values:
        h ^= v
        h = (h * 1099511628211) % (1 << 64)
    return h


def hash_of(text, wide):
    if wide:
        return fnv([ord(c) for c in text])
    raw = text.encode("utf-16-le")
    return fnv([struct.unpack_from("<H", raw, i)[0] for i in range(0, len(raw), 2)])


def signed(value):
    return value - (1 << 64) if value >= (1 << 63) else value


def stand_in(taken, value):
    """
    A word whose hash sorts where 'value' does among the select's labels: the
    labels are searched in order, so the one hash can take the other's place.
    """
    below = [signed(h) for h in taken if signed(h) < signed(value)]
    above = [signed(h) for h in taken if signed(h) > signed(value)]
    low = max(below) if below else -(1 << 63)
    high = min(above) if above else (1 << 63) - 1
    for i in range(1000000):
        word = "word%d" % i
        h = hash_of(word, True)
        if low < signed(h) < high:
            return word, h
    fail("no word sorts where a label's second hash does")


def check_runs(obr, obe, work, env, what):
    for name, flags in MODES:
        out = run([obr] + flags + [obe], work, env, "%s (%s)" % (what, name))
        lines = [line.strip() for line in out.splitlines() if line.strip()]
        if lines != EXPECTED:
            for i in range(max(len(lines), len(EXPECTED))):
                got = lines[i] if i < len(lines) else "<nothing>"
                want = EXPECTED[i] if i < len(EXPECTED) else "<nothing>"
                if got != want:
                    fail("%s (%s), line %d:\n  expected %s\n  got      %s" % (what, name, i + 1, want[:160], got[:160]))


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for path in (obc, obr):
        if not os.path.isfile(path):
            fail("no %s" % path)
    if not os.path.isdir(lib_dir):
        fail("no library directory at %s" % lib_dir)

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = lib_dir
    if os.name != "nt":
        # the compiler reads its source in the locale's encoding
        env["LANG"] = "C.UTF-8"
        env["LC_ALL"] = "C.UTF-8"

    with tempfile.TemporaryDirectory() as work:
        src = os.path.join(work, "char_width.obs")
        with open(src, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(PROGRAM)

        obe = os.path.join(work, "char_width.obe")
        run([obc, "-src", src, "-dest", obe], work, env, "compile")
        if not os.path.isfile(obe):
            fail("compile produced no char_width.obe")
        check_runs(obr, obe, work, env, "the program as compiled here")

        image = read_image(obe)

        # a label with a character past U+FFFF is found by either width's hash
        for label in (FACE + "B", "a" + CLEF):
            for wide in (True, False):
                value = struct.pack("<Q", hash_of(label, wide))
                if b"\x00" + value not in image:
                    fail("the select has no label for the hash U+%X's text has in %d-bit characters"
                         % (ord(label.strip("aB")), 32 if wide else 16))

        # and that hash leads to the label's arm: a word takes its place in the
        # file, and reaches the arm where it reached 'other'
        taken = [hash_of(text, wide) for text in LABELS for wide in (True, False)]
        for label, arm in ((FACE + "B", "face"), ("a" + CLEF, "clef")):
            second = hash_of(label, not WIDE)
            word, word_hash = stand_in([h for h in taken if h != second], second)
            was = b"\x00" + struct.pack("<Q", second)
            if image.count(was) < 1:
                fail("the select has no label for the second hash of the '%s' arm" % arm)
            swapped_obe = os.path.join(work, "char_width_swapped.obe")
            write_image(swapped_obe, image.replace(was, b"\x00" + struct.pack("<Q", word_hash)))
            for name, flags in MODES:
                before = run([obr] + flags + [obe, word], work, env, "the '%s' arm's stand-in, before (%s)" % (arm, name))
                after = run([obr] + flags + [swapped_obe, word], work, env, "the '%s' arm's stand-in (%s)" % (arm, name))
                if before.splitlines()[-1].strip() != "other":
                    fail("'%s' reached '%s' before it stood in for a label (%s)" % (word, before.splitlines()[-1].strip(), name))
                if after.splitlines()[-1].strip() != arm:
                    fail("the second hash of the '%s' label leads to '%s', not to its arm (%s)"
                         % (arm, after.splitlines()[-1].strip(), name))

        # the file a machine of the other width writes: each array as long as the
        # literal is there
        other = image
        for literal, with_nul in SIZED:
            text = text_of(literal)
            other = resize(other, units(text, WIDE), units(text, not WIDE), with_nul, "the other width's file", image)
        other_obe = os.path.join(work, "char_width_other.obe")
        write_image(other_obe, other)
        check_runs(obr, other_obe, work, env, "the program as the other character width compiles it")

        # no other size is taken for it: one past the literal, either way
        longest = max(units(text_of(PLAIN), True), units(text_of(PLAIN), False))
        for size in (longest + 1, longest + 2, 4 * longest):
            bad = resize(image, units(text_of(PLAIN), WIDE), size, False, "an array past its literal")
            bad_obe = os.path.join(work, "char_width_bad.obe")
            write_image(bad_obe, bad)
            run([obr, bad_obe], work, env, "an array of %d characters for a literal of %d" % (size, longest),
                refused="literal copy larger than its literal")

    print("PASS: a literal with a character past U+FFFF loads and reads the same from either character width "
          "(%d literals, three modes; labels by both hashes; oversized arrays refused)" % len(SIZED))
    return 0


if __name__ == "__main__":
    sys.exit(main())
