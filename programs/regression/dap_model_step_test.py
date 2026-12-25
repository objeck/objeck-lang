"""Stepping, breakpoints, frames and names in code the compiler wrote, over DAP.

A `model` is written out as a class with a function that holds the body and the glue around it (a lambda and the
function that makes the ProbModel). The glue has no line of the user's. It was given line 0, and the debugger
stopped on any line above -1: stepping into a model stopped at line 0 of the user's file. The same switch hid the
lines of the lambdas the user wrote in a model.

 1. step in from the statement of an `infer` goes to the model's body, then along it, and never to a line that is
    not the user's; step over stays in the caller; step out of the body comes back to the caller
 2. a breakpoint in a lambda inside a model binds to its line and stops there, and step in, over and out work in it
 3. no frame has the user's file with line 0 or less, none is the compiler's glue or has a compiler's name, and
    a frame of a library (no debug symbols) has no source
 4. completions, evaluate, setVariable, setExpression, dataBreakpointInfo and the Variables panel do not know the
    names the compiler wrote (they have a `$`, or start with `#`)
 5. evaluate reads a field of an object, an element of an array, and says what is wrong instead of ending
"""
import shutil
import sys
import tempfile

import dap_more_common as common

TEXT = """use System.AI;

model Coin() ~ Bool {    # COIN
  return sample Bernoulli(0.5);    # COIN_RET
}

model Bend(n : Int) ~ Int {    # BEND
  k := 3;    # BEND_K
  f := \\(Int) ~ Int : (x) => {    # LAM
    y := x + k;    # LAM_Y
    return y;    # LAM_RET
  };
  heads := sample Bernoulli(0.5);    # BEND_HEADS
  r := f(n);    # BEND_CALL
  return heads ? r : 0;    # BEND_RET
}

class Spot {
  @x : Int;
  @w : Float;
  @on : Bool;

  New() {
    @x := 7;
    @w := 2.5;
    @on := true;
  }
}

class Steps {
  function : Main(args : String[]) ~ Nil {
    result := infer Coin() using enumerate();    # MAIN_COIN
    chance := result->Probability(true);    # MAIN_CHANCE
    bent := infer Bend(4) using enumerate();    # MAIN_BEND
    odds := bent->Probability(7);    # MAIN_ODDS
    prob__total := 3;
    spot := Spot->New();
    ints := [11, 12, 13];
    floats := [1.5, 2.5, 3.5, 4.5];
    spots := Spot->New[2];
    spots[1] := Spot->New();
    minus := -6;
    letter := 'c';
    text := "abc";
    index := 2;
    "{$chance} {$odds}"->PrintLine();    # MAIN_PRINT
  }
}
"""

results = common.Results()
check = results.check


def line(marker):
    return common.line_of(marker, TEXT)


work = tempfile.mkdtemp(prefix="dap_model_step_")
src, obe = common.compile_fixture(work, "steps", TEXT, "ai,gen_collect")
if obe is None:
    print("  [FAIL] the fixture does not compile")
    sys.exit(1)
USER_LINES = len(TEXT.splitlines())


class Walk:
    """A session that checks the frames of every stop it makes."""

    def __init__(self, *markers):
        self.s = common.Session()
        self.s.start(obe, work, src, [line(m) for m in markers])
        self.frames = []
        self.stop()

    def stop(self):
        body, _ = self.s.stop_at()
        self.frames = self.s.frames() if body else []
        return self.where()

    def where(self):
        """(name, line) of the top frame; every frame is checked on the way."""
        for frame in self.frames:
            name = frame["name"]
            ours = frame.get("source") is not None
            if ours and not 0 < frame["line"] <= USER_LINES:
                bad_frames.append(("the user's file with no line", name, frame["line"]))
            if not ours and frame["line"] != 0:
                bad_frames.append(("a line without a file", name, frame["line"]))
            if ours != (not name.startswith("System.")):
                bad_frames.append(("the wrong source", name, frame.get("source")))
            if "$" in name or "#" in name or "->Model(" in name or "ProbTrace" in name and ours:
                bad_frames.append(("a compiler's name", name, frame["line"]))
        return (self.frames[0]["name"].split("(")[0], self.frames[0]["line"]) if self.frames else None

    def go(self, command):
        self.s.request(command, {"threadId": 1})
        return self.stop()

    def close(self):
        self.s.close()


bad_frames = []

# ---- 1. step in, over and out of a model
w = Walk("MAIN_COIN")
check("it stops at the infer", w.where() == ("Steps->Main", line("MAIN_COIN")), w.where())
path = []
for _ in range(12):
    path.append(w.go("stepIn"))
    if path[-1] is None or path[-1] == ("Steps->Main", line("MAIN_CHANCE")):
        break
# two runs of the model, each from its header (the entry of its function, as at any function) to its one statement
run = [("Coin->Run", line("COIN")), ("Coin->Run", line("COIN_RET"))]
check("step in goes to the body of the model, once for each run, and on to the next statement",
      [p for p in path if p != ("Steps->Main", line("MAIN_COIN"))] == run * 2 + [("Steps->Main", line("MAIN_CHANCE"))], path)
w.close()

w = Walk("MAIN_COIN")
path = [w.go("next") for _ in range(3)]
check("step over the infer stays in Main", path == [("Steps->Main", line(m)) for m in ("MAIN_CHANCE", "MAIN_BEND", "MAIN_ODDS")], path)
w.close()

w = Walk("COIN_RET")
first = w.where()
path = [w.go("stepOut"), w.go("stepOut")]
check("a breakpoint in the body stops there", first == ("Coin->Run", line("COIN_RET")), first)
check("step out of the body goes to the next run's breakpoint and then back to the infer in Main",
      path == [("Coin->Run", line("COIN_RET")), ("Steps->Main", line("MAIN_COIN"))], path)
w.close()

w = Walk("BEND_K")
path = [w.go("next") for _ in range(4)]
check("step over walks the statements of the body",
      path == [("Bend->Run", line(m)) for m in ("LAM", "BEND_HEADS", "BEND_CALL", "BEND_RET")], path)
w.close()

# ---- 2. the lambda in the model
s = common.Session()
s.request("launch", {"program": obe, "sourceDir": work})
answer = s.request("setBreakpoints", {"source": {"path": src}, "breakpoints": [{"line": line("LAM_Y")}, {"line": line("LAM_RET")}]})
bound = [(b.get("verified"), b.get("line")) for b in answer["body"]["breakpoints"]]
check("breakpoints in a lambda of a model bind to their lines", bound == [(True, line("LAM_Y")), (True, line("LAM_RET"))], bound)
s.close()

w = Walk("LAM_Y")
check("one stops in the lambda", w.where() == ("Bend->{lambda 0}", line("LAM_Y")), w.where())
top = w.frames[0]["id"] if w.frames else 0
check("its parameter is among the locals", w.s.local("x", top) == "4", w.s.local("x", top))
check("the frame below it is the model's body, at the call", len(w.frames) > 1 and w.frames[1]["name"].startswith("Bend->Run(")
      and w.frames[1]["line"] == line("BEND_CALL"), w.frames[:2])
check("whose parameters are the user's, without the trace", len(w.frames) > 1 and w.frames[1]["name"] == "Bend->Run(a:Int)", w.frames[:2])
path = [w.go("next"), w.go("next"), w.go("next")]
check("step over goes along the lambda and back to its caller",
      path == [("Bend->{lambda 0}", line("LAM_RET")), ("Bend->Run", line("BEND_CALL")), ("Bend->Run", line("BEND_RET"))], path)
w.close()

w = Walk("LAM_Y")
out = w.go("stepOut")
check("step out of the lambda goes to its caller", out == ("Bend->Run", line("BEND_CALL")), out)
w.close()

w = Walk("BEND_CALL")
path = [w.go("stepIn"), w.go("stepIn")]
check("step in at the call goes into the lambda", path == [("Bend->{lambda 0}", line("LAM")), ("Bend->{lambda 0}", line("LAM_Y"))], path)
w.close()

# ---- 4. the names
w = Walk("BEND_CALL")
s = w.s
top = w.frames[0]["id"] if w.frames else 0
scopes = s.request("scopes", {"frameId": top})["body"]["scopes"]
shown = {}
for scope in scopes:
    for v in s.request("variables", {"variablesReference": scope["variablesReference"]})["body"]["variables"]:
        shown[v["name"]] = v["value"]
check("the Variables panel has the model's own names", {"n", "k", "heads"} <= set(shown), sorted(shown))
check("and none of the compiler's", not [n for n in shown if "$" in n or n.startswith("#") or not n], sorted(shown))
for prefix in ("prob", "p", "#", "", "agent", "@"):
    targets = [t["label"] for t in s.request("completions", {"text": prefix, "column": len(prefix) + 1, "frameId": top})["body"]["targets"]]
    check(f"completions of {prefix!r} offer none of the compiler's names", not [t for t in targets if "$" in t or t.startswith("#") or not t], targets)
for name in ("prob$trace", "prob$", "prob$trace->Total()"):
    for context in ("repl", "watch", "hover"):
        r = s.request("evaluate", {"expression": name, "context": context, "frameId": top})
        value = r.get("body", {}).get("result", "")
        check(f"evaluate of {name!r} ({context}) is refused", r["success"] is False or value in ("", "<error>"), r)
locals_ref = scopes[0]["variablesReference"]
r = s.request("setVariable", {"variablesReference": locals_ref, "name": "prob$trace", "value": "1"})
check("setVariable of the compiler's trace is refused", r["success"] is False, r)
r = s.request("setExpression", {"expression": "prob$trace", "value": "1", "frameId": top})
check("setExpression too", r["success"] is False, r)
r = s.request("dataBreakpointInfo", {"name": "prob$trace", "variablesReference": locals_ref})
check("and it cannot be watched", r["success"] and r["body"]["dataId"] is None, r)
w.close()

# ---- 5. evaluate, and an ordinary name that looks like the compiler's old ones
w = Walk("MAIN_PRINT")
s = w.s
top = w.frames[0]["id"] if w.frames else 0
targets = [t["label"] for t in s.request("completions", {"text": "prob", "column": 5, "frameId": top})["body"]["targets"]]
check("a name of the user's own that starts like them is offered", targets == ["prob__total"], targets)
for expression, want in (
        ("prob__total", "3"), ("spot->@x", "7"), ("spot->@w", "2.5"), ("spot->@on", "true"), ("spot->@x + 1", "8"),
        ("spot->@x > 5", "true"), ("ints[1]", "12"), ("ints[index]", "13"), ("ints[1] + 1", "13"), ("floats[1]", "2.5"),
        ("floats[3]", "4.5"), ("spots[1]->@x", "7"), ("spots[0]", "Nil"), ("minus / 2", "-3"), ("minus % 4", "-2"),
        ("minus + 0.5", "-5.5"), ("letter", "c"), ("text = \"abc\"", "true"), ("text <> Nil", "true"), ("spots[0] = Nil", "true"),
        ("spot", "Spot {@x=7, @w=2.5, @on=true}")):
    r = s.request("evaluate", {"expression": expression, "context": "watch", "frameId": top})
    value = r.get("body", {}).get("result")
    check(f"evaluate {expression}", value == want, f"got {value!r}, want {want!r}")
# long enough that work per token that grows with the text (the scanner once copied all of it for
# each number) takes a minute and not a moment
deep = "(" * 500000 + "1" + ")" * 500000
long = "1" + "+1" * 500000
names = "n" + "+n" * 500000
for expression in ("@x", "ints[3]", "ints[-1]", "ints[9223372036854775807]", "ints[index][0]", "floats[4]", "minus[0]", "minus->@x", "ints->@x",
                   "spot[0]", "spots[0]->@x", "spots[5]", "spot->@none", "none", "minus / 0", "minus % 0", "ints[1.5]", "prob$", "$", "#", "[", deep, long, names):
    r = s.request("evaluate", {"expression": expression, "context": "watch", "frameId": top})
    ok = r is not None and (r["success"] is False or r.get("body", {}).get("result") == "<error>")
    check(f"evaluate {expression[:30]} is refused", ok, str(r)[:200])
r = s.request("setExpression", {"expression": "ints[index]", "value": "50", "frameId": top})
after = [s.request("evaluate", {"expression": e, "frameId": top}).get("body", {}).get("result") for e in ("ints[2]", "index")]
check("setExpression of an element sets the element, not the index", r is not None and (after == ["50", "2"] or not r["success"] and after == ["13", "2"]), (r, after))
check("the adapter is alive after them", s.request("threads") is not None and s.proc.poll() is None, s.proc.poll())
w.close()

# ---- 3. the frames of every stop above
check("every frame of every stop has a line of the user's file, or no file", not bad_frames, bad_frames[:5])

shutil.rmtree(work, ignore_errors=True)
results.finish()
