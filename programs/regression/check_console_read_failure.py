#!/usr/bin/env python3
"""
Console->ReadBuffer returns what it read, 0 at the end of the input and -1 when the read failed.

Usage: check_console_read_failure.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read from the
sibling lib/ directory, as check_console_read_offset.py does.

The Byte[] read returned 0 for a failed read as well as for the end, and the Char[] read -1 for
both. The Byte[] read also returned 1 for a whole read of any size, and dropped the bytes of a
read that the end cut short, returning 0 for it. The regression runner cannot control a test's
stdin, so this feeds it in: a file opened for writing only is a standard input that every read
is refused on, on every system.

On Windows each case runs with standard input as text (the default) and as OBJECK_STDIO=binary;
text arrives as UTF-16, two bytes a character, so byte counts are doubled there.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 120

PROGRAM = """class ConsoleReadFailure {
  function : Main(args : String[]) ~ Nil {
    out := "";
    for(i := 0; i < 3; i += 1;) {
      got := 0;
      if(args[0]->Equals("bytes")) {
        buffer := Byte->New[8];
        got := System.IO.Console->ReadBuffer(0, 8, buffer);
        first := buffer[0]->As(Int);
        out += "{$got}/{$first} ";
      }
      else {
        buffer := Char->New[8];
        got := System.IO.Console->ReadBuffer(0, 8, buffer);
        first := buffer[0]->As(Int);
        out += "{$got}/{$first} ";
      };
    };
    "reads={$out}"->PrintLine();
  }
}
"""


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    for exe in (obc, obr):
        if not os.path.isfile(exe):
            print("FAIL: missing " + exe)
            return 1

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib") + os.sep
    env.pop("OBJECK_STDIO", None)
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "console_read_failure.obs")
        obe = os.path.join(tmp, "console_read_failure.obe")
        with open(src, "w", newline="\n") as f:
            f.write(PROGRAM)
        p = subprocess.run([obc, "-src", src, "-dest", obe], cwd=bin_dir, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        if p.returncode != 0 or not os.path.isfile(obe):
            print("FAIL: the fixture did not compile\n" + p.stdout.decode("utf-8", "replace"))
            return 1

        def reads(kind, text, mode):
            """The three reads of the program; 'text' None is an input that cannot be read."""
            run_env = dict(env)
            if mode == "binary":
                run_env["OBJECK_STDIO"] = "binary"
            path = os.path.join(tmp, "stdin.txt")
            with open(path, "wb") as f:
                f.write(text or b"")
            with open(path, "ab" if text is None else "rb") as stdin:
                p = subprocess.run([obr, obe, kind], cwd=tmp, env=run_env, stdin=stdin,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            out = p.stdout.decode("utf-8", "replace")
            got = [l for l in out.splitlines() if l.startswith("reads=")]
            return got[0][6:].strip() if p.returncode == 0 and got else "exit %d: %s" % (p.returncode, out)

        for mode in (("text", "binary") if os.name == "nt" else ("binary",)):
            wide = 2 if mode == "text" else 1
            for name, kind, text, want in (
                    ("a refused read of bytes", "bytes", None, "-1/0 -1/0 -1/0"),
                    ("a refused read of characters", "chars", None, "-1/0 -1/0 -1/0"),
                    ("an empty input, bytes", "bytes", b"", "0/0 0/0 0/0"),
                    ("an empty input, characters", "chars", b"", "0/0 0/0 0/0"),
                    ("bytes and then the end", "bytes", b"abc", "%d/97 0/0 0/0" % (3 * wide)),
                    ("characters and then the end", "chars", b"abc", "3/97 0/0 0/0"),
                    ("a whole read of bytes", "bytes", b"abcdefgh"[:8 // wide], "8/97 0/0 0/0"),
                    ("a whole read of characters", "chars", b"abcdefgh", "8/97 0/0 0/0")):
                got = reads(kind, text, mode)
                if got != want:
                    failures += 1
                    print("FAIL: %s (%s): expected %r, got %r" % (name, mode, want, got))

    if failures:
        print("FAIL: %d" % failures)
        return 1
    print("PASS: Console->ReadBuffer tells a failed read from the end of the input")
    return 0


if __name__ == "__main__":
    sys.exit(main())
