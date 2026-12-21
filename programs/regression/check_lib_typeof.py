#!/usr/bin/env python3
"""
A library class that a program reaches only through 'TypeOf' or a function value.

Usage: check_lib_typeof.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_generic_chain.py does.

The linker gives a program the library classes it uses, and finds them by
following what the code of each used class names. It followed a new object, a
cast and a method call, and not 'x->TypeOf(Class)' or a function taken as a
value ('Class->Function(Int) ~ Int'). A class that a library named only in one
of those two ways was left out of the program and had no id, so:

  - the 'TypeOf' was written with class id -1 and the VM refused the program
    when it loaded: 'Invalid bytecode: ... class id out of range'
  - the function value was written as 0, which is Nil: calling it ended the
    program with 'the function variable was never assigned'

This builds a library that tests for a class of another library
(System.IO.Filesystem.FileReader) and for a class of its own, and hands out a
function of a class of its own, all three named nowhere else, and checks:

  - a program that names none of the three loads, the tests answer false for
    an object of another class and the function runs
  - a program that makes objects of the two classes gets true for them, and
    false for the other of the two
  - a 'TypeOf' the program writes itself for a library class it names nowhere
    else

Each program is built at -opt s0 and s3 and runs three ways: the default, the
JIT on every call and the interpreter alone.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIBRARY = """bundle TypeOfLib {
  class Quiet {
    function : Twice(x : Int) ~ Int {
      return x * 2;
    }
  }

  class Hidden {
    New() {
    }
  }

  class Unnamed {
    New() {
    }
  }

  class Probe {
    function : IsReader(x : System.Base) ~ Bool {
      return x->TypeOf(System.IO.Filesystem.FileReader);
    }

    function : IsHidden(x : System.Base) ~ Bool {
      return x->TypeOf(Hidden);
    }

    function : IsString(x : System.Base) ~ Bool {
      return x->TypeOf(System.String);
    }

    function : Doubler() ~ (Int) ~ Int {
      return Quiet->Twice(Int) ~ Int;
    }
  }
}
"""

# names none of FileReader, Hidden and Quiet
UNNAMED = """use TypeOfLib;

class User {
  function : Main(args : String[]) ~ Nil {
    Probe->IsReader("abc")->PrintLine();
    Probe->IsHidden("abc")->PrintLine();
    Probe->IsString("abc")->PrintLine();
    twice := Probe->Doubler();
    twice(21)->PrintLine();
    text : System.Base := "abc";
    text->TypeOf(Unnamed)->PrintLine();
  }
}
"""

UNNAMED_EXPECTED = ["false", "false", "true", "42", "false"]

# makes an object of each class the library tests for
NAMED = """use TypeOfLib;
use System.IO.Filesystem;

class User {
  function : Main(args : String[]) ~ Nil {
    reader := FileReader->New("no-such-file-for-check-lib-typeof");
    hidden := Hidden->New();
    Probe->IsReader(reader)->PrintLine();
    Probe->IsHidden(reader)->PrintLine();
    Probe->IsReader(hidden)->PrintLine();
    Probe->IsHidden(hidden)->PrintLine();
    reader->Close();
    twice := Probe->Doubler();
    twice(4)->PrintLine();
  }
}
"""

NAMED_EXPECTED = ["true", "false", "false", "true", "8"]

MODES = [("default", {}), ("JIT on every call", {"OBJECK_JIT_THRESHOLD": "1"}),
         ("interpreter", {"OBJECK_JIT_DISABLE": "1"})]


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def describe(code):
    if code < 0:
        return "died on signal %d" % -code
    return "exit %d" % code


def run(argv, cwd, env, what):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT,
                              stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    out = proc.stdout.decode("utf-8", "replace").strip()
    if proc.returncode != 0:
        fail("%s %s\n%s" % (what, describe(proc.returncode), out))
    return out


def non_empty(path, what):
    if not os.path.isfile(path) or os.path.getsize(path) == 0:
        fail("%s produced no %s" % (what, os.path.basename(path)))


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

    with tempfile.TemporaryDirectory() as work:
        # obc resolves -lib against OBJECK_LIB_PATH, so the generated library
        # goes into a private copy of lib/ rather than the real deploy tree.
        private_lib = os.path.join(work, "lib")
        os.mkdir(private_lib)
        for name in os.listdir(lib_dir):
            if name.endswith(".obl") or name == "configobjk.ini":
                with open(os.path.join(lib_dir, name), "rb") as src:
                    with open(os.path.join(private_lib, name), "wb") as dst:
                        dst.write(src.read())

        env = dict(os.environ)
        env["OBJECK_LIB_PATH"] = private_lib
        env.pop("OBJECK_JIT_THRESHOLD", None)
        env.pop("OBJECK_JIT_DISABLE", None)

        sources = (("typeof_lib.obs", LIBRARY), ("unnamed.obs", UNNAMED), ("named.obs", NAMED))
        for name, text in sources:
            with open(os.path.join(work, name), "w") as handle:
                handle.write(text)

        lib_obl = os.path.join(private_lib, "typeof_lib.obl")
        run([obc, "-src", "typeof_lib.obs", "-tar", "lib", "-opt", "s3", "-dest", lib_obl],
            work, env, "library build")
        non_empty(lib_obl, "library build")

        for name, expected in (("unnamed", UNNAMED_EXPECTED), ("named", NAMED_EXPECTED)):
            for opt in ("s0", "s3"):
                what = "'%s' (-opt %s)" % (name, opt)
                prog_obe = os.path.join(work, "%s_%s.obe" % (name, opt))
                run([obc, "-src", name + ".obs", "-lib", "typeof_lib", "-opt", opt, "-dest", prog_obe],
                    work, env, "program build of %s" % what)
                non_empty(prog_obe, "program build of %s" % what)

                for mode, extra in MODES:
                    mode_env = dict(env)
                    mode_env.update(extra)
                    out = run([obr, prog_obe], work, mode_env, "program run of %s, %s" % (what, mode))
                    lines = [l.strip() for l in out.splitlines() if l.strip()]
                    if lines != expected:
                        fail("wrong output of %s, %s\n  expected: %s\n  got:      %s" % (what, mode, expected, lines))

    print("PASS: a library class reached only through TypeOf or a function value (two programs, two opt levels, three modes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
