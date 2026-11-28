#!/usr/bin/env python3
"""
A postfix update of an array element changes the element that was read.

Usage: check_element_postfix.py <bin_dir> [--keep DIR]

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_conditional_operand_postfix.py
does.

The rule (docs/FEATURES.md, "Increment and decrement"): outside the condition
of an 'if' or a loop, `i++` and `i--` yield the value from before the change
and the change is made when the statement ends, after its assignment. So every
read in the statement, and every method it calls, sees the values the statement
started with, and that holds for the subscripts too: `e[i++]++` reads the
element the old `i` names and it is that element that changes, whatever the
statement does to `i`. An update written in a branch of '?:' or in the second
operand of '&' or '|' is made only when that operand was evaluated.

The update of an element used to evaluate its subscript a second time, at the
end of the statement, after the other updates had run: `v := a[k++]++;`
returned a[0] and incremented a[1]. postfix_update_element_target.obs pins
cases worked out by hand. This generates statements at random, nested in one
another:

    @x := E;   @i := E;   @j := E;   e[S] := E;   @flag := B;
    @x := Pair(E, Rebind());   @x := Pair(Rebind(), E);

    E  a literal, @i, @j, @i++, @i--, @j++, @j--, e[S], e[S]++, e[S]--,
       (E + E), (E - E), (B ? E : E), Peek(E)
    S  ((E) % 4 + 4) % 4
    B  (E < E), (B & B), (B | B)

'e' is an Int[4]: a field of the object the statements run in in one half of
the methods, a local in the other. Peek(n) returns `n * 2 + @i + @e[1]`, so a
call made by the statement reads a field and an element the statement updates.
An element that is read and then written is one element of one array: Rebind()
assigns a copy of the array to @e, and an update whose element was read before
it goes to the array that was read, one read after it to the copy. (The
arguments of a call are evaluated first to last; Rebind is written only as a
whole argument, so nothing depends on the order of an operator's operands.)
The fields, the array and the array the method started with are printed after
every statement. The expected lines
come from model() below, which is the rule written in Python and knows nothing
of the compiler. Every program is compiled at -opt s0, s1, s2 and s3 and run
with --jit=off, with the default JIT and with OBJECK_JIT_THRESHOLD=1; every
run must print exactly the model's lines.

The generator is seeded, so the programs are the same on every run.
"""

import os
import random
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180
OPTS = ("s0", "s1", "s2", "s3")
MODES = (("interpreter", ["--jit=off"], {}), ("default JIT", [], {}), ("JIT on every call", [], {"OBJECK_JIT_THRESHOLD": "1"}))

PROGRAMS = 20
METHODS = 16
STATEMENTS = 5
ITEMS = (10, 20, 30, 40)
START = {"i": 3, "j": 5, "x": 0, "flag": False}


# ---- the generator: an expression is a tuple, (kind, operands..)

def gen_int(rng, depth):
    if depth <= 0 or rng.random() < 0.2:
        kind = rng.choice(("lit", "var", "post", "post"))
        if kind == "lit":
            return ("lit", rng.randint(0, 9))
        if kind == "var":
            return ("var", rng.choice("ij"))
        return ("post", rng.choice("ij"), rng.choice((1, -1)))

    kind = rng.choice(("add", "sub", "cond", "peek", "elem", "elem_post", "elem_post", "elem_post"))
    if kind in ("add", "sub"):
        return (kind, gen_int(rng, depth - 1), gen_int(rng, depth - 1))
    if kind == "cond":
        return ("cond", gen_bool(rng, depth - 1), gen_int(rng, depth - 1), gen_int(rng, depth - 1))
    if kind == "peek":
        return ("peek", gen_int(rng, depth - 1))
    if kind == "elem":
        return ("elem", gen_int(rng, depth - 1))
    return ("elem_post", gen_int(rng, depth - 1), rng.choice((1, -1)))


def gen_bool(rng, depth):
    if depth <= 0 or rng.random() < 0.4:
        return ("less", gen_int(rng, depth - 1), gen_int(rng, depth - 1))
    return (rng.choice(("and", "or")), gen_bool(rng, depth - 1), gen_bool(rng, depth - 1))


def gen_statement(rng, may_rebind):
    pick = rng.random()
    if may_rebind and pick > 0.8:
        return (rng.choice(("pair_after", "pair_before")), None, gen_int(rng, 3))
    if pick < 0.15:
        return ("flag", None, gen_bool(rng, 3))
    if pick < 0.4:
        return ("e", gen_int(rng, 2), gen_int(rng, 3))
    return (rng.choice(("x", "x", "i", "j")), None, gen_int(rng, 3))


# ---- as Objeck

def subscript(node, array):
    return "(%s %% 4 + 4) %% 4" % render(node, array)


def render(node, array):
    kind = node[0]
    if kind == "lit":
        return str(node[1])
    if kind == "var":
        return "@" + node[1]
    if kind == "post":
        return "@%s%s" % (node[1], "++" if node[2] > 0 else "--")
    if kind == "add":
        return "(%s + %s)" % (render(node[1], array), render(node[2], array))
    if kind == "sub":
        return "(%s - %s)" % (render(node[1], array), render(node[2], array))
    if kind == "cond":
        return "(%s ? %s : %s)" % (render(node[1], array), render(node[2], array), render(node[3], array))
    if kind == "peek":
        return "Peek(%s)" % render(node[1], array)
    if kind == "elem":
        return "%s[%s]" % (array, subscript(node[1], array))
    if kind == "elem_post":
        return "%s[%s]%s" % (array, subscript(node[1], array), "++" if node[2] > 0 else "--")
    if kind == "less":
        return "(%s < %s)" % (render(node[1], array), render(node[2], array))
    if kind == "and":
        return "(%s & %s)" % (render(node[1], array), render(node[2], array))
    if kind == "or":
        return "(%s | %s)" % (render(node[1], array), render(node[2], array))
    raise ValueError(kind)


def render_statement(statement, array):
    target, index, expression = statement
    if target == "e":
        return "%s[%s] := %s;" % (array, subscript(index, array), render(expression, array))
    if target == "pair_after":
        return "@x := Pair(%s, Rebind());" % render(expression, array)
    if target == "pair_before":
        return "@x := Pair(Rebind(), %s);" % render(expression, array)
    return "@%s := %s;" % (target, render(expression, array))


def array_of(method):
    # a field in the even methods, a local that shares the field's array in the odd ones
    return "@e" if method % 2 == 0 else "e"


def program(methods):
    lines = ["class Cell {",
             "\t@i : Int;", "\t@j : Int;", "\t@x : Int;", "\t@flag : Bool;", "\t@e : Int[];", "\t@o : Int[];", "",
             "\tNew() {",
             "\t\t@e := Int->New[%d];" % len(ITEMS),
             "\t}", "",
             "\tmethod : Peek(n : Int) ~ Int {", "\t\treturn n * 2 + @i + @e[1];", "\t}", "",
             "\tmethod : Pair(a : Int, b : Int) ~ Int {", "\t\treturn a + b;", "\t}", "",
             "\tmethod : Rebind() ~ Int {",
             "\t\tcopy := Int->New[%d];" % len(ITEMS),
             "\t\teach(k : copy) {", "\t\t\tcopy[k] := @e[k];", "\t\t};",
             "\t\t@e := copy;", "\t\treturn 0;", "\t}", "",
             "\tmethod : Show() ~ Nil {",
             "\t\ti := @i; j := @j; x := @x; flag := @flag; e := @e; o := @o;",
             "\t\t\"{$i} {$j} {$x} {$flag} {$e[0]} {$e[1]} {$e[2]} {$e[3]} {$o[0]} {$o[1]} {$o[2]} {$o[3]}\"->PrintLine();",
             "\t}", ""]
    for index, statements in enumerate(methods):
        array = array_of(index)
        lines.append("\tmethod : public : Run%d() ~ Nil {" % index)
        lines.append("\t\t@i := %d; @j := %d; @x := %d; @flag := false;" % (START["i"], START["j"], START["x"]))
        lines += ["\t\t@e[%d] := %d;" % (k, v) for k, v in enumerate(ITEMS)]
        lines.append("\t\t@o := @e;")
        if array == "e":
            lines.append("\t\te := @e;")
        for statement in statements:
            lines.append("\t\t%s" % render_statement(statement, array))
            lines.append("\t\tShow();")
        lines += ["\t}", ""]
    lines += ["}", "",
              "class Generated {",
              "\tfunction : Main(args : String[]) ~ Nil {",
              "\t\tcell := Cell->New();"]
    for index in range(len(methods)):
        lines.append("\t\tcell->Run%d();" % index)
    lines += ["\t}", "}", ""]
    return "\n".join(lines)


# ---- the rule

def wrap(value):
    return value % 4


def model(node, start, updates):
    """The value of an expression. Every read is of 'start', the fields and the
    elements as the statement found them; 'updates' collects the (target,
    change) of each postfix update in an operand that is evaluated, where a
    target is a field's name or an element's subscript."""
    kind = node[0]
    if kind == "lit":
        return node[1]
    if kind == "var":
        return start[node[1]]
    if kind == "post":
        updates.append((node[1], node[2]))
        return start[node[1]]
    if kind == "add":
        return model(node[1], start, updates) + model(node[2], start, updates)
    if kind == "sub":
        return model(node[1], start, updates) - model(node[2], start, updates)
    if kind == "cond":
        taken = node[2] if model(node[1], start, updates) else node[3]
        return model(taken, start, updates)
    if kind == "peek":
        # the callee reads @i and @e[1] while the statement is still running
        return model(node[1], start, updates) * 2 + start["i"] + start["e"][1]
    if kind == "elem":
        return start["e"][wrap(model(node[1], start, updates))]
    if kind == "elem_post":
        at = wrap(model(node[1], start, updates))
        # the array that is read is the one that changes
        updates.append(((start["array"], at), node[2]))
        return start["e"][at]
    if kind == "less":
        left = model(node[1], start, updates)
        return left < model(node[2], start, updates)
    if kind == "and":
        return model(node[1], start, updates) and model(node[2], start, updates)
    if kind == "or":
        return model(node[1], start, updates) or model(node[2], start, updates)
    raise ValueError(kind)


def expected(methods):
    lines = []
    for statements in methods:
        fields = dict(START)
        fields["e"] = list(ITEMS)
        first = fields["e"]
        for target, index, expression in statements:
            # 'e' holds the values every read sees, 'array' is the array object
            # an update names; Rebind's copy has the same values, since no
            # update has been made yet when it runs
            start = dict(fields)
            start["e"] = list(fields["e"])
            if target == "pair_before":
                fields["e"] = list(fields["e"])
            start["array"] = fields["e"]
            updates = []
            value = model(expression, start, updates)
            if target == "pair_after":
                fields["e"] = list(fields["e"])
            # the assignment, then the updates
            if target == "e":
                fields["e"][wrap(model(index, start, updates))] = value
            elif target in ("pair_after", "pair_before"):
                fields["x"] = value
            else:
                fields[target] = value
            for where, change in updates:
                if isinstance(where, tuple):
                    where[0][where[1]] += change
                else:
                    fields[where] += change
            lines.append("%d %d %d %s %d %d %d %d %d %d %d %d" % ((fields["i"], fields["j"], fields["x"],
                                                                    "true" if fields["flag"] else "false") +
                                                                   tuple(fields["e"]) + tuple(first)))
    return lines


# ---- running

def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def main():
    args = sys.argv[1:]
    keep = None
    if "--keep" in args:
        at = args.index("--keep")
        keep = os.path.abspath(args[at + 1])
        del args[at:at + 2]
    if len(args) != 1:
        print(__doc__.strip())
        return 2

    bin_dir = os.path.abspath(args[0])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for path in (obc, obr):
        if not os.path.isfile(path):
            fail("no %s" % path)
    if not os.path.isdir(lib_dir):
        fail("no library directory at %s" % lib_dir)

    env = dict(os.environ, OBJECK_LIB_PATH=lib_dir)
    env.pop("OBJECK_JIT_THRESHOLD", None)
    env.pop("OBJECK_JIT_DISABLE", None)

    holder = None
    if keep:
        os.makedirs(keep, exist_ok=True)
        work = keep
    else:
        holder = tempfile.TemporaryDirectory()
        work = holder.name

    rng = random.Random(20261128)
    statements = 0
    element_updates = 0
    rebinds = 0
    runs = 0
    for index in range(PROGRAMS):
        # the methods that use the field (array_of) may replace its array
        methods = [[gen_statement(rng, method % 2 == 0) for _ in range(STATEMENTS)] for method in range(METHODS)]
        want = expected(methods)
        statements += len(want)
        source = program(methods)
        element_updates += source.count("]++") + source.count("]--")
        rebinds += source.count("Rebind());") + source.count("Pair(Rebind(),")
        src = os.path.join(work, "generated_%02d.obs" % index)
        with open(src, "w") as handle:
            handle.write(source)

        for opt in OPTS:
            image = os.path.join(work, "generated_%02d_%s.obe" % (index, opt))
            try:
                built = subprocess.run([obc, "-src", src, "-dest", image, "-opt", opt], capture_output=True, env=env,
                                       cwd=work, timeout=TIMEOUT, stdin=subprocess.DEVNULL)
            except subprocess.TimeoutExpired:
                fail("program %d: obc -opt %s timed out" % (index, opt))
            if built.returncode != 0 or not os.path.isfile(image):
                fail("program %d does not compile at -opt %s (%s)\n%s" %
                     (index, opt, src, (built.stdout + built.stderr).decode("utf-8", "replace")))

            for mode, flags, extra in MODES:
                try:
                    ran = subprocess.run([obr] + flags + [image], capture_output=True, env=dict(env, **extra),
                                         cwd=work, timeout=TIMEOUT, stdin=subprocess.DEVNULL)
                except subprocess.TimeoutExpired:
                    fail("program %d: -opt %s, %s timed out" % (index, opt, mode))
                got = ran.stdout.decode("utf-8", "replace").split("\n")
                got = [line.strip() for line in got if line.strip()]
                runs += 1
                if ran.returncode != 0 or got != want:
                    at = next((k for k in range(min(len(got), len(want))) if got[k] != want[k]), min(len(got), len(want)))
                    method, statement = divmod(at, STATEMENTS)
                    text = render_statement(methods[method][statement], array_of(method)) if method < len(methods) else "?"
                    fail("program %d (-opt %s, %s, exit %d): line %d differs\n"
                         "  method Run%d, statement %d: %s\n"
                         "  the rule gives: %s\n  the program printed: %s\n  source: %s (use --keep DIR to keep it)" %
                         (index, opt, mode, ran.returncode, at + 1, method, statement + 1, text,
                          want[at] if at < len(want) else "(nothing)", got[at] if at < len(got) else "(nothing)", src))

    if holder:
        holder.cleanup()
    # a generator that stopped writing element updates would pass on nothing
    if element_updates < statements:
        fail("only %d element updates in %d statements: the generator no longer exercises the rule" %
             (element_updates, statements))
    if rebinds < PROGRAMS:
        fail("only %d statements replace the array: the generator no longer exercises the rule" % rebinds)
    print("PASS: %d generated statements (%d element updates, %d that replace the array) print what the rule "
          "gives at -opt s0..s3, interpreter and JIT (%d runs)" % (statements, element_updates, rebinds, runs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
