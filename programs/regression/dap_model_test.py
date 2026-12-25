"""Debugging a probabilistic model over DAP: a `model` is written out as a class by the parser, and its
body is read from the user's own lines. Each check names what a client would see go wrong.

 1. a breakpoint on a line in a model body binds to that line, and stops on it
 2. the top frame is the model's function, in the user's file, on that line, and the frame below is `Main`
    at the line of the `infer` that is running the model
 3. the locals are the model's own: its parameter, and what each `sample` and local got
 4. `sample` gives a different value on each run of the model, and the program prints its answer
 5. evaluate reads a parameter and a local of the model from the stopped frame
 6. next steps from one line of the body to the next, not into the glue the compiler wrote
 7. a breakpoint on a blank line after the model binds to the next line that has code
 8. a breakpoint on the model's header stops at the entry of the model's function, once for each run of the model
    (it stopped three times, in the code the compiler wrote around the body: once for the model and once per run)
 9. a Bool the model samples is shown as true or false, in Variables and in evaluate
10. the trace the compiler passes to the model's function is not among its locals
11. evaluate of a comparison of Floats answers true or false
12. a name of the program that starts like the compiler's old names ('prob__total') is shown in the Locals of a model
    and of an ordinary method; what the compiler wrote (a '$' inside the name) is not
13. a breakpoint in a lambda the user wrote in a model binds and stops there, as one in a lambda outside a model
    does, and next walks its lines (the model's lambdas had no lines at all, as if the compiler had written them)
"""

import json
import os
import subprocess
import sys
import threading
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", ".."))
PLATFORM = os.environ.get("DAP_TEST_PLATFORM", "x64")

# A runner that already knows the deploy tree passes it down rather than
# letting each test guess; the probe below is the fallback for a direct run.
DEPLOY_DIR = None
for candidate in [
    os.path.abspath(p) for p in [os.environ.get("DAP_TEST_DEPLOY_DIR")] if p
] + [
    os.path.join(REPO_ROOT, "core", "release", f"deploy-{PLATFORM}"),
    os.path.join(REPO_ROOT, "core", "release", "deploy"),
]:
    if os.path.isdir(candidate):
        DEPLOY_DIR = candidate
        break
if DEPLOY_DIR is None:
    print("ERROR: could not find deploy directory under core/release/", file=sys.stderr)
    sys.exit(2)

OBD = os.path.join(DEPLOY_DIR, "bin", "obd.exe" if os.name == "nt" else "obd")
LIB_PATH = os.path.join(DEPLOY_DIR, "lib")
SRC_DIR = SCRIPT_DIR
SRC_FILE = os.path.join(SRC_DIR, "dap_model_test.obs")
PROG = os.path.join(SRC_DIR, "dap_model_test.obe")

HEADER_LINE = 10         # `model Coin(p : Float) ~ Bool {`
SAMPLE_LINE = 11         # `heads := sample Bernoulli(p);`
WEIGHT_LINE = 12         # `weight := 0.5;`
OBSERVE_LINE = 13        # `observe heads | (weight > 0.1);`
RETURN_LINE = 14         # `return heads;`
BLANK_LINE = 16          # between the model and the class
INFER_LINE = 20          # `posterior := infer Coin(bias) using enumerate();`
PRINT_LINE = 23          # `"chance={$chance} total={$prob__total}"->PrintLine();`, after `prob__total := 42;`
OUTSIDE_LAMBDA_LINE = 30 # `y := x * 2;` in the lambda of ModelDebug->Twice
MODEL_LAMBDA_LINE = 39   # the same line in the lambda of the model Doubled

if not os.path.exists(PROG):
    print(f"ERROR: {PROG} not found - run run_dap_tests.sh first to build it", file=sys.stderr)
    sys.exit(2)

passed = 0
failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print(f"  [PASS] {name}")
    else:
        failed += 1
        print(f"  [FAIL] {name}: {detail}")


class Session:
    """One obd --dap session."""

    def __init__(self):
        env = os.environ.copy()
        env["OBJECK_LIB_PATH"] = LIB_PATH
        self.proc = subprocess.Popen(
            [OBD, "--dap"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            env=env, bufsize=0,
        )
        self.events = []
        self.lock = threading.Lock()
        self.seq = 1
        threading.Thread(target=self._reader, daemon=True).start()
        self.send("initialize", {"adapterID": "objeck"})
        self.wait_response("initialize")

    def _read_msg(self):
        header = b""
        while not header.endswith(b"\r\n\r\n"):
            c = self.proc.stdout.read(1)
            if not c:
                return None
            header += c
        length = int(header.decode().split("Content-Length: ")[1].split("\r\n")[0])
        return json.loads(self.proc.stdout.read(length).decode("utf-8"))

    def _reader(self):
        while True:
            m = self._read_msg()
            if m is None:
                return
            with self.lock:
                self.events.append(m)

    def send(self, command, args=None):
        msg = {"seq": self.seq, "type": "request", "command": command}
        self.seq += 1
        if args is not None:
            msg["arguments"] = args
        body = json.dumps(msg).encode()
        try:
            self.proc.stdin.write(b"Content-Length: " + str(len(body)).encode() + b"\r\n\r\n" + body)
            self.proc.stdin.flush()
        except OSError:
            pass

    def wait_for(self, predicate, timeout=10.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            with self.lock:
                for i, m in enumerate(self.events):
                    if predicate(m):
                        self.events.pop(i)
                        return m
            time.sleep(0.05)
        return None

    def wait_response(self, command, timeout=10.0):
        return self.wait_for(lambda m: m.get("command") == command and m.get("type") == "response", timeout)

    def wait_event(self, event, timeout=10.0):
        return self.wait_for(lambda m: m.get("event") == event, timeout)

    def request(self, command, args=None, timeout=10.0):
        self.send(command, args)
        return self.wait_response(command, timeout)

    def start(self, lines):
        """Launch with breakpoints on `lines`; the response of setBreakpoints."""
        self.request("launch", {"program": PROG, "sourceDir": SRC_DIR})
        resp = self.request("setBreakpoints", {"source": {"path": SRC_FILE},
                                               "breakpoints": [{"line": n} for n in lines]})
        self.request("configurationDone")
        return resp

    def frames(self):
        st = self.request("stackTrace", {"threadId": 1})
        return st.get("body", {}).get("stackFrames", []) if st else []

    def locals(self, frame):
        sc = self.request("scopes", {"frameId": frame["id"]})
        for scope in sc.get("body", {}).get("scopes", []) if sc else []:
            if scope["name"] == "Locals":
                resp = self.request("variables", {"variablesReference": scope["variablesReference"]})
                return {v["name"]: v["value"] for v in resp.get("body", {}).get("variables", [])} if resp else {}
        return {}

    def locals_full(self, frame):
        """Each local of the frame as the client was given it: name -> {value, type, ...}."""
        sc = self.request("scopes", {"frameId": frame["id"]})
        for scope in sc.get("body", {}).get("scopes", []) if sc else []:
            if scope["name"] == "Locals":
                resp = self.request("variables", {"variablesReference": scope["variablesReference"]})
                return {v["name"]: v for v in resp.get("body", {}).get("variables", [])} if resp else {}
        return {}

    def evaluate(self, expression, frame):
        resp = self.request("evaluate", {"expression": expression, "context": "watch", "frameId": frame["id"]})
        return resp.get("body", {}).get("result") if resp and resp.get("success") else None

    def close(self):
        self.send("disconnect")
        self.wait_response("disconnect", timeout=3.0)
        try:
            self.proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            self.proc.kill()


# ============================================
# Tests 1-5: breakpoints in the body, the frame, the locals, a value per run, evaluate
# ============================================
s = Session()
bps = s.start([OBSERVE_LINE])
bp = (bps or {}).get("body", {}).get("breakpoints", [{}])[0]
check("a breakpoint in a model body is verified on the line it was set on",
      bp.get("verified") is True and bp.get("line") == OBSERVE_LINE, f"got: {bp}")

values = []
top = None
below = None
st = s.wait_event("stopped", timeout=20.0)
check("it stops", st is not None and st.get("body", {}).get("reason") == "breakpoint", f"got: {st}")
if st:
    frames = s.frames()
    top = frames[0] if frames else None
    below = frames[-1] if frames else None
    check("the top frame is the model's function, in the user's file, on the breakpoint line",
          top is not None and "Coin" in top["name"] and top.get("source", {}).get("name") == "dap_model_test.obs"
          and top["line"] == OBSERVE_LINE, f"got: {top}")
    check("the bottom frame is Main, at the line of the infer that runs the model",
          below is not None and "Main" in below["name"] and below["line"] == INFER_LINE, f"got: {below}")

    shown = s.locals(top)
    check("the locals are the model's parameter and what its sample and local hold",
          shown.get("p") == "0.25" and shown.get("weight") == "0.5" and "heads" in shown, f"got: {shown}")
    check("the trace the compiler passes to the function is not among the locals",
          not [name for name in shown if name.startswith("prob") and name != "prob__total" or "$" in name], f"got: {sorted(shown)}")
    check("a local of the model named like the compiler's old trace is the program's, and is shown",
          shown.get("prob__total") == "5", f"got: {sorted(shown)}")
    check("the locals are exactly the model's own: p, heads, weight, prob__total",
          sorted(shown) == ["heads", "p", "prob__total", "weight"], f"got: {sorted(shown)}")
    check("evaluate reads it", s.evaluate("prob__total", top) == "5", f"got: {s.evaluate('prob__total', top)!r}")
    check("a Bool the model samples is true or false, and is a Bool", s.locals_full(top).get("heads", {}).get("type") == "Bool",
          f"got: {s.locals_full(top).get('heads')}")
    check("evaluate of that Bool answers true or false", s.evaluate("heads", top) in ("true", "false"),
          f"got: {s.evaluate('heads', top)!r}")
    check("evaluate of a comparison of Floats is true when it is", s.evaluate("p < 0.5", top) == "true",
          f"got: {s.evaluate('p < 0.5', top)!r}")
    check("and false when it is not", s.evaluate("p > 0.5", top) == "false", f"got: {s.evaluate('p > 0.5', top)!r}")
    check("and a comparison of a Float with a local", s.evaluate("weight > p", top) == "true",
          f"got: {s.evaluate('weight > p', top)!r}")
    values.append(shown.get("heads"))
    check("evaluate reads the model's parameter from the stopped frame", s.evaluate("p", top) == "0.25",
          f"got: {s.evaluate('p', top)}")
    check("evaluate reads a local of the model", s.evaluate("weight", top) == "0.5",
          f"got: {s.evaluate('weight', top)}")
    check("evaluate computes with them", s.evaluate("p * 2.0", top) == "0.5", f"got: {s.evaluate('p * 2.0', top)}")

    # the second run of the model: enumerate takes the other outcome of the one sample
    s.request("continue", {"threadId": 1})
    st2 = s.wait_event("stopped", timeout=20.0)
    check("it stops again on the next run of the model", st2 is not None, f"got: {st2}")
    if st2:
        frames2 = s.frames()
        again = frames2[0] if frames2 else None
        values.append(s.locals(again).get("heads") if again else None)
    check("the sample has the other outcome on the second run", values == ["false", "true"], f"got: {values}")

    # no more runs: the program ends, and prints what it found
    s.request("continue", {"threadId": 1})
    out = ""
    end = time.time() + 20
    while time.time() < end:
        m = s.wait_for(lambda m: m.get("event") in ("output", "terminated", "stopped"), timeout=5.0)
        if m is None:
            break
        if m.get("event") == "output":
            out += m.get("body", {}).get("output", "")
        elif m.get("event") == "terminated":
            break
        else:
            s.request("continue", {"threadId": 1})
    check("the program runs to its end and prints the posterior", "chance=0.25" in out, f"got output: {out!r}")
s.close()

# ============================================
# Test 6: next walks the body's lines
# ============================================
s = Session()
s.start([SAMPLE_LINE])
st = s.wait_event("stopped", timeout=20.0)
walked = []
if st:
    for _ in range(3):
        frames = s.frames()
        walked.append(frames[0]["line"] if frames else None)
        s.request("next", {"threadId": 1})
        if not s.wait_event("stopped", timeout=10.0):
            break
check("next goes from the sample to the next lines of the body", walked == [SAMPLE_LINE, WEIGHT_LINE, OBSERVE_LINE],
      f"got: {walked}")
s.close()

# ============================================
# Test 7: a blank line after the model binds forward, to a line that has code
# ============================================
s = Session()
bps = s.start([BLANK_LINE])
bp = (bps or {}).get("body", {}).get("breakpoints", [{}])[0]
check("a breakpoint on a blank line after the model is accepted", bp.get("verified") is True, f"got: {bp}")
st = s.wait_event("stopped", timeout=20.0)
frames = s.frames() if st else []
check("and stops in the class that follows, not in the model",
      bool(frames) and "ModelDebug" in frames[0]["name"] and frames[0]["line"] > BLANK_LINE, f"got: {frames[:1]}")
s.close()

# ============================================
# Test 8: a breakpoint on the header binds to the body, and stops once for each run of the model
# ============================================
s = Session()
bps = s.start([HEADER_LINE])
bp = (bps or {}).get("body", {}).get("breakpoints", [{}])[0]
check("a breakpoint on the header of a model is accepted", bp.get("verified") is True, f"got: {bp}")
stops = []
end = time.time() + 30
while time.time() < end:
    m = s.wait_for(lambda m: m.get("event") in ("stopped", "terminated"), timeout=10.0)
    if m is None or m.get("event") == "terminated":
        break
    frames = s.frames()
    stops.append((frames[0]["name"], frames[0]["line"]) if frames else None)
    s.request("continue", {"threadId": 1})
# the header is where the function that holds the body starts, so the stop is at its entry, as at the header of
# any function: once for each run of the model, and in the model's own function
check("it stops at the entry of the model's function, once for each of the two runs, and nowhere else",
      len(stops) == 2 and all(stop and "Coin->Run" in stop[0] and stop[1] == HEADER_LINE for stop in stops), f"got: {stops}")
s.close()

# ============================================
# Test 12: an ordinary method's local named prob__total is in the Locals, beside what the model left out
# ============================================
s = Session()
s.start([PRINT_LINE])
st = s.wait_event("stopped", timeout=20.0)
frames = s.frames() if st else []
shown = s.locals(frames[0]) if frames else {}
check("it stops in Main on the line after the local", bool(frames) and "Main" in frames[0]["name"] and frames[0]["line"] == PRINT_LINE,
      f"got: {frames[:1]}")
check("a local of Main named prob__total is shown, with its value", shown.get("prob__total") == "42", f"got: {sorted(shown)}")
check("with the others of Main, and nothing the compiler wrote", sorted(shown) == ["args", "bias", "chance", "posterior", "prob__total"],
      f"got: {sorted(shown)}")
check("evaluate reads it", frames and s.evaluate("prob__total", frames[0]) == "42",
      f"got: {s.evaluate('prob__total', frames[0]) if frames else None!r}")
s.close()


# ============================================
# Test 13: a lambda of the user's in a model has its lines, as one outside a model has
# ============================================
for where, line, given, doubled in (("outside a model", OUTSIDE_LAMBDA_LINE, "4", "8"), ("in a model", MODEL_LAMBDA_LINE, "3", "6")):
    s = Session()
    bps = s.start([line])
    bp = (bps or {}).get("body", {}).get("breakpoints", [{}])[0]
    check(f"a breakpoint in a lambda {where} is verified on its line", bp.get("verified") is True and bp.get("line") == line, f"got: {bp}")
    st = s.wait_event("stopped", timeout=20.0)
    frames = s.frames() if st else []
    check(f"it stops there, and the lambda {where} is the top frame", bool(frames) and frames[0]["line"] == line, f"got: {frames[:1]}")
    check(f"the lambda's parameter is shown {where}", bool(frames) and s.locals(frames[0]).get("x") == given,
          f"got: {s.locals(frames[0]) if frames else None}")
    after = None
    if frames:
        s.request("next", {"threadId": 1})
        if s.wait_event("stopped", timeout=10.0):
            after = s.frames()[0]
    check(f"next goes to the lambda's next line {where}", after is not None and after["line"] == line + 1, f"got: {after}")
    check(f"and its local holds the value {where}", after is not None and s.locals(after).get("y") == doubled,
          f"got: {s.locals(after) if after else None}")
    s.close()


print("")
print("========================================")
print(f"  Results: {passed} passed, {failed} failed")
print("========================================")
sys.exit(1 if failed else 0)
