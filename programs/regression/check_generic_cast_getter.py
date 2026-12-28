#!/usr/bin/env python3
"""
A getter or setter that casts to a type parameter loads and runs at every
optimization level, in one program and across a library.

Usage: check_generic_cast_getter.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory and copied to a private one, where this
builds a library of its own.

The regression suite compiles generic_cast_getter_inline.obs once, at -opt s3.
The getter/setter pass that broke it runs from s1, the method inliner from s3,
and a library's getters are put in place of their calls in the program that
uses them, so this runs what one compile cannot:

  1. generic_cast_getter_inline.obs, by default and at -opt s0, s1, s2 and s3,
     each image with the default JIT and with --jit=1. Every run exits 0 and
     prints the same lines; s0, which runs neither pass, is the reference.

  2. The same classes as a library and the same Main as a program that uses
     it, at the same levels and modes. The getter's cast reaches the program
     as a mark in the library ('x'); without the mark, or without the pass
     reading it, the program compiles and does not load.

  3. generic_cast_getter_narrowing.obs, the rule the loader's refusal is for:
     a plain getter is still put in place of its call, and storing its Animal
     to a Dog is checked when it runs. At every level and in both modes the
     program ends with status 1 and "Invalid object cast: 'Cat' to 'Dog'", and
     never prints the line after it.

Things that would let a broken check pass, each of which fails here:
  - levels that are all one build: the s0 and s1 images of (1) must differ;
  - a fixture with no checks: the reference output must hold the final PASS
    line and at least ten checks.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 300
LEVELS = (("default", []), ("s0", ["-opt", "s0"]), ("s1", ["-opt", "s1"]), ("s2", ["-opt", "s2"]),
          ("s3", ["-opt", "s3"]))
MODES = (("default JIT", []), ("--jit=1", ["--jit=1"]))
FINAL = "PASS: a getter or setter that casts to a type parameter stays a call"
REFUSED = "Invalid object cast: 'Cat' to 'Dog'"
SPLIT = "class Test {"


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def run(argv, cwd, env, what):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    return proc.returncode, proc.stdout.decode("utf-8", "replace").replace("\r\n", "\n").rstrip()


def compile_to(obc, args, dest, cwd, env, what):
    code, out = run([obc] + args + ["-dest", dest], cwd, env, what)
    path = os.path.join(cwd, dest)
    if code != 0 or not os.path.isfile(path) or os.path.getsize(path) == 0:
        fail("%s did not compile (exit %d)\n%s" % (what, code, out))
    return path


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2

    here = os.path.dirname(os.path.abspath(__file__))
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for path in (obc, obr):
        if not os.path.isfile(path):
            fail("no %s" % path)
    if not os.path.isdir(lib_dir):
        fail("no library directory at %s" % lib_dir)

    with open(os.path.join(here, "generic_cast_getter_inline.obs"), encoding="utf-8-sig") as src:
        fixture = src.read()
    with open(os.path.join(here, "generic_cast_getter_narrowing.obs"), encoding="utf-8-sig") as src:
        narrowing = src.read()
    if fixture.count("\n" + SPLIT) != 1:
        fail("generic_cast_getter_inline.obs no longer has one '%s' to split a library at" % SPLIT)
    classes, test = fixture.split("\n" + SPLIT)
    # the header comment stays with the library; the bundle starts after it
    head, classes = classes.split("~#", 1)
    library = "%s~#\nbundle CastGetterLib {\n%s\n}\n" % (head, classes)
    program = "use CastGetterLib;\n\n%s%s" % (SPLIT, test)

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

        sources = {"one.obs": fixture, "castgetterlib.obs": library, "user.obs": program, "narrow.obs": narrowing}
        for name, text in sources.items():
            with open(os.path.join(work, name), "w", encoding="utf-8", newline="\n") as out:
                out.write(text)

        compile_to(obc, ["-src", "castgetterlib.obs", "-tar", "lib"], os.path.join("lib", "castgetterlib.obl"), work,
                   env, "the library")

        runs = 0
        reference = None
        images = {}
        for what, args in (("one program", ["-src", "one.obs"]),
                           ("across a library", ["-src", "user.obs", "-lib", "castgetterlib"])):
            for level, opt in LEVELS:
                dest = "%s_%s.obe" % (args[1][:-4], level)
                image = compile_to(obc, args + opt, dest, work, env, "%s at %s" % (what, level))
                with open(image, "rb") as built:
                    images[(what, level)] = built.read()
                for mode, vm_args in MODES:
                    label = "%s, %s, %s" % (what, level, mode)
                    code, out = run([obr] + vm_args + [dest], work, env, label)
                    if code != 0:
                        fail("%s: exit %d\n%s" % (label, code, out))
                    if reference is None:
                        reference = out
                    if out != reference:
                        fail("%s: output differs from the first run\n--- first\n%s\n--- this\n%s" %
                             (label, reference, out))
                    runs += 1

        lines = reference.split("\n")
        checks = [line for line in lines if line.startswith("  PASS: ")]
        if lines[-1] != FINAL or len(checks) < 10 or "FAIL" in reference:
            fail("the fixture's output is not its %d checks and the final line\n%s" % (len(checks), reference))
        if images[("one program", "s0")] == images[("one program", "s1")]:
            fail("the -opt s0 and -opt s1 images are the same: the levels were not built")

        refused = 0
        for level, opt in LEVELS:
            dest = "narrow_%s.obe" % level
            compile_to(obc, ["-src", "narrow.obs"] + opt, dest, work, env, "the narrowing at %s" % level)
            for mode, vm_args in MODES:
                label = "the narrowing, %s, %s" % (level, mode)
                code, out = run([obr] + vm_args + [dest], work, env, label)
                if code != 1 or REFUSED not in out or "woof" in out or "not refused" in out:
                    fail("%s: expected exit 1 and \"%s\", got exit %d\n%s" % (label, REFUSED, code, out))
                refused += 1

    print("PASS: a getter or setter that casts to a type parameter stays a call "
          "(%d runs of %d checks, %d refused narrowings)" % (runs, len(checks), refused))
    return 0


if __name__ == "__main__":
    sys.exit(main())
