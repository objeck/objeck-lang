#!/usr/bin/env python3
"""
A function type whose parameter or return has a type argument.

Usage: check_lib_function_type_args.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_generic_chain.py does.

No lambda and no function reference satisfied '(Vector<Thing>) ~ Thing':
"Undefined function/method call: '#{L0}#(..)'" for a lambda, the function's
name for a reference. A function type is matched to a method by the text of
its signature, and a signature has a parameter's type arguments
('o.Collection.Vector<Thing>'). The analyzer wrote that text without them for
a function type, dropped them from the reference it makes to a lambda's own
method, and wrote a reference's as the source spelled them, '|Thing'.

One program, held three ways (a lambda, a function reference, a variable of
the function type): a type argument in the parameter, in the return, in one
of two parameters, nested, and two arguments ('Map<String, Vector<Thing>>').
The same function types declared by a library's methods are given lambdas and
references written in the program. So is a generic class's own type parameter
as the argument, '(Vector<T>) ~ T' on a Box<Thing>, for a class of the program
and one of the library. Each runs the default, the JIT on every
call and the interpreter alone.

A function of other type arguments is still refused: as an argument, where
no method takes it, and in a variable, where it was taken before ('(Int) ~
Vector<Thing>' held a function returning Vector<Odd>).
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIBRARY = r'''use Collection;

bundle FnLib {
  class Item {
    @id : Int;

    New(id : Int) {
      @id := id;
    }

    method : public : Id() ~ Int {
      return @id;
    }
  }

  class Other {
    New() {
    }
  }

  class Shelf {
    @items : Vector<Item>;

    New() {
      @items := Vector->New()<Item>;
      @items->AddBack(Item->New(3));
      @items->AddBack(Item->New(9));
      @items->AddBack(Item->New(4));
    }

    # a type argument in the parameter
    method : public : Pick(pick : (Vector<Item>) ~ Item) ~ Item {
      return pick(@items);
    }

    # in the return
    method : public : Make(make : (Int) ~ Vector<Item>) ~ Int {
      return make(2)->Size();
    }

    # two parameters, one with a type argument
    method : public : At(at : (Vector<Item>, Int) ~ Item, index : Int) ~ Item {
      return at(@items, index);
    }

    # nested, and two type arguments
    method : public : Group(group : (Vector<Item>) ~ Map<String, Vector<Item>>) ~ Map<String, Vector<Item>> {
      return group(@items);
    }

    method : public : Count(count : (Map<String, Vector<Item>>, Vector<String>) ~ Int, names : Vector<String>) ~ Int {
      by_name := Map->New()<String, Vector<Item>>;
      by_name->Insert("all", @items);
      return count(by_name, names);
    }

    function : First(items : Vector<Item>) ~ Item {
      return items->Get(0);
    }
  }

  # a generic class: its own type parameter as the type argument
  class Crate<T> {
    @items : Vector<T>;

    New() {
      @items := Vector->New()<T>;
    }

    method : public : Add(item : T) ~ Crate<T> {
      @items->AddBack(item);
      return @self;
    }

    method : public : Pick(pick : (Vector<T>) ~ T) ~ T {
      return pick(@items);
    }

    method : public : Spread(spread : (T) ~ Vector<T>) ~ Int {
      return spread(@items->Get(0))->Size();
    }

    method : public : Count(count : (Map<String, Vector<T>>, Int) ~ Int) ~ Int {
      by_name := Map->New()<String, Vector<T>>;
      by_name->Insert("all", @items);
      return count(by_name, 10);
    }
  }
}
'''

USER = r'''use Collection;
use FnLib;

class Thing {
  @id : Int;

  New(id : Int) {
    @id := id;
  }

  method : public : Id() ~ Int {
    return @id;
  }
}

class Box<T> {
  @items : Vector<T>;

  New() {
    @items := Vector->New()<T>;
  }

  method : public : Add(item : T) ~ Box<T> {
    @items->AddBack(item);
    return @self;
  }

  method : public : Pick(pick : (Vector<T>) ~ T) ~ T {
    return pick(@items);
  }

  method : public : Spread(spread : (T) ~ Vector<T>) ~ Int {
    return spread(@items->Get(0))->Size();
  }

  method : public : Count(count : (Map<String, Vector<T>>, Int) ~ Int) ~ Int {
    by_name := Map->New()<String, Vector<T>>;
    by_name->Insert("all", @items);
    return count(by_name, 10);
  }
}

class FnUser {
  function : Pick(v : Vector<Thing>, pick : (Vector<Thing>) ~ Thing) ~ Thing {
    return pick(v);
  }

  function : Make(n : Int, make : (Int) ~ Vector<Thing>) ~ Vector<Thing> {
    return make(n);
  }

  function : At(v : Vector<Thing>, i : Int, at : (Vector<Thing>, Int) ~ Thing) ~ Thing {
    return at(v, i);
  }

  function : Group(v : Vector<Thing>, group : (Vector<Thing>) ~ Map<String, Vector<Thing>>) ~ Map<String, Vector<Thing>> {
    return group(v);
  }

  function : Count(m : Map<String, Vector<Thing>>, names : Vector<String>, count : (Map<String, Vector<Thing>>, Vector<String>) ~ Int) ~ Int {
    return count(m, names);
  }

  function : First(v : Vector<Thing>) ~ Thing {
    return v->Get(0);
  }

  function : Last(v : Vector<Thing>) ~ Thing {
    return v->Get(v->Size() - 1);
  }

  function : Build(n : Int) ~ Vector<Thing> {
    out := Vector->New()<Thing>;
    each(i : n) {
      out->AddBack(Thing->New(i + 10));
    };
    return out;
  }

  function : Nth(v : Vector<Thing>, i : Int) ~ Thing {
    return v->Get(i);
  }

  function : ByName(v : Vector<Thing>) ~ Map<String, Vector<Thing>> {
    out := Map->New()<String, Vector<Thing>>;
    out->Insert("all", v);
    return out;
  }

  function : Found(m : Map<String, Vector<Thing>>, names : Vector<String>) ~ Int {
    found := 0;
    each(i : names) {
      if(m->Has(names->Get(i))) {
        found += m->Find(names->Get(i))->Size();
      };
    };
    return found;
  }

  function : LibItems(n : Int) ~ Vector<Item> {
    out := Vector->New()<Item>;
    each(i : n) {
      out->AddBack(Item->New(i));
    };
    return out;
  }

  function : LibNth(items : Vector<Item>, i : Int) ~ Item {
    return items->Get(i);
  }

  function : Main(args : String[]) ~ Nil {
    v := Vector->New()<Thing>;
    v->AddBack(Thing->New(7));
    v->AddBack(Thing->New(8));
    names := Vector->New()<String>;
    names->AddBack("all");
    names->AddBack("none");

    # lambdas
    a := Pick(v, \(Vector<Thing>) ~ Thing : (w) => w->Get(1));
    "l1 {$a->Id()}"->PrintLine();
    b := Make(3, \(Int) ~ Vector<Thing> : (n) => FnUser->Build(n));
    "l2 {$b->Size()} {$b->Get(2)->Id()}"->PrintLine();
    c := At(v, 0, \(Vector<Thing>, Int) ~ Thing : (w, i) => w->Get(i));
    "l3 {$c->Id()}"->PrintLine();
    d := Group(v, \(Vector<Thing>) ~ Map<String, Vector<Thing>> : (w) => FnUser->ByName(w));
    all := d->Find("all");
    "l4 {$all->Size()}"->PrintLine();
    e := Count(d, names, \(Map<String, Vector<Thing>>, Vector<String>) ~ Int : (m, n) => m->Size() + n->Size());
    "l5 {$e}"->PrintLine();

    # function references
    f := Pick(v, FnUser->First(Vector<Thing>) ~ Thing);
    "r1 {$f->Id()}"->PrintLine();
    g := Make(2, FnUser->Build(Int) ~ Vector<Thing>);
    "r2 {$g->Size()} {$g->Get(1)->Id()}"->PrintLine();
    h := At(v, 1, FnUser->Nth(Vector<Thing>, Int) ~ Thing);
    "r3 {$h->Id()}"->PrintLine();
    i := Group(v, FnUser->ByName(Vector<Thing>) ~ Map<String, Vector<Thing>>);
    all := i->Find("all");
    "r4 {$all->Get(0)->Id()}"->PrintLine();
    j := Count(i, names, FnUser->Found(Map<String, Vector<Thing>>, Vector<String>) ~ Int);
    "r5 {$j}"->PrintLine();

    # held in a variable
    pick : (Vector<Thing>) ~ Thing := \(Vector<Thing>) ~ Thing : (w) => w->Get(0);
    k := pick(v);
    "v1 {$k->Id()}"->PrintLine();
    pick := FnUser->Last(Vector<Thing>) ~ Thing;
    k := pick(v);
    "v2 {$k->Id()}"->PrintLine();
    group : (Vector<Thing>) ~ Map<String, Vector<Thing>> := FnUser->ByName(Vector<Thing>) ~ Map<String, Vector<Thing>>;
    "v3 {$group(v)->Size()}"->PrintLine();

    # the function type is a library method's; the lambda is written here
    shelf := Shelf->New();
    m := shelf->Pick(\(Vector<Item>) ~ Item : (w) => w->Get(1));
    "x1 {$m->Id()}"->PrintLine();
    n := shelf->Make(\(Int) ~ Vector<Item> : (n) => FnUser->LibItems(n));
    "x2 {$n}"->PrintLine();
    o := shelf->At(\(Vector<Item>, Int) ~ Item : (w, i) => w->Get(i), 2);
    "x3 {$o->Id()}"->PrintLine();
    p := shelf->Group(\(Vector<Item>) ~ Map<String, Vector<Item>> : (w) => {
      out := Map->New()<String, Vector<Item>>;
      out->Insert("mine", w);
      return out;
    });
    mine := p->Find("mine");
    "x4 {$mine->Size()}"->PrintLine();
    q := shelf->Count(\(Map<String, Vector<Item>>, Vector<String>) ~ Int : (m, n) => m->Find("all")->Size() * n->Size(), names);
    "x5 {$q}"->PrintLine();
    r := shelf->Pick(Shelf->First(Vector<Item>) ~ Item);
    "x6 {$r->Id()}"->PrintLine();
    s := shelf->At(FnUser->LibNth(Vector<Item>, Int) ~ Item, 1);
    "x7 {$s->Id()}"->PrintLine();

    # a generic class's own type parameter as the type argument: the program's class
    box := Box->New()<Thing>;
    box->Add(Thing->New(21))->Add(Thing->New(22));
    t := box->Pick(\(Vector<Thing>) ~ Thing : (w) => w->Get(1));
    "g1 {$t->Id()}"->PrintLine();
    t := box->Pick(FnUser->First(Vector<Thing>) ~ Thing);
    "g2 {$t->Id()}"->PrintLine();
    u := box->Spread(\(Thing) ~ Vector<Thing> : (one) => FnUser->Build(one->Id() - 17));
    "g3 {$u}"->PrintLine();
    u := box->Count(\(Map<String, Vector<Thing>>, Int) ~ Int : (m, n) => m->Find("all")->Size() + n);
    "g4 {$u}"->PrintLine();

    # and a library's
    crate := Crate->New()<Thing>;
    crate->Add(Thing->New(31))->Add(Thing->New(32));
    t := crate->Pick(\(Vector<Thing>) ~ Thing : (w) => w->Get(1));
    "g5 {$t->Id()}"->PrintLine();
    t := crate->Pick(FnUser->First(Vector<Thing>) ~ Thing);
    "g6 {$t->Id()}"->PrintLine();
    u := crate->Spread(\(Thing) ~ Vector<Thing> : (one) => FnUser->Build(one->Id() - 28));
    "g7 {$u}"->PrintLine();
    u := crate->Count(\(Map<String, Vector<Thing>>, Int) ~ Int : (m, n) => m->Find("all")->Size() + n);
    "g8 {$u}"->PrintLine();
    items := Crate->New()<Item>;
    items->Add(Item->New(41));
    it := items->Pick(Shelf->First(Vector<Item>) ~ Item);
    "g9 {$it->Id()}"->PrintLine();
  }
}
'''

# a program around one statement that must not compile
BAD_PROGRAM = r'''use Collection;
use FnLib;

class Thing {
  New() {
  }
}

class Odd {
  New() {
  }
}

class Box<T> {
  @items : Vector<T>;

  New() {
    @items := Vector->New()<T>;
  }

  method : public : Pick(pick : (Vector<T>) ~ T) ~ T {
    return pick(@items);
  }
}

class BadFn {
  function : Pick(v : Vector<Thing>, pick : (Vector<Thing>) ~ Thing) ~ Thing {
    return pick(v);
  }

  function : Make(n : Int, make : (Int) ~ Vector<Thing>) ~ Vector<Thing> {
    return make(n);
  }

  function : Group(v : Vector<Thing>, group : (Vector<Thing>) ~ Map<String, Vector<Thing>>) ~ Map<String, Vector<Thing>> {
    return group(v);
  }

  function : First(v : Vector<Thing>) ~ Thing {
    return v->Get(0);
  }

  function : FirstOdd(v : Vector<Odd>) ~ Thing {
    return Thing->New();
  }

  function : Odds(n : Int) ~ Vector<Odd> {
    return Vector->New()<Odd>;
  }

  function : OddGroup(v : Vector<Thing>) ~ Map<String, Vector<Odd>> {
    return Map->New()<String, Vector<Odd>>;
  }

  function : Main(args : String[]) ~ Nil {
    v := Vector->New()<Thing>;
    shelf := Shelf->New();
    @CASE@
  }
}
'''

# name, the statement, the message
BAD_CASES = [
    ("lambda_param", r"""Pick(v, \(Vector<Odd>) ~ Thing : (w) => Thing->New());""",
     "Undefined function/method call: 'Pick(..)'"),
    ("ref_param", r"""Pick(v, BadFn->FirstOdd(Vector<Odd>) ~ Thing);""",
     "Undefined function/method call: 'Pick(..)'"),
    ("ref_missing", r"""Pick(v, BadFn->First(Vector<Odd>) ~ Thing);""",
     "Undefined function/method call: 'First(..)'"),
    ("lambda_return", r"""Make(2, \(Int) ~ Vector<Odd> : (n) => BadFn->Odds(n));""",
     "Undefined function/method call: 'Make(..)'"),
    ("ref_return", r"""Make(2, BadFn->Odds(Int) ~ Vector<Odd>);""",
     "Undefined function/method call: 'Make(..)'"),
    ("ref_return_stated", r"""Make(2, BadFn->Odds(Int) ~ Vector<Thing>);""",
     "Mismatch function return types"),
    ("lambda_nested", r"""Group(v, \(Vector<Thing>) ~ Map<String, Vector<Odd>> : (w) => BadFn->OddGroup(w));""",
     "Undefined function/method call: 'Group(..)'"),
    ("ref_nested", r"""Group(v, BadFn->OddGroup(Vector<Thing>) ~ Map<String, Vector<Odd>>);""",
     "Undefined function/method call: 'Group(..)'"),
    ("var_lambda", r"""pick : (Vector<Thing>) ~ Thing := \(Vector<Odd>) ~ Thing : (w) => Thing->New(); pick(v);""",
     "Invalid function type: expected (Collection.Vector<Thing>) ~ Thing, found (Collection.Vector<Odd>) ~ Thing"),
    ("var_ref", r"""pick : (Vector<Thing>) ~ Thing := BadFn->FirstOdd(Vector<Odd>) ~ Thing; pick(v);""",
     "Invalid function type: expected (Collection.Vector<Thing>) ~ Thing, found (Collection.Vector<Odd>) ~ Thing"),
    ("var_return", r"""make : (Int) ~ Vector<Thing> := BadFn->Odds(Int) ~ Vector<Odd>; make(1);""",
     "Invalid function type: expected (Int) ~ Collection.Vector<Thing>, found (Int) ~ Collection.Vector<Odd>"),
    ("lib_lambda", r"""shelf->Pick(\(Vector<Thing>) ~ Item : (w) => Item->New(1));""",
     "Undefined function/method call: 'Pick(..)'"),
    ("lib_lambda_other", r"""shelf->Pick(\(Vector<FnLib.Other>) ~ Item : (w) => Item->New(1));""",
     "Undefined function/method call: 'Pick(..)'"),
    ("lib_ref", r"""shelf->Pick(BadFn->First(Vector<Thing>) ~ Thing);""",
     "Undefined function/method call: 'Pick(..)'"),
    ("box_lambda", r"""box := Box->New()<Thing>; box->Pick(\(Vector<Odd>) ~ Thing : (w) => Thing->New());""",
     "Undefined function/method call: 'Pick(..)'"),
    ("crate_lambda", r"""crate := Crate->New()<Thing>; crate->Pick(\(Vector<Odd>) ~ Thing : (w) => Thing->New());""",
     "Undefined function/method call: 'Pick(..)'"),
    ("crate_ref", r"""crate := Crate->New()<Thing>; crate->Pick(BadFn->FirstOdd(Vector<Odd>) ~ Thing);""",
     "Undefined function/method call: 'Pick(..)'"),
]

LIBRARIES = [("fn_lib", LIBRARY, "collect")]

ALL_LIBS = "collect,fn_lib"

PROGRAMS = [("fn_user", USER, ALL_LIBS, ["l1 8", "l2 3 12", "l3 7", "l4 2", "l5 3", "r1 7", "r2 2 11", "r3 8", "r4 7", "r5 2", "v1 7", "v2 8", "v3 1", "x1 9", "x2 2", "x3 4", "x4 3", "x5 6", "x6 3", "x7 9", "g1 22", "g2 21", "g3 4", "g4 12", "g5 32", "g6 31", "g7 3", "g8 12", "g9 41"])]

REFUSED = [("bad_" + name, BAD_PROGRAM.replace("@CASE@", code), ALL_LIBS, message) for name, code, message in BAD_CASES]

PASS = "PASS: lambdas and function references fit function types with type arguments (three modes, %d refusals)" % len(BAD_CASES)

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
