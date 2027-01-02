#!/usr/bin/env python3
"""
obc takes inline code and a bare file name on its command line.

Usage: check_obc_cli.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read
from the sibling lib/ directory.

'obc -in <code>' printed the usage text from v2026.2.0 to v2026.12.1: with no
'-src', obc took the first argument, '-in', for the source file. A quote inside
the code also ended the code early.

  inline        -in, -i and --inline compile the code, which runs
  quotes        a character literal inside the code is kept
  destination   -dest names the output of inline code
  bare file     'obc file.obs' and 'obc file' still compile the file
  no code       -in with nothing after it is refused, and nothing is written
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""

HELLO = """class Hello {
  function : Main(args : String[]) ~ Nil {
    "from a file"->PrintLine();
  }
}
"""


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    env = dict(os.environ, OBJECK_LIB_PATH=os.path.join(os.path.dirname(bin_dir), "lib"))

    failures = []

    def run(cwd, *args):
        done = subprocess.run(list(args), cwd=cwd, env=env, capture_output=True,
                              encoding="utf-8", errors="replace", timeout=300)
        return done.returncode, done.stdout + done.stderr

    def case(name, obc_args, out_file, expected):
        with tempfile.TemporaryDirectory() as work:
            with open(os.path.join(work, "hello.obs"), "w", encoding="utf-8") as src:
                src.write(HELLO)
            code, out = run(work, obc, *obc_args)
            built = os.path.join(work, out_file)
            if code != 0 or not os.path.exists(built):
                failures.append("%s: obc exit %d, %s not written\n%s" % (name, code, out_file, out[-600:]))
                return
            code, out = run(work, obr, built)
            if code != 0 or expected not in out:
                failures.append("%s: obr exit %d, wanted '%s'\n%s" % (name, code, expected, out[-600:]))
                return
            print("ok   " + name)

    for flag in ("-in", "-i", "--inline"):
        case("inline " + flag, [flag, '"inline code"->PrintLine();'], "program.obe", "inline code")
    case("inline without spaces", ["-in", '"tight"->PrintLine();'], "program.obe", "tight")
    case("quotes in inline code", ["-in", "c := 'a'; d := 'b'; c->Print(); d->PrintLine();"],
         "program.obe", "ab")
    case("inline with -dest", ["-in", '"named"->PrintLine();', "-dest", "other"], "other.obe", "named")
    case("bare file name", ["hello.obs"], "hello.obe", "from a file")
    case("bare name, no extension", ["hello"], "hello.obe", "from a file")
    case("-src", ["-src", "hello.obs"], "hello.obe", "from a file")

    with tempfile.TemporaryDirectory() as work:
        code, out = run(work, obc, "-in")
        if code == 0 or os.listdir(work):
            failures.append("-in with no code: exit %d, files %s" % (code, os.listdir(work)))
        else:
            print("ok   -in with no code is refused")

    for failure in failures:
        print("FAIL " + failure)
    print("%d failed" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
