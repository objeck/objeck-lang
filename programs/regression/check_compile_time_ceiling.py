#!/usr/bin/env python3
"""
obc answers large generated programs within a ceiling: no shape of source makes compile time explode.

Usage: check_compile_time_ceiling.py <bin_dir>

<bin_dir> holds obc; the libraries are read from the sibling lib/ directory.

Each case is a program of one repeated shape at a size no hand-written program reaches. obc must answer it
(compile it, or refuse it with an error where the shape runs into a documented limit) within CEILING seconds.
The ceilings are generous on purpose: this is not a benchmark and must not fail on a slow or busy machine.
On the machine the cases were sized on every one answers in under a second; the ceiling is 30 times that or
more. What the test catches is a change that makes a shape quadratic, which at these sizes means minutes.

The case that found a bug: a method with more interpolated strings than its local space allows is refused
("Local space has been exceeded"), and the refusal took time quadratic in the number of strings, because each
string's hidden local was named by probing upward from 0 (4,000 strings: 1.6 s; 16,000: 73 s, and 78 s for
16,000 '+' concatenations, which name their local the same way). The names are now found by bisection. The
test holds both shapes at 16,000.

The chains of operators are here for the stack and not for the time: 1,800 additions ended obc on Windows,
where a program's stack is 1 MB, when the analyzer's function for one operator had grown to half a kilobyte
of locals. On Linux, with 8 MB, the same obc compiled them.

The chains that alternate '+' and '-' are here for the time. To learn whether a '+' joins text, its first
operand was analyzed, and then analyzed again as the operand of an addition, so 'a + b - c + d ...' took time
that doubled at every other '+': 60 terms did not finish, and 2,000 overflowed the stack on Windows. The calls
nested as arguments of a later call of a chain ('g->Me()->W(g->Me()->W(..))'), of a function value, of a curried
call or of a holder's constructor were analyzed again in the same way: a builder 12 levels deep did not finish.

A chain of '??' has no fixed limit. Each is a call in another when the program is analyzed and written, and
1,450 of them overflowed Windows' 1 MB. obc now has 8 MB there, as on Linux, and every pass looks at the stack
that is left: a chain that would not fit is refused with "Nesting is too deep" (LIMIT_SHAPES, at sizes past
any stack; they are refused wherever the limit falls, and never end obc).

Nested array subscripts are not here: check_nesting_limit.py holds the nesting shapes.
"""
import os
import subprocess
import sys
import tempfile
import time

EXE = ".exe" if os.name == "nt" else ""
CEILING = 30
# compiled, or refused with the message for depth
DEPTH = "Nesting is too deep"


def program(body, extra_classes=""):
    return ("use Collection;\n\n" + extra_classes + "class Gen {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\t" + body + "\n\t}\n}\n")


def cases():
    out = []

    # (name, source, libraries, must compile)
    n = 16000
    body = "a := 1; b := \"two\";\n\t\tx := 0;\n\t\t" + "\n\t\t".join('x += "n%d a={$a} b={$b}"->Size();' % i for i in range(n)) + "\n\t\tx->PrintLine();"
    out.append(("16,000 interpolated strings in one method (refused: local space)", program(body), "", False))

    n = 16000
    body = "a := \"one\"; b := \"two\";\n\t\tx := 0;\n\t\t" + "\n\t\t".join("x += (a + b + \"%d\")->Size();" % i for i in range(n)) + "\n\t\tx->PrintLine();"
    out.append(("16,000 string concatenations in one method (refused: local space)", program(body), "", False))

    n = 400
    methods = "class Ip {\n" + "".join("\tfunction : F%d(a : Int, b : String) ~ Int {\n\t\tx := 0;\n\t\t%s\n\t\treturn x;\n\t}\n" % (
        i, " ".join('x += "n%d a={$a} b={$b}"->Size();' % j for j in range(20))) for i in range(n)) + "}\n\n"
    out.append(("8,000 interpolated strings over 400 methods", program('Ip->F0(1, "two")->PrintLine();', methods), "", True))

    n = 2000
    classes = "".join("class C%d {\n\t@v : Int;\n\tNew(v : Int) { @v := v; }\n\tmethod : public : Get() ~ Int { return @v + %d; }\n"
                      "\tmethod : public : Next() ~ C%d { return C%d->New(@v); }\n}\n\n" % (i, i, (i + 1) % n, (i + 1) % n) for i in range(n))
    out.append(("2,000 classes", program("C0->New(1)->Next()->Get()->PrintLine();", classes), "", True))

    n = 8000
    methods = "class M {\n" + "".join("\tfunction : F%d(a : Int) ~ Int { return a + %d; }\n" % (i, i) for i in range(n)) + "}\n\n"
    out.append(("8,000 methods in one class", program("M->F1(M->F0(1))->PrintLine();", methods), "", True))

    n = 20000
    out.append(("20,000 statements in one method", program("x := 0;\n\t\t" + "\n\t\t".join("x += %d;" % i for i in range(n)) + "\n\t\tx->PrintLine();"), "", True))

    n = 8000
    methods = "class O {\n"
    for count in range(1, 7):
        for kind in ("Int", "Float"):
            methods += "\tfunction : F(%s) ~ Int { return %d; }\n" % (", ".join("a%d : %s" % (j, kind) for j in range(count)), count)
    methods += "}\n\n"
    body = "x := 0;\n\t\t" + "\n\t\t".join("x += O->F(%s);" % ", ".join(["1.5" if i % 2 else "1"] * (1 + i % 6)) for i in range(n)) + "\n\t\tx->PrintLine();"
    out.append(("8,000 calls to a name with twelve overloads", program(body, methods), "", True))

    n = 4000
    body = "v := Vector->New()<String>;\n\t\t" + "\n\t\t".join('v->AddBack("s%d");' % i for i in range(n)) + "\n\t\tv->Size()->PrintLine();"
    out.append(("4,000 calls on a generic collection", program(body), "gen_collect", True))

    n = 40000
    out.append(("an Int array literal of 40,000 elements", program("x := [" + ", ".join(str(i) for i in range(n)) + "];\n\t\tx->Size()->PrintLine();"), "", True))

    n = 10000
    out.append(("a String array literal of 10,000 elements", program("x := [" + ", ".join('"s%d"' % i for i in range(n)) + "];\n\t\tx->Size()->PrintLine();"), "", True))

    n = 1000000
    out.append(("a string literal of 1,000,000 characters", program('x := "' + "abcdefghij" * (n // 10) + '";\n\t\tx->Size()->PrintLine();'), "", True))

    n = 10000
    out.append(("10,000 distinct string literals", program("x := 0;\n\t\t" + "\n\t\t".join('x += "string number %d"->Size();' % i for i in range(n)) + "\n\t\tx->PrintLine();"), "", True))

    n = 1600
    out.append(("one string with 1,600 interpolations", program('a := 1;\n\t\tx := "' + "v={$a};" * n + '";\n\t\tx->Size()->PrintLine();'), "", True))

    n = 2000
    sel = "x := args->Size();\n\t\ty := 0;\n\t\tselect(x) {" + "".join("\n\t\t\tlabel %d: { y := %d; }" % (i, i + 1) for i in range(n))
    sel += "\n\t\t};\n\t\ty->PrintLine();"
    out.append(("a select of 2,000 labels", program(sel), "", True))

    # up to MAX_CHAIN_OPERATORS (2,000 in a statement): the analyzer is a call in another for each operator
    n = 1800
    out.append(("1,800 chained additions", program("a := 1;\n\t\tx := " + " + ".join(["a"] * n) + ";\n\t\tx->PrintLine();"), "", True))
    out.append(("2,000 chained additions", program("a := 1;\n\t\tx := " + " + ".join(["a"] * 2000) + ";\n\t\tx->PrintLine();"), "", True))
    out.append(("2,000 chained additions in parentheses 40 deep",
                program("a := 1;\n\t\tx := " + "(" * 40 + " + ".join(["a"] * 2000) + ")" * 40 + ";\n\t\tx->PrintLine();"), "", True))
    out.append(("2,100 chained additions (refused: the limit is 2,000)",
                program("a := 1;\n\t\tx := " + " + ".join(["a"] * 2100) + ";\n\t\tx->PrintLine();"), "", False))

    # an operand analyzed twice doubles the time at every level: see above
    def alternating(count, operands, ops="+-"):
        return operands[0] + "".join(" %s %s" % (ops[i % len(ops)], operands[(i + 1) % len(operands)]) for i in range(count))

    for count in (30, 100, 900):
        out.append(("%d alternating + and -" % count,
                    program("a := 1; b := 2;\n\t\tx := " + alternating(count, ["a", "b"]) + ";\n\t\tx->PrintLine();"), "", True))
    mixed = ["a", "(b * 3)", "b % 2", "\"four\"->Size()", "c->As(Int)", "(a > b ? a : b)", "\"{$a}{$b}\"->Size()", "(a + b - 1)"]
    out.append(("400 alternating + and - of products, calls, casts, ternaries and strings",
                program("a := 1; b := 2; c := 2.5;\n\t\tx := " + alternating(400, mixed) + ";\n\t\tx->PrintLine();"), "", True))
    out.append(("900 of + - * in turn",
                program("a := 1; b := 2;\n\t\tx := " + alternating(900, ["a", "b"], "+-*") + ";\n\t\tx->PrintLine();"), "", True))
    out.append(("a string and 900 alternating sums joined to it",
                program("a := 1; b := 2;\n\t\tx := \"\" + (" + alternating(900, ["a", "b"]) + ") + \"end\";\n\t\tx->PrintLine();"), "", True))
    # (refused on every platform: an operand stack holds 1,000 words)
    out.append(("2,000 alternating + and -",
                program("a := 1; b := 2;\n\t\tx := " + alternating(2000, ["a", "b"]) + ";\n\t\tx->PrintLine();"), "", None))

    link = ("class G {\n\t@v : Int;\n\tNew(v : Int) { @v := v; }\n\tmethod : public : Me() ~ G { return @self; }\n"
            "\tmethod : public : W(o : Int) ~ G { @v += o; return @self; }\n\tmethod : public : V() ~ Int { return @v; }\n"
            "\tfunction : Id() ~ (Int) ~ Int { return \\(Int) ~ Int : (q) => q; }\n}\n\n")
    deep = 40
    for name, opened, closed in (("calls nested in a later call of a chain", "g->Me()->W(", ")->V()"),
                                 ("builders nested in each other", "G->New(1)->W(", ")->V()"),
                                 ("calls of a function value", "f(", ")"),
                                 ("curried calls", "G->Id()(", ")"),
                                 ("holders made of holders", "IntRef->New(", ")->Get()"),
                                 ("arrays sized by arrays", "Int->New[", "]->Size()")):
        text = "a := 1; g := G->New(1); f := G->Id();\n\t\tx := " + opened * deep + "a" + closed * deep + ";\n\t\t(x + g->V() + f(a))->PrintLine();"
        out.append(("%d %s" % (deep, name), program(text, link), "gen_collect", True))

    out.append(("1,000 chained ??", program("s : String := Nil;\n\t\tx := " + " ?? ".join(["s"] * 1000) + ";\n\t\tx->PrintLine();"), "", True))
    # LIMIT_SHAPES: refused for depth where they do not compile
    for count in (1500, 3000, 100000):
        out.append(("%d chained ??" % count,
                    program("s : String := Nil;\n\t\tx := " + " ?? ".join(["s"] * count) + ";\n\t\tx->PrintLine();"), "", DEPTH))
    for count in (2200, 2250, 20000):
        for op in ("&", "|"):
            out.append(("%d chained %s" % (count, op),
                        program("b := args->Size() = 0;\n\t\tx := " + (" %s " % op).join(["b"] * count) + ";\n\t\tx->PrintLine();"), "", DEPTH))
    for count in (400, 2000, 20000):
        out.append(("a chain of %d calls" % count,
                    program("g := G->New(1);\n\t\tx := g" + "->Me()" * count + "->V();\n\t\tx->PrintLine();", link), "", DEPTH))
        out.append(("%d ternaries, each the last branch of the one before" % count,
                    program("b := args->Size() = 0;\n\t\tx := " + "b ? 1 : (" * count + "2" + ")" * count + ";\n\t\tx->PrintLine();"), "", DEPTH))
        out.append(("%d lambdas in each other" % count,
                    program("".join("f%d := \\() ~ Int : () => { " % i for i in range(count)) + "return 1;" + " }; return 2;" * (count - 1) + " };"), "", DEPTH))

    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib")
    failures = []

    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + str(detail)[-500:]))
        if not cond:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="ceiling-") as work:
        for name, text, libs, must_compile in cases():
            src = os.path.join(work, "gen.obs")
            with open(src, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            obe = os.path.join(work, "gen.obe")
            if os.path.exists(obe):
                os.remove(obe)
            cmd = [obc, "-src", src, "-dest", obe] + (["-lib", libs] if libs else [])
            start = time.time()
            try:
                p = subprocess.run(cmd, cwd=work, env=env, capture_output=True, timeout=CEILING)
            except subprocess.TimeoutExpired:
                check("%s: answered within %d s" % (name, CEILING), False)
                continue
            elapsed = time.time() - start
            out = (p.stdout + p.stderr).decode("utf-8", "replace")
            # obc exits 0 (compiled) or with a small status (refused); anything else is a crash
            if not 0 <= p.returncode <= 9:
                check("%s: obc answers (it ended with status %d)" % (name, p.returncode), False, out)
            elif must_compile == DEPTH:
                check("%s: %s (%.1f s)" % (name, "refused" if p.returncode else "compiled", elapsed), p.returncode == 0 or out.count(DEPTH) == 1, out)
            elif must_compile is None:
                check("%s: answered (%.1f s)" % (name, elapsed), p.returncode == 0 or ".obs:(" in out, out)
            elif must_compile:
                check("%s: compiled (%.1f s)" % (name, elapsed), p.returncode == 0 and os.path.exists(obe), out)
            else:
                check("%s: refused (%.1f s)" % (name, elapsed), p.returncode != 0 and not os.path.exists(obe), out)

    if failures:
        print("FAIL: %d check(s) failed" % len(failures))
        return 1
    print("PASS: every generated shape is answered within %d s" % CEILING)
    return 0


if __name__ == "__main__":
    sys.exit(main())
