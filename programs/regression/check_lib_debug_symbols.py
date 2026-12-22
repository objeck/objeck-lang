#!/usr/bin/env python3
"""
A library built with `-debug` can be linked and run.

Usage: check_lib_debug_symbols.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_array_copy.py does.

`obc -tar lib -debug` writes a line number into every instruction of the .obl,
after the type byte (IntermediateInstruction::Write). The .obl reader
(Library::LoadStatements) read the line number FIRST and the type second. For a
library built without -debug there is no line number and the order does not
matter, which is why every shipped library and every test passed. For a debug
library the reader took the type byte for part of the line number and the first
byte of the line number for the type: the build of the consuming program
reported success and wrote a program whose library methods were scrambled, and
the VM refused it at load ("the method can run past its last instruction"). Both
-opt levels fail, but differently: at s3 the library's instructions are inlined
into the caller, at s0 they are copied unchanged.

A debug library also marks the Bool among its declarations (BOOL_PARM_MARK), for
the debugger, and only a debug library or program is read with the mark in mind.
The reader took it off a method's declarations and left it on those of classes
and instances, so a class deriving from a debug library's class copied it into a
program built without -debug, which the VM refused. The BOOLS programs below
take a Bool through every place the compiler copies a declaration from a
library: an inherited field (from one class up and from two), a class variable,
parameters and locals (called, inlined, and overridden), an interface, a generic
class, a closure's captured variable, and a Bool array. Each is built with and
without -debug.

This builds a debug library with a loop, a branch and a call, links a program
against it and runs it. Three things would let a broken check pass silently, and
each one fails here:
- obc "succeeding" by crashing: every invocation's return code is checked, and a
  negative code (a signal on POSIX) is named as such.
- a missing output file read as success: the .obl and the .obe must exist and be
  non-empty before the next step runs.
- the program running but computing nothing: its exact stdout must match.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIBRARY = """class DebugLib {
  function : Sum(n : Int) ~ Int {
    total := 0;
    for(i := 1; i <= n; i += 1;) {
      total += i;
    };
    return total;
  }

  function : Pick(a : Int, b : Int) ~ Int {
    if(a > b) {
      return a - b;
    };

    return b * 2;
  }
}
"""

PROGRAM = """class User {
  function : Main(args : String[]) ~ Nil {
    a := DebugLib->Sum(10);
    b := DebugLib->Pick(9, 4);
    c := DebugLib->Pick(3, 4);
    "sum={$a} pick={$b},{$c}"->PrintLine();
  }
}
"""

BOOL_LIBRARY = """interface Switch {
  method : virtual : public : Turn(on : Bool) ~ Bool;
}

class BoolBase {
  @flag : Bool;
  @count : Int;
  @ratio : Float;
  @flags : Bool[];
  @last : static : Bool;
  @uses : static : Int;

  New() {
    @flag := true;
    @count := 7;
    @ratio := 2.5;
    @flags := Bool->New[2];
    @flags[1] := true;
  }

  method : public : GetFlag() ~ Bool { return @flag; }
  method : public : SetFlag(flag : Bool) ~ Nil { @flag := flag; @last := flag; @uses += 1; }
  method : public : GetCount() ~ Int { return @count; }
  method : public : GetRatio() ~ Float { return @ratio; }
  method : public : Second() ~ Bool { return @flags[1]; }
  method : virtual : public : Ask(q : Bool, n : Int) ~ Bool;
  function : Last() ~ Bool { return @last; }
  function : Uses() ~ Int { return @uses; }

  function : Mix(a : Bool, n : Int, b : Bool) ~ Int {
    both := a & b;
    either := a | b;
    total := n;
    if(both) { total += 100; };
    if(either) { total += 10; };
    return total;
  }
}

class Middle from BoolBase {
  @mine : Bool;
  New() { Parent(); @mine := false; }
  method : public : Mine() ~ Bool { return @mine; }
  method : public : Ask(q : Bool, n : Int) ~ Bool { return q; }
}

class Lamp implements Switch {
  @lit : Bool;
  New() { @lit := false; }
  method : public : Turn(on : Bool) ~ Bool { was := @lit; @lit := on; return was; }
}

class Pair<T> {
  @item : T;
  @seen : Bool;
  New(item : T) { @item := item; @seen := false; }
  method : public : Get() ~ T { @seen := true; return @item; }
  method : public : Seen() ~ Bool { return @seen; }
}

class Maker {
  function : Gate(open : Bool) ~ FuncRef<IntRef> {
    f := \\() ~ IntRef : () => { n := open ? 1 : 0; return IntRef->New(n); };
    return FuncRef->New(f)<IntRef>;
  }
}
"""

BOOL_PROGRAM = """class Derived from BoolBase {
  @extra : Bool;
  @tail : Int;
  New() { Parent(); @extra := true; @tail := 9; }
  method : public : Ask(q : Bool, n : Int) ~ Bool { r := q & @extra; return r & n > 1; }
  method : public : Tail() ~ Int { return @tail; }
}

class Lower from Middle {
  @own : Bool;
  New() { Parent(); @own := true; }
  method : public : Ask(q : Bool, n : Int) ~ Bool { return q <> @own; }
}

class Dimmer implements Switch {
  @on : Bool;
  New() { @on := true; }
  method : public : Turn(on : Bool) ~ Bool { was := @on; @on := on; return was; }
}

class User {
  function : Main(args : String[]) ~ Nil {
    d := Derived->New();
    a := d->GetFlag(); b := d->GetCount(); c := d->GetRatio(); e := d->Tail(); f := d->Second();
    "derived {$a} {$b} {$c} {$e} {$f}"->PrintLine();
    d->SetFlag(false);
    a := d->GetFlag(); f := BoolBase->Last(); b := BoolBase->Uses();
    "set {$a} {$f} {$b}"->PrintLine();
    d->SetFlag(true);
    a := d->GetFlag(); f := BoolBase->Last(); b := BoolBase->Uses(); e := d->Tail();
    "set {$a} {$f} {$b} {$e}"->PrintLine();
    a := d->Ask(true, 2); f := d->Ask(false, 2);
    "ask {$a} {$f}"->PrintLine();

    l := Lower->New();
    a := l->GetFlag(); f := l->Mine(); g := l->Ask(true, 1); b := l->GetCount();
    "lower {$a} {$f} {$g} {$b}"->PrintLine();

    b := BoolBase->Mix(true, 1, true); e := BoolBase->Mix(true, 2, false); h := BoolBase->Mix(false, 3, false);
    "mix {$b} {$e} {$h}"->PrintLine();

    switches := Switch->New[2];
    switches[0] := Lamp->New();
    switches[1] := Dimmer->New();
    each(i : switches) {
      s := switches[i];
      a := s->Turn(true); f := s->Turn(false);
      "turn {$a} {$f}"->PrintLine();
    };

    p := Pair->New("item")<String>;
    a := p->Seen(); t := p->Get(); f := p->Seen();
    "pair {$a} {$t} {$f}"->PrintLine();
    q := Pair->New(BoolRef->New(true))<BoolRef>;
    a := q->Get()->Get(); f := q->Seen();
    "pair {$a} {$f}"->PrintLine();

    gate := Maker->Gate(true)->Get();
    v := gate()->Get();
    gate := Maker->Gate(false)->Get();
    w := gate()->Get();
    "gate {$v} {$w}"->PrintLine();
  }
}
"""

BOOL_EXPECTED = [
    "derived true 7 2.500000 9 true",
    "set false false 1",
    "set true true 2 9",
    "ask true false",
    "lower true false false 7",
    "mix 111 12 3",
    "turn false true",
    "turn true true",
    "pair false item true",
    "pair true true",
    "gate 1 0",
]

# 1+..+10 = 55; Pick(9,4) = 5; Pick(3,4) = 8
EXPECTED = ["sum=55 pick=5,8"]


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
            if name.endswith(".obl"):
                with open(os.path.join(lib_dir, name), "rb") as src:
                    with open(os.path.join(private_lib, name), "wb") as dst:
                        dst.write(src.read())

        env = dict(os.environ)
        env["OBJECK_LIB_PATH"] = private_lib

        lib_src = os.path.join(work, "debuglib.obs")
        prog_src = os.path.join(work, "user.obs")
        with open(lib_src, "w") as handle:
            handle.write(LIBRARY)
        with open(prog_src, "w") as handle:
            handle.write(PROGRAM)

        bool_src = os.path.join(work, "boollib.obs")
        bool_prog = os.path.join(work, "booluser.obs")
        with open(bool_src, "w") as handle:
            handle.write(BOOL_LIBRARY)
        with open(bool_prog, "w") as handle:
            handle.write(BOOL_PROGRAM)

        # Distinct names per level, so a file left by the first round cannot
        # stand in for one the second round failed to write.
        for opt in ("s3", "s0"):
            lib_name = "debuglib_" + opt
            lib_obl = os.path.join(private_lib, lib_name + ".obl")
            prog_obe = os.path.join(work, "user_" + opt + ".obe")
            at = " at -opt " + opt

            run([obc, "-src", lib_src, "-tar", "lib", "-debug", "-dest", lib_obl, "-opt", opt],
                work, env, "debug library build" + at)
            non_empty(lib_obl, "debug library build" + at)

            run([obc, "-src", prog_src, "-lib", lib_name, "-dest", prog_obe, "-opt", opt],
                work, env, "program build" + at)
            non_empty(prog_obe, "program build" + at)

            out = run([obr, prog_obe], work, env, "program run" + at)

            lines = [l.strip() for l in out.splitlines() if l.strip()]
            if lines != EXPECTED:
                fail("wrong output%s\n  expected: %s\n  got:      %s"
                     % (at, EXPECTED, lines))

            # the plain library is the control: whatever it does, the debug one does
            for lib_debug in (False, True):
                lib_name = "boollib_%s_%s" % (opt, "debug" if lib_debug else "plain")
                lib_obl = os.path.join(private_lib, lib_name + ".obl")
                run([obc, "-src", bool_src, "-tar", "lib", "-dest", lib_obl, "-opt", opt] + (["-debug"] if lib_debug else []),
                    work, env, "Bool library build" + at)
                non_empty(lib_obl, "Bool library build" + at)
                for prog_debug in (False, True):
                    what = " (library %s, program %s)" % ("-debug" if lib_debug else "plain", "-debug" if prog_debug else "plain")
                    prog_obe = os.path.join(work, "%s_%d.obe" % (lib_name, prog_debug))
                    run([obc, "-src", bool_prog, "-lib", lib_name, "-dest", prog_obe, "-opt", opt] + (["-debug"] if prog_debug else []),
                        work, env, "Bool program build" + at + what)
                    non_empty(prog_obe, "Bool program build" + at + what)
                    for jit in ([], ["--jit=off"]):
                        out = run([obr] + jit + [prog_obe], work, env, "Bool program run" + at + what)
                        lines = [l.strip() for l in out.splitlines() if l.strip()]
                        if lines != BOOL_EXPECTED:
                            fail("wrong output%s%s\n  expected: %s\n  got:      %s" % (at, what, BOOL_EXPECTED, lines))

    print("PASS: a library built with -debug links and runs, its Bool declarations too (-opt s3 and s0)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
