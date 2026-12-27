#!/usr/bin/env python3
"""
The loader holds a program to what it says of the word a generic instance keeps
its type arguments in, and of the types its instructions name.

Usage: check_generic_types_word.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_obe_version_mismatch.py does.

An instance of a generic class has one word no program can name, where
NEW_OBJ_INST leaves the id of the type the instance was made as
(core/vm/arch/type_desc.h, docs/DESIGN_GENERIC_CAST_CHECK.md). The class
record says which word it is, and NEW_OBJ_INST, OBJ_INST_CAST and OBJ_TYPE_OF
each name a type from the program's list ('o.Cell<o.Dog,>', or 'o.Cell<o.$0,>'
for the Cell<T> of the instance the method runs on). The compiler writes all
of that; the loader believes none of it. This compiles a small program, checks
what the compiler wrote, and then changes one field at a time of the image
(tools/fuzz/loader/obe_image.py reads it) and requires the loader to refuse:

  the word
    - a store to it and a load of it through the method's own instance, as any
      other Int field is reached (the verifier, core/vm/arch/ref_map.h)
    - on a reference field (the collector would follow an id), past the end of
      the instance, below -1
    - on an Int field of a class with no type parameters, and on a field of a
      generic class that is not its last: either is a field of the program's,
      which the serializer would leave out and the verifier refuse the
      program's own reads of
    - a type parameter's variance that is none of the three, and more type
      parameters than a class can have
  the types
    - a type that names a type parameter of the class ('$0') in a function,
      which runs on no instance
    - the type of another class than the one the instruction makes
    - a type past the end of the program's list, and a negative one
    - a type that is not well formed: a '<' never closed, more type arguments
      than the class takes, a type parameter the method's class does not have

each in the interpreter, with every method compiled, and by default. Two
changes must still run: an instruction that names no type (what a program
compiled before the types existed would say), and the unchanged image.
"""

import os
import struct
import subprocess
import sys
import tempfile
import zlib

EXE = ".exe" if os.name == "nt" else ""
MODES = (("default", [], {}), ("interpreter", ["--jit=off"], {}), ("compiled", [], {"OBJECK_JIT_THRESHOLD": "1"}))

SOURCE = """class Animal { New() {} }
class Dog from Animal { New() { Parent(); } }

class Cell<T : Animal> {
  @a : Int;
  @b : Int;
  New() { @a := 11111; }
  method : public : SetB() ~ Nil { @b := 77777; }
  method : public : GetB() ~ Int { return @b; }
  method : public : Twin() ~ Cell<T> { return Cell->New()<T>; }
  function : Make() ~ Cell<Dog> { return Cell->New()<Dog>; }
}

class Plain {
  @n : Int;
  New() { @n := 3; }
  method : public : Get() ~ Int { return @n; }
}

class Ref<T : Animal> {
  @v : T;
  New(v : T) { @v := v; }
  method : public : Get() ~ T { return @v; }
}

class TypesWordProbe {
  function : Main(args : String[]) ~ Nil {
    c := Cell->Make();
    c->SetB();
    t := c->Twin();
    r := Ref->New(Dog->New())<Dog>;
    b : Base := t;
    if(c->GetB() = 77777 & t->GetB() = 0 & r->Get() <> Nil & b->TypeOf(Cell<Dog>) & Plain->New()->Get() = 3) {
      "PROBE RAN"->PrintLine();
    };
  }
}
"""


def run(cmd, env, cwd):
    proc = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=120)
    return proc.returncode, (proc.stdout + proc.stderr).decode("utf-8", "replace")


def put_int(data, at, value):
    return data[:at] + struct.pack("<i", value) + data[at + 4:]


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

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = lib_dir
    env["PATH"] = bin_dir + os.pathsep + os.path.join(lib_dir, "native") + os.pathsep + env.get("PATH", "")

    failures = []

    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + detail))
        if not cond:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="types-word-") as work:
        src = os.path.join(work, "probe.obs")
        with open(src, "w") as handle:
            handle.write(SOURCE)
        good = os.path.join(work, "probe.obe")
        code, out = run([obc, "-src", src, "-opt", "s3", "-dest", good], env, work)
        if code != 0 or not os.path.isfile(good):
            print("could not compile the probe (exit %d):\n%s" % (code, out))
            return 2

        with open(good, "rb") as handle:
            image = zlib.decompress(handle.read()[4:])
        classes = obe_image.parse(image)[1]
        names = [text for _, text in obe_image.types_of(image)[1]]
        op = obe_image.OP

        def int_at(at):
            return struct.unpack_from("<i", image, at)[0]

        def class_named(name):
            return next(c for c in classes if c["name"] == name)

        def instructions(cls, method, opcode):
            start = next(m[1] for m in cls["methods"] if method in m[0])
            return [c for c in obe_image.method_code(image, start, cls["debug"])[1] if c[0] == op[opcode]]

        cell, ref, plain_int = class_named("Cell"), class_named("Ref"), class_named("Plain")

        def with_type(old, new):
            # the same image with one type of the list spelled another way, the same length
            at = next(at for at, text in obe_image.types_of(image)[1] if text == old)
            assert len(old) == len(new)
            return image[:at + 4] + new.encode() + image[at + 4 + len(new):]
        cell_word, ref_word = int_at(cell["types_slot_at"]), int_at(ref["types_slot_at"])

        # what the compiler wrote
        check("Cell<T>'s word is the last of its fields (got %d)" % cell_word, cell_word == 2)
        check("Ref<T>'s word is the last of its fields (got %d)" % ref_word, ref_word == 1)
        check("each has one type parameter, which does not vary",
              int_at(cell["types_slot_at"] + 4) == 1 and image[cell["types_slot_at"] + 8] == 0 and
              int_at(ref["types_slot_at"] + 4) == 1 and image[ref["types_slot_at"] + 8] == 0)
        plain = class_named("Dog")
        check("a class with no type parameters has no word",
              int_at(plain["types_slot_at"]) == -1 and int_at(plain["types_slot_at"] + 4) == 0)
        in_function = instructions(cell, ":Make:", "NEW_OBJ_INST")
        in_method = instructions(cell, ":Twin:", "NEW_OBJ_INST")
        store = instructions(cell, ":SetB:", "STOR_INT_VAR")
        load = instructions(cell, ":GetB:", "LOAD_INT_VAR")
        if len(in_function) != 1 or len(in_method) != 1 or len(store) != 1 or len(load) != 1:
            print("the probe's methods are not the instructions this test changes")
            return 2
        ground, opened = int_at(in_function[0][2] + 4), int_at(in_method[0][2] + 4)
        check("'Cell->New()<Dog>' in a function names Cell<Dog>",
              0 < ground <= len(names) and names[ground - 1] == "o.Cell<o.Dog,>", "got %d of %r" % (ground, names))
        check("'Cell->New()<T>' in a method names the Cell<T> of its instance",
              0 < opened <= len(names) and names[opened - 1] == "o.Cell<o.$0,>", "got %d of %r" % (opened, names))
        if failures or "o.Ref<o.Dog,>" not in names or int_at(store[0][2]) != 1:
            print("\n%d failure(s)" % len(failures) if failures else "the probe's image is not the one this test changes")
            return 1
        other = names.index("o.Ref<o.Dog,>") + 1

        variance_at = cell["types_slot_at"] + 8
        cases = [
            ("a store to the word", put_int(image, store[0][2], cell_word), "type arguments in read or written"),
            ("a load of the word", put_int(image, load[0][2], cell_word), "type arguments in read or written"),
            ("the word on a reference", put_int(image, ref["types_slot_at"], 0), "not an Int the class declares"),
            ("the word past the instance", put_int(image, cell["types_slot_at"], 3), "invalid type argument slot"),
            ("the word at -2", put_int(image, cell["types_slot_at"], -2), "invalid type argument slot"),
            ("an Int of a class with no type parameters as the word", put_int(image, plain_int["types_slot_at"], 0),
             "not the last field of a class with type parameters"),
            ("a field that is not the last as the word", put_int(image, cell["types_slot_at"], 0),
             "not the last field of a class with type parameters"),
            ("a variance that is none of the three", image[:variance_at] + b"\x03" + image[variance_at + 1:],
             "invalid type parameter variance"),
            ("100000 type parameters", put_int(image, cell["types_slot_at"] + 4, 100000), "invalid type parameter count"),
            ("a type parameter of the class in a function", put_int(image, in_function[0][2] + 4, opened),
             "where there is no instance"),
            ("the type of another class", put_int(image, in_function[0][2] + 4, other), "of another class than the instruction's"),
            ("a type past the list", put_int(image, in_function[0][2] + 4, len(names) + 1), "type arguments out of range"),
            ("a negative type", put_int(image, in_function[0][2] + 4, -1), "type arguments out of range"),
            ("a type whose '<' is not closed", with_type("o.Cell<o.Dog,>", "o.Cell<o.Dog,,"), "not well formed"),
            ("a type with more arguments than its class takes", with_type("o.Cell<o.Dog,>", "o.Cell<i,i,i,>"), "not well formed"),
            ("a type parameter the method's class does not have", with_type("o.Cell<o.$0,>", "o.Cell<o.$7,>"),
             "that the method's class does not have"),
            ("no type named", put_int(image, in_function[0][2] + 4, 0), None),
            ("the unchanged image", image, None),
        ]
        for index, (what, data, refusal) in enumerate(cases):
            path = os.path.join(work, "case%d.obe" % index)
            with open(path, "wb") as handle:
                handle.write(struct.pack("<I", len(data)) + zlib.compress(data, 9))
            for mode, flags, extra in MODES:
                mode_env = dict(env)
                mode_env.update(extra)
                code, out = run([obr] + flags + [path], mode_env, work)
                if refusal is None:
                    check("%s runs (%s)" % (what, mode), code == 0 and "PROBE RAN" in out, "exit=%d out=%r" % (code, out[:300]))
                else:
                    check("%s is refused (%s)" % (what, mode),
                          code == 1 and refusal in out and "bytecode" in out and "PROBE RAN" not in out,
                          "exit=%d out=%r" % (code, out[:300]))

    print("\n%d failure(s)" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
