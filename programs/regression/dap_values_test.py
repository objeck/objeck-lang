"""What the debugger shows of plain values over DAP: a Bool as true or false, a comparison of Floats, and the
names the compiler wrote.

 1. a Bool local, a Bool parameter and a Bool field are shown as true or false, and their type is Bool
 2. an Int is still an Int, and a Float a Float
 3. evaluate of a Bool name answers true or false
 4. evaluate of a comparison of Floats answers true or false (it answered false for every one)
 5. evaluate of a comparison of an Int and a Float, and of 'and' / 'or' of comparisons
 6. a comparison of negative Ints is signed
 7. a hidden local of the compiler ('#index#' of 'values[pos] += 2') is not in the Locals view
 8. a conditional breakpoint on a Float comparison stops, and one that is false does not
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
SRC_FILE = os.path.join(SRC_DIR, "dap_values_test.obs")
PROG = os.path.join(SRC_DIR, "dap_values_test.obe")

with open(SRC_FILE, encoding="utf-8") as fh:
    SOURCE = fh.read().split("\n")
BREAKPOINT_LINE = next(i for i, text in enumerate(SOURCE, 1) if "# BREAKPOINT LINE" in text) + 1   # `total := ...`

if not os.path.exists(PROG):
    print(f"ERROR: {PROG} not found - run_dap_tests.py builds it", file=sys.stderr)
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

    def start(self, breakpoints):
        self.request("launch", {"program": PROG, "sourceDir": SRC_DIR})
        resp = self.request("setBreakpoints", {"source": {"path": SRC_FILE}, "breakpoints": breakpoints})
        self.request("configurationDone")
        return resp

    def frames(self):
        st = self.request("stackTrace", {"threadId": 1})
        return st.get("body", {}).get("stackFrames", []) if st else []

    def scope(self, frame, name):
        sc = self.request("scopes", {"frameId": frame["id"]})
        for scope in sc.get("body", {}).get("scopes", []) if sc else []:
            if scope["name"] == name:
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


def shown(variables, name):
    entry = variables.get(name) or {}
    return entry.get("value"), entry.get("type")


s = Session()
s.start([{"line": BREAKPOINT_LINE}])
st = s.wait_event("stopped", timeout=20.0)
check("it stops on the line", st is not None, f"got: {st}")
if st:
    top = s.frames()[0]
    check("the frame is Check", "Check" in top["name"], f"got: {top['name']}")
    local = s.scope(top, "Locals")

    check("a Bool local is true or false, and a Bool", shown(local, "done") == ("false", "Bool"), f"got {shown(local, 'done')}")
    check("a Bool parameter is true or false, and a Bool", shown(local, "flag") == ("true", "Bool"), f"got {shown(local, 'flag')}")
    check("a Bool made by a comparison is true", shown(local, "big") == ("true", "Bool"), f"got {shown(local, 'big')}")
    check("an Int is still an Int", shown(local, "count") == ("7", "Int"), f"got {shown(local, 'count')}")
    check("a Float is still a Float", shown(local, "ratio") == ("2.5", "Float"), f"got {shown(local, 'ratio')}")

    fields = s.scope(top, "Instance")
    check("a Bool field is true or false, and a Bool", shown(fields, "@ready") == ("true", "Bool"), f"got {shown(fields, '@ready')}")
    check("an Int field is still an Int", shown(fields, "@level") == ("3", "Int"), f"got {shown(fields, '@level')}")

    check("evaluate of a Bool answers true or false", s.evaluate("done", top) == "false" and s.evaluate("flag", top) == "true",
          f"got {s.evaluate('done', top)!r}, {s.evaluate('flag', top)!r}")
    check("evaluate of a comparison of Floats is true when it is", s.evaluate("ratio > 2.0", top) == "true",
          f"got {s.evaluate('ratio > 2.0', top)!r}")
    check("and false when it is not", s.evaluate("ratio < 2.0", top) == "false", f"got {s.evaluate('ratio < 2.0', top)!r}")
    check("every comparison of Floats", [s.evaluate(e, top) for e in ("ratio >= 2.5", "ratio <= 2.4", "ratio = 2.5", "ratio <> 2.5")]
          == ["true", "false", "true", "false"], f"got {[s.evaluate(e, top) for e in ('ratio >= 2.5', 'ratio <= 2.4', 'ratio = 2.5', 'ratio <> 2.5')]}")
    check("a comparison of an Int and a Float", [s.evaluate(e, top) for e in ("count > 6.5", "count < 6.5", "2.5 > count")]
          == ["true", "false", "false"], f"got {[s.evaluate(e, top) for e in ('count > 6.5', 'count < 6.5', '2.5 > count')]}")
    check("and, or and a Float comparison", [s.evaluate(e, top) for e in ("ratio > 2.0 & count = 7", "ratio < 2.0 | count < 1", "ratio < 2.0 & count = 7")]
          == ["true", "false", "false"], f"got {[s.evaluate(e, top) for e in ('ratio > 2.0 & count = 7', 'ratio < 2.0 | count < 1', 'ratio < 2.0 & count = 7')]}")
    check("a comparison of Ints is still right", [s.evaluate(e, top) for e in ("count > 6", "count < 7", "count = 7")]
          == ["true", "false", "true"], f"got {[s.evaluate(e, top) for e in ('count > 6', 'count < 7', 'count = 7')]}")
    check("a comparison of negative Ints is signed", [s.evaluate(e, top) for e in ("0 - 1 < 2", "2 > 0 - 1", "0 - 3 < 0 - 1")]
          == ["true", "true", "true"], f"got {[s.evaluate(e, top) for e in ('0 - 1 < 2', '2 > 0 - 1', '0 - 3 < 0 - 1')]}")

    check("no hidden local of the compiler is in the Locals view", not [n for n in local if n.startswith("#") or n.startswith("prob__")],
          f"got {sorted(local)}")
    check("the user's own locals are all there", {"values", "pos", "done", "count", "big", "flag", "ratio"} <= set(local),
          f"got {sorted(local)}")
s.close()

# a condition on a comparison of Floats
s = Session()
s.start([{"line": BREAKPOINT_LINE, "condition": "ratio > 2.0"}])
st = s.wait_event("stopped", timeout=20.0)
check("a breakpoint whose condition is a true comparison of Floats stops", st is not None, f"got: {st}")
s.close()

s = Session()
s.start([{"line": BREAKPOINT_LINE, "condition": "ratio > 3.0"}])
st = s.wait_event("stopped", timeout=8.0)
check("and one whose condition is false does not", st is None, f"got: {st}")
s.close()

print("")
print("========================================")
print(f"  Results: {passed} passed, {failed} failed")
print("========================================")
sys.exit(1 if failed else 0)
