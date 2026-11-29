#!/usr/bin/env python3
"""
A unary '-' or 'not' takes the operand after it and nothing more.

Usage: check_unary_precedence.py <bin_dir> [--keep DIR]

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_element_postfix.py does.

The rule (docs/FEATURES.md, "Operator precedence"), tightest first:

    a call, a subscript, '->'            x->Abs()  a[i]  (e)
    unary '-' and 'not'                  -x  -(e)  not x
    '*' '/' '%' '<<' '>>' 'and' 'or' 'xor'     one level, left to right
    '+' '-'                              left to right
    '=' '<>' '<' '>' '<=' '>='
    '&' '|'

A unary '-' before a parenthesis used to take the whole term that followed:
`-(2) + x` was -(2 + x), `-(x) * 2 + 1` was -(x * 2 + 1), `-(x) - 1` was
-(x - 1), and a comparison after it compared the wrong number. 'not' took a
term before any operand: `not a + 1` was not(a + 1).

This generates expression trees at random, writes each one WITHOUT the
parentheses the rule makes unnecessary (a parenthesis is written only where a
lower operator stands under a higher one, on the right of an operator of the
same level, and around the operand of a unary operator that is not a name, a
literal, a call or an element), and has the program print its value. The
expected value is computed from the tree by model() below, which knows
nothing of the compiler. A unary operator is applied to a parenthesis, a
call, a call on a parenthesis, a name, an element or a call ('-(e)->Abs()',
'-x->Abs()', '-e[1]->Abs()', '-Id(x)->Abs()'), a cast ('f->As(Int)'), an
element, a field, a literal and a negative literal, and is followed by
every binary operator. The values are used in an assignment, a '+=', a call
argument, a condition, a branch of '?:' and the subject of a 'match'; a second
set does the same for Float with '+', '-', '*' and '/'.

Every program is compiled at -opt s0, s1, s2 and s3 and run with --jit=off,
with the default JIT and with OBJECK_JIT_THRESHOLD=1; every run must print
exactly the model's lines. The generator is seeded, so the programs are the
same on every run.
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

PROGRAMS = 8
STATEMENTS = 120

# what the generated programs declare
INTS = {"x": 3, "y": -4, "@k": 6}
BYTE = ("b", 5)
ELEMS = (7, -2, 9)
FLOAT_AS_INT = ("f", 2)          # f := 2.0; f->As(Int)
FLOATS = {"p": 1.5, "q": -0.25}

# precedence levels, higher binds tighter
FACTOR, TERM = 3, 2
FACTOR_OPS = ("*", "/", "%", "<<", ">>", "and", "or", "xor")
TERM_OPS = ("+", "-")
COMPARE_OPS = ("=", "<>", "<", ">", "<=", ">=")


# ---- the generator: a tree is a tuple, (kind, ..)

def gen_leaf(rng):
    # (a Byte is left to unary_minus_operand_only.obs: 'not' of a Byte is a Byte)
    kind = rng.choice(("lit", "lit", "neg", "var", "var", "elem", "cast", "call"))
    if kind == "lit":
        return ("lit", rng.randint(1, 9))
    if kind == "neg":
        return ("lit", -rng.randint(1, 9))
    if kind == "var":
        return ("var", rng.choice(sorted(INTS)))
    if kind == "byte":
        return ("byte",)
    if kind == "elem":
        return ("elem", rng.randrange(len(ELEMS)))
    if kind == "cast":
        return ("cast",)
    return ("call", ("var", rng.choice(sorted(INTS))))


def gen_unary(rng, depth):
    """A unary operator on one of the operands the rule names."""
    op = rng.choice(("-", "-", "-", "not"))
    pick = rng.random()
    if depth <= 0 or pick < 0.25:
        operand = gen_leaf(rng)
    elif pick < 0.75:
        # a parenthesis: always written, even around a single name
        operand = ("paren", gen_int(rng, depth - 1))
    elif pick < 0.85:
        operand = ("abs", ("paren", gen_int(rng, depth - 1)))
    elif pick < 0.93:
        # a call on a name, an element or a call: made before the operator is applied
        operand = ("abs", rng.choice((("var", rng.choice(sorted(INTS))), ("elem", rng.randrange(len(ELEMS))),
                                      ("call", ("var", rng.choice(sorted(INTS)))))))
    else:
        operand = ("call", gen_int(rng, depth - 1))
    return (op + "u", operand)


def gen_int(rng, depth):
    if depth <= 0:
        return gen_leaf(rng)
    pick = rng.random()
    if pick < 0.35:
        return gen_unary(rng, depth)
    if pick < 0.45:
        return gen_leaf(rng)
    if pick < 0.75:
        op = rng.choice(FACTOR_OPS)
        left = gen_int(rng, depth - 1)
        if op in ("/", "%"):
            return (op, left, ("lit", rng.randint(1, 7)))
        if op in ("<<", ">>"):
            return (op, left, ("lit", rng.randint(0, 3)))
        return (op, left, gen_int(rng, depth - 1))
    return (rng.choice(TERM_OPS), gen_int(rng, depth - 1), gen_int(rng, depth - 1))


def gen_statement(rng):
    # every statement starts from a unary operator followed by a binary one,
    # the shape the fault was in; the rest is free
    first = gen_unary(rng, 2)
    op = rng.choice(FACTOR_OPS + TERM_OPS + TERM_OPS)
    if op in ("/", "%"):
        right = ("lit", rng.randint(1, 7))
    elif op in ("<<", ">>"):
        right = ("lit", rng.randint(0, 3))
    else:
        right = gen_int(rng, 2)
    tree = (op, first, right)
    if rng.random() < 0.5:
        tree = (rng.choice(FACTOR_OPS[:1] + TERM_OPS), tree, gen_int(rng, 1))
    use = rng.choice(("assign", "assign", "add_assign", "argument", "condition", "branch", "match", "compare"))
    return (use, tree, gen_int(rng, 1), rng.choice(COMPARE_OPS))


# ---- as Objeck

def level(node):
    kind = node[0]
    if kind in FACTOR_OPS:
        return FACTOR
    if kind in TERM_OPS:
        return TERM
    return 9


def render(node, parent=0, on_right=False):
    kind = node[0]
    if kind == "lit":
        return str(node[1])
    if kind == "var":
        return node[1]
    if kind == "byte":
        return BYTE[0]
    if kind == "elem":
        return "e[%d]" % node[1]
    if kind == "cast":
        return "%s->As(Int)" % FLOAT_AS_INT[0]
    if kind == "call":
        return "Id(%s)" % render(node[1])
    if kind == "paren":
        return "(%s)" % render(node[1])
    if kind == "abs":
        return "%s->Abs()" % render(node[1])
    if kind in ("-u", "notu"):
        word = "-" if kind == "-u" else "not "
        operand = node[1]
        text = render(operand)
        # '--5' and '- -5' are other tokens; a negative literal and a unary
        # operator stand in a parenthesis, which is what is being tested
        if operand[0] in ("-u", "notu") or (operand[0] == "lit" and operand[1] < 0):
            text = "(%s)" % text
        return word + text
    mine = level(node)
    text = "%s %s %s" % (render(node[1], mine, False), kind, render(node[2], mine, True))
    if mine < parent or (mine == parent and on_right):
        return "(%s)" % text
    return text


def render_statement(index, statement):
    use, tree, other, compare = statement
    text = render(tree)
    if use == "assign":
        return ["v := %s;" % text, "v->PrintLine();"]
    if use == "add_assign":
        return ["v := 100;", "v += %s;" % text, "v->PrintLine();"]
    if use == "argument":
        return ["Id(%s)->PrintLine();" % text]
    if use == "condition":
        return ["if(%s %s %s) {" % (text, compare, render(other, TERM)), "\t\"yes\"->PrintLine();", "}", "else {",
                "\t\"no\"->PrintLine();", "};"]
    if use == "branch":
        # the branches of '?:' are of one type, and arithmetic on a Byte alone is a Byte
        if "b" in text.replace("Abs", "") or "b" in render(other):
            return ["v := x > 0 ? Id(%s) : Id(%s);" % (text, render(other)), "v->PrintLine();"]
        return ["v := x > 0 ? %s : %s;" % (text, render(other)), "v->PrintLine();"]
    if use == "match":
        # a subject that starts with a parenthesis and goes on after it is written inside one pair
        # and so is one that starts with the word 'not', which 'match' does not take as the start of a subject
        subject = "(%s)" % text if text.startswith(("(", "not ")) else text
        return ["v := match %s { %d => 1, other => 0 };" % (subject, model(tree)), "v->PrintLine();"]
    return ["t := %s %s %s;" % (text, compare, render(other, TERM)), "t->PrintLine();"]


def program(statements, float_lines):
    lines = ["class Cell {",
             "\t@k : Int;", "",
             "\tNew() {", "\t\t@k := %d;" % INTS["@k"], "\t}", "",
             "\tfunction : Id(n : Int) ~ Int {", "\t\treturn n;", "\t}", "",
             "\tfunction : Half(n : Float) ~ Float {", "\t\treturn n / 2.0;", "\t}", ""]
    chunk = 30
    count = 0
    for at in range(0, len(statements), chunk):
        lines.append("\tmethod : public : Run%d() ~ Nil {" % count)
        lines.append("\t\tx := %d; y := %d; %s : Byte := %d; %s := %d.0; v := 0; t := false;" %
                     (INTS["x"], INTS["y"], BYTE[0], BYTE[1], FLOAT_AS_INT[0], FLOAT_AS_INT[1]))
        lines.append("\t\te := [%s];" % ", ".join(str(n) for n in ELEMS))
        for index in range(at, min(at + chunk, len(statements))):
            for line in render_statement(index, statements[index]):
                lines.append("\t\t" + line)
        lines += ["\t}", ""]
        count += 1
    lines.append("\tmethod : public : Floats() ~ Nil {")
    lines.append("\t\tp := %s; q := %s; ok := false;" % (FLOATS["p"], FLOATS["q"]))
    for line in float_lines:
        lines.append("\t\t" + line)
    lines += ["\t}", "}", "",
              "class Generated {",
              "\tfunction : Main(args : String[]) ~ Nil {",
              "\t\tcell := Cell->New();"]
    for index in range(count):
        lines.append("\t\tcell->Run%d();" % index)
    lines += ["\t\tcell->Floats();", "\t}", "}", ""]
    return "\n".join(lines)


# ---- the rule

def truncate_div(a, b):
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q


def model(node):
    kind = node[0]
    if kind == "lit":
        return node[1]
    if kind == "var":
        return INTS[node[1]]
    if kind == "byte":
        return BYTE[1]
    if kind == "elem":
        return ELEMS[node[1]]
    if kind == "cast":
        return FLOAT_AS_INT[1]
    if kind in ("call", "paren"):
        return model(node[1])
    if kind == "abs":
        return abs(model(node[1]))
    if kind == "-u":
        return -model(node[1])
    if kind == "notu":
        return ~model(node[1])
    left = model(node[1])
    right = model(node[2])
    if kind == "+":
        return left + right
    if kind == "-":
        return left - right
    if kind == "*":
        return left * right
    if kind == "/":
        return truncate_div(left, right)
    if kind == "%":
        return left - truncate_div(left, right) * right
    if kind == "<<":
        return left << right
    if kind == ">>":
        return left >> right
    if kind == "and":
        return left & right
    if kind == "or":
        return left | right
    if kind == "xor":
        return left ^ right
    raise ValueError(kind)


def compare(op, left, right):
    return {"=": left == right, "<>": left != right, "<": left < right, ">": left > right,
            "<=": left <= right, ">=": left >= right}[op]


def in_range(node):
    """Every value in the tree fits an Int with room to spare, so nothing
    depends on how an overflow wraps."""
    if abs(model(node)) >= 2 ** 40:
        return False
    return all(in_range(child) for child in node[1:] if isinstance(child, tuple))


def expected(statements):
    lines = []
    for use, tree, other, op in statements:
        value = model(tree)
        if use == "assign" or use == "argument":
            lines.append(str(value))
        elif use == "add_assign":
            lines.append(str(100 + value))
        elif use == "condition":
            lines.append("yes" if compare(op, value, model(other)) else "no")
        elif use == "branch":
            lines.append(str(value if INTS["x"] > 0 else model(other)))
        elif use == "match":
            lines.append("1")
        else:
            lines.append("true" if compare(op, value, model(other)) else "false")
    return lines


# ---- Float: the same shapes, by hand, each printed as a comparison with the value the rule gives

def float_cases(rng):
    p, q = FLOATS["p"], FLOATS["q"]
    cases = []
    operands = (("(p)", p), ("(p + q)", p + q), ("(1.5)", 1.5), ("(-0.5)", -0.5), ("(Half(p))", p / 2.0), ("(p)->Abs()", abs(p)),
                ("(q)->Abs()", abs(q)))
    others = (("q", q), ("2.0", 2.0), ("p", p), ("0.5", 0.5))
    for text, value in operands:
        for op in ("+", "-", "*", "/"):
            other_text, other = others[rng.randrange(len(others))]
            first = -value
            result = {"+": first + other, "-": first - other, "*": first * other, "/": first / other}[op]
            cases.append(("-%s %s %s" % (text, op, other_text), result))
            tail = {"+": first + other + 1.0, "-": first - other + 1.0, "*": first * other + 1.0, "/": first / other + 1.0}[op]
            cases.append(("-%s %s %s + 1.0" % (text, op, other_text), tail))
    lines = []
    want = []
    for text, value in cases:
        lines.append("ok := %s = %s;" % (text, repr(float(value))))
        lines.append("ok->PrintLine();")
        want.append("true")
    return lines, want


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

    rng = random.Random(20261129)
    total = 0
    runs = 0
    parenthesised = 0
    called = 0
    for index in range(PROGRAMS):
        statements = []
        while len(statements) < STATEMENTS:
            statement = gen_statement(rng)
            if in_range(statement[1]) and in_range(statement[2]):
                statements.append(statement)
        float_lines, float_want = float_cases(rng)
        want = expected(statements) + float_want
        total += len(want)
        source = program(statements, float_lines)
        parenthesised += source.count("-(") + source.count("not (")
        called += sum(source.count("%s%s->Abs()" % (word, name)) for word in ("-", "not ") for name in sorted(INTS))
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
                    if at < len(statements):
                        text = " ".join(render_statement(at, statements[at]))
                    else:
                        text = float_lines[(at - len(statements)) * 2] if (at - len(statements)) * 2 < len(float_lines) else "?"
                    fail("program %d (-opt %s, %s, exit %d): line %d differs\n"
                         "  statement: %s\n"
                         "  the rule gives: %s\n  the program printed: %s\n  source: %s (use --keep DIR to keep it)" %
                         (index, opt, mode, ran.returncode, at + 1, text,
                          want[at] if at < len(want) else "(nothing)", got[at] if at < len(got) else "(nothing)", src))

    if holder:
        holder.cleanup()
    # a generator that stopped writing the shape would pass on nothing
    if parenthesised < total // 2:
        fail("only %d unary operators before a parenthesis in %d statements: the generator no longer exercises the rule" %
             (parenthesised, total))
    if called < PROGRAMS:
        fail("only %d unary operators before a name with a call on it: the generator no longer exercises the rule" % called)
    print("PASS: %d generated statements (%d unary operators before a parenthesis, %d before a name with a call on it) "
          "print what the rule gives at -opt s0..s3, interpreter and JIT (%d runs)" % (total, parenthesised, called, runs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
