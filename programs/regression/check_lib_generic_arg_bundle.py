#!/usr/bin/env python3
"""
A library's type arguments name the classes its own source named.

Usage: check_lib_generic_arg_bundle.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_generic_chain.py does.

A method's signature was written into the library with its type arguments as
the source spelled them: 'GetToolCalls() ~ Vector<ToolCall>' in bundle Two was
'o.Collection.Vector<ToolCall>', though the class the argument belongs to was
written by its full name. A library does not record the bundles its source
used, so a program resolved 'ToolCall' through its OWN uses. With 'use One'
and One's ToolCall in reach, the elements of Two's vector were typed as
One.ToolCall: the compiler bound One's methods to Two's objects and the
program failed to compile or, where the two classes had a method of one name,
compiled and failed the loader's check ("a value stored to a local declared of
another type"). The same held for a parameter ('Sum(calls : Vector<ToolCall>)'
refused a Vector<Two.ToolCall>), for an override of a library's virtual
method, and for a library whose type argument is another library's class.

Four libraries: One and Two each declare ToolCall; Three returns and takes
Two's through its own 'use Two'; Four has an alias and a function with a type
argument in the return. The program uses One and reaches the rest by full
name. Also covered: an alias with a type argument read from its library (its
arguments were written in a form no reader took apart), and a reference to a
function whose return has a type argument, which must match and, with another
argument, must be refused. Each program runs three ways: the default, the JIT
on every call and the interpreter alone.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIB_ONE = r'''use Collection;

bundle One {
  class ToolCall {
    @name : String;

    New(name : String) {
      @name := name;
    }

    method : public : GetArguments() ~ String {
      return "one:{$@name}";
    }
  }

  class Reply {
    @calls : Vector<ToolCall>;

    New() {
      @calls := Vector->New()<ToolCall>;
      @calls->AddBack(ToolCall->New("a"));
    }

    method : public : GetToolCalls() ~ Vector<ToolCall> {
      return @calls;
    }

    function : Count(calls : Vector<ToolCall>) ~ Int {
      return calls->Size();
    }
  }
}
'''

LIB_TWO = r'''use Collection;

bundle Two {
  class ToolCall {
    @id : Int;

    New(id : Int) {
      @id := id;
    }

    method : public : GetArguments() ~ IntRef {
      return IntRef->New(@id * 2);
    }
  }

  class Reply {
    @calls : Vector<ToolCall>;

    New() {
      @calls := Vector->New()<ToolCall>;
      @calls->AddBack(ToolCall->New(21));
      @calls->AddBack(ToolCall->New(4));
    }

    method : public : GetToolCalls() ~ Vector<ToolCall> {
      return @calls;
    }

    method : public : GetByName() ~ Map<String, Vector<ToolCall>> {
      by_name := Map->New()<String, Vector<ToolCall>>;
      by_name->Insert("all", @calls);
      return by_name;
    }

    function : Sum(calls : Vector<ToolCall>) ~ Int {
      sum := 0;
      each(i : calls) {
        sum += calls->Get(i)->GetArguments()->Get();
      };
      return sum;
    }

    method : public : Each(visit : (ToolCall) ~ Nil) ~ Nil {
      each(i : @calls) {
        visit(@calls->Get(i));
      };
    }

    method : public : Apply(pick : (Vector<ToolCall>) ~ ToolCall) ~ ToolCall {
      return pick(@calls);
    }
  }

  class Sink {
    @total : Int;

    New() {
      @total := 0;
    }

    method : public : virtual : Take(calls : Vector<ToolCall>) ~ Nil;

    method : public : Feed(reply : Reply) ~ Sink {
      Take(reply->GetToolCalls());
      return @self;
    }

    method : public : Add(n : Int) ~ Nil {
      @total += n;
    }

    method : public : Total() ~ Int {
      return @total;
    }
  }
}
'''

LIB_THREE = r'''use Collection;
use Two;

bundle Three {
  class Relay {
    function : Calls() ~ Vector<ToolCall> {
      return Two.Reply->New()->GetToolCalls();
    }

    function : Total(calls : Vector<ToolCall>) ~ Int {
      return Two.Reply->Sum(calls);
    }
  }
}
'''

LIB_FOUR = r'''use Collection;

bundle Four {
  class ToolCall {
    New() {}
    method : public : GetArguments() ~ IntRef {
      return IntRef->New(11);
    }
  }

  alias Funcs {
    Make : (Int) ~ Vector<ToolCall>
  }

  class Maker {
    function : Make(n : Int) ~ Vector<ToolCall> {
      v := Vector->New()<ToolCall>;
      each(i : n) {
        v->AddBack(ToolCall->New());
      };
      return v;
    }
  }
}
'''

LOADER = r'''use Collection;
use One;

class Loader {
  function : Main(args : String[]) ~ Nil {
    # typed as One.ToolCall, this compiled and then failed the loader's check
    reply : Two.Reply := Two.Reply->New();
    made := reply->GetToolCalls();
    count := 0;
    each(i : made) {
      given := made->Get(i)->GetArguments();
      count += 1;
    };
    count->PrintLine();
  }
}
'''

USER = r'''use Collection;
use One;

class Summer from Two.Sink {
  New() {
    Parent();
  }

  method : public : Take(calls : Vector<Two.ToolCall>) ~ Nil {
    each(i : calls) {
      Add(calls->Get(i)->GetArguments()->Get());
    };
  }
}

class User {
  function : Main(args : String[]) ~ Nil {
    reply : Two.Reply := Two.Reply->New();
    made := reply->GetToolCalls();
    each(i : made) {
      given := made->Get(i)->GetArguments();
      given->Get()->PrintLine();
    };

    Two.Reply->Sum(made)->PrintLine();
    Two.Reply->Sum(reply->GetToolCalls())->PrintLine();

    typed : Vector<Two.ToolCall> := reply->GetToolCalls();
    typed->Size()->PrintLine();

    nested := reply->GetByName();
    nested->Find("all")->Get(1)->GetArguments()->Get()->PrintLine();

    Three.Relay->Calls()->Get(0)->GetArguments()->Get()->PrintLine();
    Three.Relay->Total(made)->PrintLine();

    Summer->New()->Feed(reply)->Total()->PrintLine();

    mine := Reply->New()->GetToolCalls();
    mine->Get(0)->GetArguments()->PrintLine();
    Reply->Count(mine)->PrintLine();
  }
}
'''

ALIAS_USER = r'''use Collection;
use One;

class AliasUser {
  function : Make(n : Int) ~ Vector<Four.ToolCall> {
    return Four.Maker->Make(n + 1);
  }

  function : Main(args : String[]) ~ Nil {
    # an alias with a type argument, read from its library
    m : \Four.Funcs->Make := Four.Maker->Make(Int) ~ Vector<Four.ToolCall>;
    made := m(2);
    made->Size()->PrintLine();
    made->Get(0)->GetArguments()->Get()->PrintLine();

    # a reference to a function whose return has a type argument
    f : (Int) ~ Vector<Four.ToolCall> := AliasUser->Make(Int) ~ Vector<Four.ToolCall>;
    f(2)->Size()->PrintLine();
  }
}
'''

BAD_REF = r'''use Collection;

class BadRef {
  function : Make(n : Int) ~ Vector<Four.ToolCall> {
    return Four.Maker->Make(n);
  }

  function : Main(args : String[]) ~ Nil {
    f : (Int) ~ Vector<One.ToolCall> := BadRef->Make(Int) ~ Vector<One.ToolCall>;
    f(2)->Size()->PrintLine();
  }
}
'''

LIBRARIES = [("argone", LIB_ONE, "collect"), ("argtwo", LIB_TWO, "collect"),
             ("argthree", LIB_THREE, "collect,argtwo"), ("argfour", LIB_FOUR, "collect")]

ALL_LIBS = "collect,argone,argtwo,argthree,argfour"

PROGRAMS = [("loader", LOADER, ALL_LIBS, ["2"]),
            ("user", USER, ALL_LIBS, ["42", "8", "50", "50", "2", "8", "42", "50", "50", "one:a", "1"]),
            ("alias_user", ALIAS_USER, ALL_LIBS, ["2", "11", "3"])]

REFUSED = [("bad_ref", BAD_REF, ALL_LIBS, "Mismatch function return types")]

PASS = "PASS: a library's type arguments name its own classes, whatever the program uses (three modes)"


MODES = [("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])]


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def describe(code):
    if code < 0:
        return "died on signal %d" % -code
    return "exit %d" % code


def run(argv, cwd, env, what, expect_ok=True):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT,
                              stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    out = proc.stdout.decode("utf-8", "replace").strip()
    if expect_ok and proc.returncode != 0:
        fail("%s %s\n%s" % (what, describe(proc.returncode), out))
    if not expect_ok and proc.returncode <= 0:
        fail("%s should have failed to compile, got %s\n%s" % (what, describe(proc.returncode), out))
    return out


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
        # obc resolves -lib against OBJECK_LIB_PATH, so the generated libraries
        # go into a private copy of lib/ rather than the real deploy tree.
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

        for name, text, libs in LIBRARIES:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            lib_obl = os.path.join(private_lib, name + ".obl")
            run([obc, "-src", path, "-tar", "lib", "-lib", libs, "-dest", lib_obl], work, env, "library build (%s)" % name)
            if not os.path.isfile(lib_obl) or os.path.getsize(lib_obl) == 0:
                fail("library build (%s) produced no %s.obl" % (name, name))

        for name, text, libs, expected in PROGRAMS:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            prog_obe = os.path.join(work, name + ".obe")
            run([obc, "-src", path, "-lib", libs, "-dest", prog_obe], work, env, "program build (%s)" % name)
            if not os.path.isfile(prog_obe) or os.path.getsize(prog_obe) == 0:
                fail("program build (%s) produced no %s.obe" % (name, name))
            for mode, flags in MODES:
                out = run([obr] + flags + [prog_obe], work, env, "program run (%s, %s)" % (name, mode))
                lines = [l.strip() for l in out.splitlines() if l.strip()]
                if lines != expected:
                    fail("wrong output (%s, %s)\n  expected: %s\n  got:      %s" % (name, mode, expected, lines))

        for name, text, libs, message in REFUSED:
            path = os.path.join(work, name + ".obs")
            with open(path, "w", newline="\n") as handle:
                handle.write(text)
            out = run([obc, "-src", path, "-lib", libs, "-dest", os.path.join(work, name + ".obe")], work, env,
                      "program build (%s)" % name, expect_ok=False)
            if message not in out:
                fail("%s: expected '%s'\n%s" % (name, message, out))

    print(PASS)
    return 0


if __name__ == "__main__":
    sys.exit(main())
