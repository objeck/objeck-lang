#!/usr/bin/env python3
"""
A cast that names type arguments is held to them, across a library and to the end
of the program; and what the compiler writes for it is what the check reads.

Usage: check_generic_cast_check.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory and copied to a private one, where this
builds a library of its own.

generic_cast_check.obs holds the rule inside one program, with every refused
cast recovered from. This holds what a program cannot see of itself
(docs/DESIGN_GENERIC_CAST_CHECK.md):

  1. A library. A generic class of a library is made and cast in the library's
     own code, where the instruction names its class by name until the library
     is linked (LIB_NEW_OBJ_INST, LIB_OBJ_INST_CAST, LIB_OBJ_TYPE_OF): the type
     must come through the link, in the library's methods and in the program's.

  2. A cast nothing recovers from ends the program with status 1 and
        >>> Invalid object cast: 'CastLib.Crate<Dog>' to 'CastLib.Crate<Cat>' <<<
     in the interpreter, with every method compiled, and by default.

  3. The image. Each NEW_OBJ_INST, OBJ_INST_CAST and OBJ_TYPE_OF of the probe
     names the type the source says, and where the source does not say one the
     instruction says so too: an instance made from a method's own type parameter
     ('Crate->New(x)' with 'x : U', 'U : Animal') is NOT a Crate<Animal>, the
     parameter's bound, which a cast of it to Crate<Dog> would then fail on. It is
     written as not known ('o.?'), as is a class's own type parameter in a
     function, where there is no instance to read it from.

     A cast to a type parameter of the method's class, '@v->As(T)' in a
     'Box<T : Animal>', names the parameter beside the bound ('o.$0' with Animal's
     id): the object is held to the type argument of the instance the method runs
     on, in the program's class and in the library's.

  4. Both halves are load-bearing. With the type taken off the one NEW_OBJ_INST
     that makes the Crate<Dog> (the instance is then given none), and again with
     it taken off the one cast, the refused cast passes: so the refusals above
     are the instance's type compared with the cast's, and a build that stopped
     giving instances their types, or stopped reading them, fails this test. The
     same for the cast to a type parameter: with 'o.$0' taken off it, the Cat a
     Box<Dog> was made with comes out as a Dog.

  5. The loader refuses a cast to a type parameter the method's class does not
     have, and one in a function, where there is no instance to read it from.

  6. What it cannot check, the compiler says: a cast to a method's own type
     parameter, and one in a lambda to its class's, warn that only the bound is
     checked. A cast to the class's parameter in a method, and a value of the
     parameter already, say nothing.
"""

import os
import re
import struct
import subprocess
import sys
import tempfile
import zlib

EXE = ".exe" if os.name == "nt" else ""
MODES = (("default", [], {}), ("interpreter", ["--jit=off"], {}), ("compiled", [], {"OBJECK_JIT_THRESHOLD": "1"}))

LIBRARY = """use Collection;

bundle CastLib {
  class Crate<T> {
    @v : T;
    New(v : T) { @v := v; }
    method : public : Get() ~ T { return @v; }
    # the class's own type parameter, read from the instance the method runs on
    method : public : Twin() ~ Base { made : Base := Crate->New(@v)<T>; return made; }
    method : public : IsMine(b : Base) ~ Bool { return b->TypeOf(Crate<T>); }
  }

  class Pet { New() {} }
  class Hound from Pet { New() { Parent(); } }
  class Tabby from Pet { New() { Parent(); } }

  # a cast to the class's own type parameter, in the library's code
  class Kennel<T : Pet> {
    @v : Pet;
    New(v : Pet) { @v := v; }
    method : public : Get() ~ T { return @v->As(T); }
  }

  class Mover {
    function : Strings() ~ Base { made : Base := Crate->New("a")<String>; return made; }
    function : IsStrings(b : Base) ~ Bool { return b->TypeOf(Crate<String>); }
    function : IsInts(b : Base) ~ Bool { return b->TypeOf(Crate<IntRef>); }
    function : AsInts(b : Base) ~ Crate<IntRef> { return b->As(Crate<IntRef>); }
    function : Of<U>(x : U) ~ Base { made : Base := Crate->New(x); return made; }
    function : Keys() ~ Base {
      map := Map->New()<String, IntRef>;
      map->Insert("k", IntRef->New(1));
      keys : Base := map->GetKeys();
      return keys;
    }
    function : IsKeys(b : Base) ~ Bool { return b->TypeOf(Vector<String>); }
    function : IsIntKeys(b : Base) ~ Bool { return b->TypeOf(Vector<IntRef>); }
  }
}
"""

PROGRAM = """use Collection;
use CastLib;

class Animal { New() {} }
class Dog from Animal { New() { Parent(); } }
class Cat from Animal { New() { Parent(); } }

# what the Box is made with is an Animal, whatever its type argument
class Box<T : Animal> {
  @v : Animal;
  New(v : Animal) { @v := v; }
  method : public : Get() ~ T { return @v->As(T); }
}

class Two<A : Animal, B : Animal> {
  @v : Animal;
  New(v : Animal) { @v := v; }
  method : public : Second() ~ B { return @v->As(B); }
}

class Probe {
  function : MakeDogs(dog : Dog) ~ Base { made : Base := Crate->New(dog)<Dog>; return made; }
  function : OfBound<U : Animal>(x : U) ~ Base { made : Base := Crate->New(x); return made; }
  function : OfWritten<U : Animal>(x : U) ~ Base { made : Base := Crate->New(x)<U>; return made; }
  function : IsDogs(b : Base) ~ Bool { return b->TypeOf(Crate<Dog>); }
  function : IsCats(b : Base) ~ Bool { return b->TypeOf(Crate<Cat>); }
  function : AsCats(b : Base) ~ Crate<Cat> { return b->As(Crate<Cat>); }
  function : Say(what : String, value : Bool) ~ Nil { "{$what}={$value}"->PrintLine(); }

  function : Main(args : String[]) ~ Nil {
    # in the library's own code
    strings := Mover->Strings();
    Say("lib-strings-is-strings", Mover->IsStrings(strings));
    Say("lib-strings-is-ints", Mover->IsInts(strings));
    recover := Recover->New();
    Say("lib-recovered", recover?->LibCast(strings) = Nil & Runtime->GetError()->Equals(
      "Invalid object cast: 'CastLib.Crate<System.String>' to 'CastLib.Crate<System.IntRef>'"));
    Runtime->ClearError();
    twin := strings->As(Crate<String>)->Twin();
    Say("lib-twin-is-strings", Mover->IsStrings(twin));
    Say("lib-twin-is-ints", Mover->IsInts(twin));
    Say("lib-is-mine", strings->As(Crate<String>)->IsMine(twin));
    Say("lib-is-not-mine", <>strings->As(Crate<String>)->IsMine(MakeDogs(Dog->New())));
    Say("lib-of-method-parameter", Mover->IsStrings(Mover->Of("x")) & Mover->IsInts(Mover->Of("x")));
    Say("lib-keys", Mover->IsKeys(Mover->Keys()));
    Say("lib-int-keys", Mover->IsIntKeys(Mover->Keys()));

    # in the program's, of the library's class
    dogs := MakeDogs(Dog->New());
    Say("dogs-is-dogs", IsDogs(dogs));
    Say("dogs-is-cats", IsCats(dogs));
    Say("lib-sees-dogs-as-strings", Mover->IsStrings(dogs));
    Say("of-bound", IsDogs(OfBound(Dog->New())) & IsCats(OfBound(Dog->New())));
    Say("of-written", IsDogs(OfWritten(Dog->New())) & IsCats(OfWritten(Dog->New())));

    # a cast to a type parameter: the program's class, then the library's
    Say("box-dog-is-dog", Box->New(Dog->New())<Dog>->Get() <> Nil);
    Say("box-cat-refused", recover?->BoxGet(Box->New(Cat->New())<Dog>) = Nil & Runtime->GetError()->Equals(
      "Invalid object cast: 'Cat' to 'Dog'"));
    Runtime->ClearError();
    Say("two-cat-refused", recover?->TwoSecond(Two->New(Cat->New())<Cat, Dog>) = Nil & Runtime->GetError()->Equals(
      "Invalid object cast: 'Cat' to 'Dog'"));
    Runtime->ClearError();
    Say("kennel-hound-is-hound", Kennel->New(Hound->New())<Hound>->Get() <> Nil);
    Say("kennel-tabby-refused", recover?->KennelGet(Kennel->New(Tabby->New())<Hound>) = Nil & Runtime->GetError()->Equals(
      "Invalid object cast: 'CastLib.Tabby' to 'CastLib.Hound'"));
    Runtime->ClearError();

    cats := AsCats(dogs);
    if(cats <> Nil) {
      "CAST PASSED"->PrintLine();
    };
  }
}

class Recover {
  New() {}
  method : public : LibCast(b : Base) ~ Base { ints : Base := Mover->AsInts(b); return ints; }
  method : public : BoxGet(box : Box<Dog>) ~ Dog { return box->Get(); }
  method : public : TwoSecond(two : Two<Cat, Dog>) ~ Dog { return two->Second(); }
  method : public : KennelGet(kennel : Kennel<Hound>) ~ Hound { return kennel->Get(); }
}
"""

EXPECTED = [
    "lib-strings-is-strings=true",
    "lib-strings-is-ints=false",
    "lib-recovered=true",
    "lib-twin-is-strings=true",
    "lib-twin-is-ints=false",
    "lib-is-mine=true",
    "lib-is-not-mine=true",
    "lib-of-method-parameter=true",
    "lib-keys=true",
    "lib-int-keys=false",
    "dogs-is-dogs=true",
    "dogs-is-cats=false",
    "lib-sees-dogs-as-strings=false",
    "of-bound=true",
    "of-written=true",
    "box-dog-is-dog=true",
    "box-cat-refused=true",
    "two-cat-refused=true",
    "kennel-hound-is-hound=true",
    "kennel-tabby-refused=true",
]
REFUSAL = ">>> Invalid object cast: 'CastLib.Crate<Dog>' to 'CastLib.Crate<Cat>' <<<"

# class, method, instruction, the type it names ('' for none)
WRITTEN = [
    ("Probe", ":MakeDogs:", "NEW_OBJ_INST", "o.CastLib.Crate<o.Dog,>"),
    ("Probe", ":IsDogs:", "OBJ_TYPE_OF", "o.CastLib.Crate<o.Dog,>"),
    ("Probe", ":IsCats:", "OBJ_TYPE_OF", "o.CastLib.Crate<o.Cat,>"),
    ("Probe", ":AsCats:", "OBJ_INST_CAST", "o.CastLib.Crate<o.Cat,>"),
    # a method's own type parameter is not its bound
    ("Probe", ":OfBound:", "NEW_OBJ_INST", "o.CastLib.Crate<o.?,>"),
    ("Probe", ":OfWritten:", "NEW_OBJ_INST", "o.CastLib.Crate<o.%U,>"),
    # a cast to a type parameter of the method's class names the parameter
    ("Box", ":Get:", "OBJ_INST_CAST", "o.$0"),
    ("Two", ":Second:", "OBJ_INST_CAST", "o.$1"),
    ("CastLib.Kennel", ":Get:", "OBJ_INST_CAST", "o.$0"),
]


# the lines marked '# warns' are the ones the compiler must warn on, and it must warn on no other
UNCHECKED = """class Pet { New() {} }
class Dog from Pet { New() { Parent(); } }

class Holder<T : Pet> {
  New() {}
  method : public : Checked(p : Pet) ~ T {
    return p->As(T);
  }
  method : public : Kept(v : T) ~ T {
    return v->As(T);
  }
  method : public : Later(p : Pet) ~ Nil {
    make := FuncRef->New(\\() ~ Base : () => { made : Base := p->As(T); return made; })<Base>;   # warns
  }
}

class Warns {
  function : Pick<U : Pet>(p : Pet) ~ U {
    return p->As(U);   # warns
  }
  function : Same<U : Pet>(u : U) ~ U {
    return u->As(U);
  }
  function : Main(args : String[]) ~ Nil {
    Pick(Dog->New())<Dog>;
    Same(Dog->New())<Dog>;
  }
}
"""


def run(cmd, env, cwd):
    proc = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=120)
    return proc.returncode, proc.stdout.decode("utf-8", "replace"), proc.stderr.decode("utf-8", "replace")


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for tool in (obc, obr):
        if not os.path.isfile(tool):
            print("missing: %s" % tool)
            return 2
    tree = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    sys.path.insert(0, os.path.join(tree, "tools", "fuzz", "loader"))
    import obe_image

    failures = []

    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + detail))
        if not cond:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="cast-check-") as work:
        # obc resolves -lib against OBJECK_LIB_PATH: the library built here goes into
        # a private copy of lib/, not the deploy tree
        private_lib = os.path.join(work, "lib")
        os.mkdir(private_lib)
        for name in os.listdir(lib_dir):
            if name.endswith(".obl") or name == "configobjk.ini":
                with open(os.path.join(lib_dir, name), "rb") as src, open(os.path.join(private_lib, name), "wb") as dst:
                    dst.write(src.read())
        env = dict(os.environ)
        env["OBJECK_LIB_PATH"] = private_lib
        env["PATH"] = bin_dir + os.pathsep + os.path.join(lib_dir, "native") + os.pathsep + env.get("PATH", "")
        env.pop("OBJECK_JIT_THRESHOLD", None)
        env.pop("OBJECK_JIT_DISABLE", None)

        for name, text in (("castlib.obs", LIBRARY), ("probe.obs", PROGRAM)):
            with open(os.path.join(work, name), "w") as handle:
                handle.write(text)
        code, out, err = run([obc, "-src", "castlib.obs", "-tar", "lib", "-lib", "collect", "-dest",
                              os.path.join(private_lib, "castlib.obl")], env, work)
        if code != 0:
            print("could not build the library (exit %d):\n%s%s" % (code, out, err))
            return 2

        for opt in ("s0", "s3"):
            good = os.path.join(work, "probe_%s.obe" % opt)
            code, out, err = run([obc, "-src", "probe.obs", "-lib", "collect,castlib", "-opt", opt, "-dest", good], env, work)
            if code != 0 or not os.path.isfile(good):
                print("could not compile the probe at -opt %s (exit %d):\n%s%s" % (opt, code, out, err))
                return 2

            # 1 and 2: what the program says, and how it ends
            for mode, flags, extra in MODES:
                mode_env = dict(env)
                mode_env.update(extra)
                code, out, err = run([obr] + flags + [good], mode_env, work)
                lines = [line.strip() for line in out.splitlines() if line.strip()]
                check("-opt %s, %s: the library's and the program's casts are held" % (opt, mode), lines == EXPECTED,
                      "expected %r\n         got      %r" % (EXPECTED, lines))
                check("-opt %s, %s: the cast nothing recovers from ends the program" % (opt, mode),
                      code == 1 and REFUSAL in err and "CAST PASSED" not in out, "exit=%d err=%r" % (code, err[-300:]))

            # 3: what the compiler wrote
            with open(good, "rb") as handle:
                image = zlib.decompress(handle.read()[4:])
            classes = obe_image.parse(image)[1]
            names = [text for _, text in obe_image.types_of(image)[1]]
            where = {}
            for owner, method, opcode, expected in WRITTEN:
                probe = next(c for c in classes if c["name"] == owner)
                start = next(m[1] for m in probe["methods"] if method in m[0])
                found = [c for c in obe_image.method_code(image, start, probe["debug"])[1] if c[0] == obe_image.OP[opcode]]
                term = struct.unpack_from("<i", image, found[0][2] + 4)[0] if len(found) == 1 else -1
                said = names[term - 1] if 0 < term <= len(names) else ("" if term == 0 else "?? %d instruction(s)" % len(found))
                check("-opt %s: %s in %s%s names '%s'" % (opt, opcode, owner, method.rstrip(":"), expected), said == expected,
                      "it names %r" % said)
                where[(owner, method, opcode)] = found[0][2] + 4 if len(found) == 1 else -1

            # 4: without the instance's type, and without the cast's, the cast passes
            for what, key in (("the instance is given no type", ("Probe", ":MakeDogs:", "NEW_OBJ_INST")),
                              ("the cast names no type", ("Probe", ":AsCats:", "OBJ_INST_CAST"))):
                at = where[key]
                if at < 0:
                    check("-opt %s: %s: the instruction was found" % (opt, what), False)
                    continue
                changed = image[:at] + struct.pack("<i", 0) + image[at + 4:]
                path = os.path.join(work, "changed.obe")
                with open(path, "wb") as handle:
                    handle.write(struct.pack("<I", len(changed)) + zlib.compress(changed, 9))
                for mode, flags, extra in MODES:
                    mode_env = dict(env)
                    mode_env.update(extra)
                    code, out, err = run([obr] + flags + [path], mode_env, work)
                    check("-opt %s, %s: when %s the cast passes" % (opt, mode, what),
                          code == 0 and "CAST PASSED" in out and "Invalid object cast" not in err,
                          "exit=%d out=%r err=%r" % (code, out[-200:], err[-200:]))

            # 4, for the cast to a type parameter: without 'o.$0' it is a cast to the
            # bound, and the Cat comes out of the Box<Dog>
            at = where[("Box", ":Get:", "OBJ_INST_CAST")]
            if at < 0:
                check("-opt %s: the cast to a type parameter was found" % opt, False)
            else:
                changed = image[:at] + struct.pack("<i", 0) + image[at + 4:]
                path = os.path.join(work, "changed.obe")
                with open(path, "wb") as handle:
                    handle.write(struct.pack("<I", len(changed)) + zlib.compress(changed, 9))
                for mode, flags, extra in MODES:
                    mode_env = dict(env)
                    mode_env.update(extra)
                    code, out, err = run([obr] + flags + [path], mode_env, work)
                    check("-opt %s, %s: when the cast names no type parameter the Cat passes as a Dog" % (opt, mode),
                          "box-cat-refused=false" in out and "box-dog-is-dog=true" in out and "two-cat-refused=true" in out,
                          "exit=%d out=%r err=%r" % (code, out[-300:], err[-200:]))

            # 5: what the loader refuses
            second = names.index("o.$1") + 1 if "o.$1" in names else -1
            first = names.index("o.$0") + 1 if "o.$0" in names else -1
            for what, key, term, message in (
                    ("a type parameter the class does not have", ("Box", ":Get:", "OBJ_INST_CAST"), second,
                     "a type parameter named that the method's class does not have"),
                    ("a type parameter in a function", ("Probe", ":AsCats:", "OBJ_INST_CAST"), first,
                     "a type parameter of the class named where there is no instance")):
                at = where[key]
                if at < 0 or term < 1:
                    check("-opt %s: %s: the instruction and the type were found" % (opt, what), False)
                    continue
                changed = image[:at] + struct.pack("<i", term) + image[at + 4:]
                path = os.path.join(work, "refused.obe")
                with open(path, "wb") as handle:
                    handle.write(struct.pack("<I", len(changed)) + zlib.compress(changed, 9))
                code, out, err = run([obr, path], env, work)
                check("-opt %s: a cast to %s is refused at load" % (opt, what),
                      code != 0 and "Invalid bytecode" in err + out and message in err + out and "lib-strings" not in out,
                      "exit=%d out=%r err=%r" % (code, out[-200:], err[-300:]))

        source = os.path.join(work, "unchecked.obs")
        with open(source, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(UNCHECKED)
        code, out, err = run([obc, "-src", source, "-dest", os.path.join(work, "unchecked.obe")], env, work)
        said = sorted(int(n) for n in re.findall(r":\((\d+),\d+\): Warning: Cast to type parameter", out + err))
        wanted = [n for n, line in enumerate(UNCHECKED.split("\n"), 1) if line.endswith("# warns")]
        check("an unchecked cast warns, and no other", code == 0 and said == wanted,
              "exit=%d warned on %s, wanted %s out=%r" % (code, said, wanted, (out + err)[-600:]))

    print("\n%d failure(s)" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
