"""Every DAP request, in every state of a session, with every argument missing, mistyped and out of range.

A client is another program: it can send a request twice, early, late, or with an argument that is not what the
protocol says. Two of those ended the debugger (a second `configurationDone` put a thread where one was running;
`variables` with `start: -1` read before the start of an array) and others were answered with success and did
nothing. What is asked of every request here:

 - it is answered, once, by a response that carries its seq and its command
 - a failure says why
 - the adapter is alive afterwards, and answers the next request
 - an argument of the wrong type is refused in every state, and changes nothing

The states: before `initialize`, before `launch`, launched, stopped at a breakpoint, stopped at an error, running,
and ended. Then the sequences: requests repeated and out of order, one by one, with what each must do.
"""
import concurrent.futures
import os
import shutil
import sys
import tempfile
import threading
import time

import dap_more_common as common

TEXT = """class Fuzz {
  @seen : static : Int;
  @field : Int;

  New() {
    @field := 5;
  }

  method : public : Deep(n : Int) ~ Int {
    if(n = 0) {
      ints := Int->New[20];    # DEEP_INIT
      each(i : ints) { ints[i] := i; };
      word := "word";
      return ints[3];    # DEEP
    };
    return Deep(n - 1);
  }

  function : Main(args : String[]) ~ Nil {
    n := Fuzz->New()->Deep(3);
    n->PrintLine();
    if(args->Size() > 0) {
      if(args[0]->Equals("spin")) {
        while(true) { @seen += 1; System.Concurrency.Thread->Sleep(1); };
      }
      else if(args[0]->Equals("fail")) {
        none := Nil->As(String);
        none->Size()->PrintLine();    # FAIL
      }
      else if(args[0]->Equals("print")) {
        text := "";
        for(i := 0; i < 99; i += 1;) { text += "x"; };
        for(i := args[1]->ToInt(); i > 0; i -= 1;) { text->PrintLine(); };
        "last"->PrintLine();
        Runtime->Exit(7);
      }
      else if(args[0]->Equals("exit")) {
        Runtime->Exit(7);
      };
    };
  }
}
"""

results = common.Results()

work = tempfile.mkdtemp(prefix="dap_fuzz_")
src, obe = common.compile_fixture(work, "fuzz", TEXT)
if obe is None:
    print("  [FAIL] the fixture does not compile")
    sys.exit(1)


def line(marker):
    return common.line_of(marker, TEXT)


HUGE = 2 ** 63
INT, STR, BOOL, OBJ, LIST = "int", "str", "bool", "obj", "list"
# What each argument is, of every request the adapter has
COMMANDS = {
    "initialize": {"adapterID": None, "supportsVariablePaging": BOOL, "supportsProgressReporting": BOOL, "supportsInvalidatedEvent": BOOL},
    "launch": {"program": STR, "sourceDir": STR, "args": STR},
    "attach": {},
    "configurationDone": {},
    "setBreakpoints": {"source": OBJ, "breakpoints": LIST},
    "setFunctionBreakpoints": {"breakpoints": LIST},
    "setExceptionBreakpoints": {"filters": LIST},
    "setDataBreakpoints": {"breakpoints": LIST},
    "dataBreakpointInfo": {"name": STR, "variablesReference": INT, "frameId": INT},
    "breakpointLocations": {"source": OBJ, "line": INT, "endLine": INT},
    "loadedSources": {},
    "threads": {},
    "stackTrace": {"threadId": INT, "startFrame": INT, "levels": INT},
    "scopes": {"frameId": INT},
    "variables": {"variablesReference": INT, "start": INT, "count": INT, "filter": STR, "format": OBJ},
    "evaluate": {"expression": STR, "context": STR, "frameId": INT, "format": OBJ},
    "setVariable": {"variablesReference": INT, "name": STR, "value": STR},
    "setExpression": {"expression": STR, "value": STR, "frameId": INT},
    "completions": {"text": STR, "column": INT, "line": INT, "frameId": INT},
    "exceptionInfo": {"threadId": INT},
    "disassemble": {"memoryReference": STR, "offset": INT, "instructionOffset": INT, "instructionCount": INT, "resolveSymbols": BOOL},
    "stepInTargets": {"frameId": INT},
    "gotoTargets": {"source": OBJ, "line": INT},
    "goto": {"threadId": INT, "targetId": INT},
    "cancel": {"requestId": INT, "progressId": STR},
    "continue": {"threadId": INT},
    "next": {"threadId": INT},
    "stepIn": {"threadId": INT, "targetId": INT},
    "stepOut": {"threadId": INT},
    "pause": {"threadId": INT},
    "source": {"sourceReference": None},
    "modules": {},
    "reverseContinue": {},
    "restart": {},
    "terminate": {"restart": BOOL},
    "disconnect": {"restart": BOOL, "terminateDebuggee": BOOL, "suspendDebuggee": BOOL},
    "noSuchRequest": {},
    "": {},
}
# After one of these succeeds the session is in another state (or gone), so the next request gets a new one
MOVES = {"launch", "configurationDone", "continue", "next", "stepIn", "stepOut", "pause", "goto", "restart", "terminate", "disconnect"}
WRONG = {
    INT: ["1", 1.5, True, [], {}, HUGE, -HUGE - 1, 1e300],
    STR: [1, True, [], {}, 1.5],
    BOOL: [1, "true", [], {}],
    OBJ: [1, "x", [], True],
    LIST: [1, "x", {}, True, [1], [[]]],
}
# Of the right type: any answer will do, as long as there is one
ODD = {
    INT: [-1, 0, 1, 2 ** 31 - 1, 2 ** 31, -2 ** 31, 2 ** 32 + 1, 2 ** 62, 100000, 100000000, 200000003, 300000000],
    STR: ["", " ", "x", "\u00e9\U0001f600", "\0", "%s%n", "-1", "9" * 40, "mem", "word", "a" * 70000],
    BOOL: [True, False],
    OBJ: [{}, {"path": 1}, {"path": ""}, {"path": "nowhere.obs"}, {"hex": 1}, {"hex": True}],
    LIST: [[], [{}], [{"line": -1}], [{"line": 0}], [{"line": 2 ** 40}], [{"line": "1"}], [{"line": None}], [{"name": ""}], [{"name": 3}],
           [{"dataId": 1}], [{"dataId": ""}], [{"condition": 7, "line": 5}], [{"condition": "((", "line": 5}], [{"hitCondition": "x", "line": 5}]],
}


def valid(command):
    """Arguments the request can be carried out with, when the state allows."""
    top = {"frameId": 4}
    return {
        "initialize": {"adapterID": "fuzz"},
        "launch": {"program": obe, "sourceDir": work, "args": "spin"},
        "setBreakpoints": {"source": {"path": src}, "breakpoints": [{"line": line("DEEP")}]},
        "setFunctionBreakpoints": {"breakpoints": [{"name": "Fuzz->Deep"}]},
        "setExceptionBreakpoints": {"filters": ["uncaught"]},
        "setDataBreakpoints": {"breakpoints": [{"dataId": "n"}]},
        "dataBreakpointInfo": {"name": "n"},
        "breakpointLocations": {"source": {"path": src}, "line": 1, "endLine": 30},
        "stackTrace": {"threadId": 1, "startFrame": 0, "levels": 20},
        "scopes": top,
        "variables": {"variablesReference": 100000004, "start": 0, "count": 1},
        "evaluate": {"expression": "n", **top},
        "setVariable": {"variablesReference": 100000004, "name": "n", "value": "2"},
        "setExpression": {"expression": "n", "value": "2", **top},
        "completions": {"text": "n", "column": 2, **top},
        "disassemble": {"memoryReference": "0x1", "instructionCount": 5},
        "stepInTargets": top,
        "gotoTargets": {"source": {"path": src}, "line": line("DEEP")},
        "goto": {"threadId": 1, "targetId": 0},
        "cancel": {"requestId": 1},
    }.get(command, {"threadId": 1} if "threadId" in COMMANDS[command] else {})


# ---- the states
def fresh():
    return common.Session(handshake=False)


def initialized():
    return common.Session(init={"supportsVariablePaging": True})


def launched(args="spin"):
    s = initialized()
    s.request("launch", {"program": obe, "sourceDir": work, "args": args})
    return s


def stopped(args="spin"):
    s = launched(args)
    s.request("setBreakpoints", {"source": {"path": src}, "breakpoints": [{"line": line("DEEP")}]})
    s.request("configurationDone")
    assert s.wait_event("stopped", 20), "the fixture did not stop"
    return s


def failed():
    s = launched("fail")
    s.request("setExceptionBreakpoints", {"filters": ["uncaught"]})
    s.request("configurationDone")
    assert s.wait_event("stopped", 20), "the fixture did not stop at its error"
    return s


def running():
    s = launched("spin")
    s.request("configurationDone")
    assert s.wait_for(lambda m: m.get("event") == "output" and "3" in m["body"]["output"], 20), "the fixture did not run"
    return s


def ended():
    s = launched("")
    s.request("configurationDone")
    assert s.wait_event("terminated", 20), "the fixture did not end"
    return s


STATES = [("before initialize", fresh), ("before launch", initialized), ("launched", launched), ("stopped", stopped),
          ("stopped at an error", failed), ("running", running), ("ended", ended)]
QUICK = {"stopped"}    # the state in which every odd value is tried too; the others get the wrong ones and a sample


def cases(state):
    """(command, arguments, must it be refused?)"""
    for command, spec in COMMANDS.items():
        base = valid(command)
        yield command, None, False
        yield command, {}, False
        yield command, base, False
        for bad in ([], "x", 1, True):
            yield command, bad, True
        for name, kind in spec.items():
            if kind is None:
                continue
            yield command, {k: v for k, v in base.items() if k != name}, False
            yield command, {**base, name: None}, False
            for value in WRONG[kind]:
                # a line or a count outside the file is answered as a place there is nothing at
                loose = value in (HUGE, -HUGE - 1) and command == "completions" and name == "column"
                yield command, {**base, name: value}, not loose
            for value in ODD[kind] if state in QUICK else ODD[kind][:3]:
                yield command, {**base, name: value}, False


def short(args):
    text = repr(args)
    return text if len(text) < 160 else text[:150] + "..."


def sweep(state, make):
    """Sends every case in one state; returns (requests sent, what went wrong)."""
    problems = []
    sent = 0
    session = make()

    def ask(command, args):
        return session.wait_response_to(session.send(command, args), 15)

    for command, args, refused in cases(state):
        sent += 1
        case = f"{command} {short(args)}"
        answer = ask(command, args)
        if answer is None:
            problems.append(f"{case}: no answer (exit code {session.proc.poll()})")
            session.proc.kill()
            session = make()
            continue
        if answer.get("command") != command:
            problems.append(f"{case}: answered as {answer.get('command')!r}")
        if not answer["success"] and not answer.get("message"):
            problems.append(f"{case}: refused without a reason")
        if "json.exception" in (answer.get("message") or ""):
            problems.append(f"{case}: an internal error for an answer: {answer['message']}")
        if refused and answer["success"]:
            problems.append(f"{case}: accepted")
        # 'initialize' is taken in every state, and moves only the first
        moved = answer["success"] and (command in MOVES or command == "initialize" and state == "before initialize")
        if not (moved and command in ("terminate", "disconnect")) and ask("threads", None) is None:
            problems.append(f"{case}: no answer to the request after it (exit code {session.proc.poll()})")
            session.proc.kill()
            session = make()
        elif moved:
            code = session.close()
            if code != 0:
                problems.append(f"{case}: the session ended with exit code {code}")
            session = make()
    code = session.close()
    if code != 0:
        problems.append(f"the session ended with exit code {code}")
    return sent, problems


total = 0
with concurrent.futures.ThreadPoolExecutor(len(STATES)) as pool:
    for (state, _), done in zip(STATES, [pool.submit(sweep, *entry) for entry in STATES]):
        sent, problems = done.result()
        total += sent
        results.check(f"every request is answered: {state}", not problems, f"{len(problems)} problems\n      " + "\n      ".join(problems[:12]))
print(f"  ({total} requests)")

# ---- the sequences
check = results.check


def ok(answer):
    return answer is not None and answer["success"]


def no(answer):
    return answer is not None and not answer["success"] and bool(answer.get("message"))


s = stopped()
check("a second configurationDone is refused", no(s.request("configurationDone")))
check("the program is still where it was", len(s.frames()) == 5, s.frames())
check("a second launch is refused", no(s.request("launch", {"program": obe, "sourceDir": work})))
check("and leaves the session as it was", len(s.frames()) == 5, s.frames())
again = s.request("initialize", {"adapterID": "fuzz"})
check("a second initialize answers the capabilities", ok(again) and again["body"].get("supportsConfigurationDoneRequest"), again)
check("without starting the configuration again", len(s.events_named("initialized")) == 1, s.events_named("initialized"))
top = s.frames()[0]["id"]
locals_ref = s.request("scopes", {"frameId": top})["body"]["scopes"][0]["variablesReference"]
everything = [v["name"] for v in s.request("variables", {"variablesReference": locals_ref})["body"]["variables"]]
for args, want in (({"start": 1}, everything[1:]), ({"start": 1, "count": 1}, everything[1:2]), ({"count": 0}, everything),
                   ({"start": 0, "count": 2 ** 31 - 1}, everything), ({"start": 2 ** 31 - 1, "count": 2 ** 31 - 1}, []), ({"start": None, "count": None}, everything)):
    got = [v["name"] for v in s.request("variables", {"variablesReference": locals_ref, **args})["body"]["variables"]]
    check(f"variables {args}", got == want, f"got {got}, want {want}")
for args in ({"start": -1}, {"count": -1}, {"start": -1, "count": 5}, {"start": -2 ** 31}, {"start": 2 ** 32}, {"start": "1"}, {"count": 1.0}):
    check(f"variables {args} is refused", no(s.request("variables", {"variablesReference": locals_ref, **args})))
names = [f["name"] for f in s.frames()]
for args, want in (({"startFrame": 1, "levels": 2}, names[1:3]), ({"levels": 1}, names[:1]), ({"startFrame": 5}, []), ({"startFrame": 2 ** 31 - 1, "levels": 2 ** 31 - 1}, [])):
    body = s.request("stackTrace", {"threadId": 1, **args})["body"]
    check(f"stackTrace {args}", [f["name"] for f in body["stackFrames"]] == want and body["totalFrames"] == 5, body)
for args in ({"startFrame": -1}, {"levels": -1}, {"levels": "2"}):
    check(f"stackTrace {args} is refused", no(s.request("stackTrace", {"threadId": 1, **args})))
for frame in (-1, 0, 6, 1000, 2 ** 31 - 1):    # the frames are 1 to 5; 0 is the VM's own
    for command, args in (("scopes", {}), ("evaluate", {"expression": "n"}), ("setExpression", {"expression": "n", "value": "9"}), ("completions", {"text": "n", "column": 2}),
                          ("stepInTargets", {})):
        check(f"{command} of frame {frame} is refused", no(s.request(command, {"frameId": frame, **args})))
for ref in (-1, 0, 7, 1000, 150000, 99999999, 100000099, 200000099, 399999999, 2 ** 31 - 1):
    check(f"variables of reference {ref} is refused", no(s.request("variables", {"variablesReference": ref})))
    check(f"setVariable of reference {ref} is refused", no(s.request("setVariable", {"variablesReference": ref, "name": "n", "value": "9"})))
check("none of them changed n", s.local("n", top) == "0", s.local("n", top))

# a bad request does not take away the breakpoints that are set; a line no file has is answered as unverified
def set_lines(lines):
    return s.request("setBreakpoints", {"source": {"path": src}, "breakpoints": [{"line": n} for n in lines]})


check("setBreakpoints with a line that is no number is refused", no(set_lines([line("DEEP_INIT"), "4"])))
s.request("restart")
check("and the breakpoint that was set still stops the program", s.wait_event("stopped", 20) is not None)
for bad in (0, -1, -2 ** 40, 2 ** 40, 2 ** 31):
    r = set_lines([bad, line("DEEP")])
    got = [b["verified"] for b in r["body"]["breakpoints"]] if ok(r) else r
    check(f"line {bad} is answered as no breakpoint, beside one that is", got == [False, True], got)

# the function breakpoints are a set too
r = s.request("setFunctionBreakpoints", {"breakpoints": [{"name": "Fuzz->Deep"}, {"name": "Fuzz->None"}, {"name": ""}, {"name": "Fuzz->Deep", "condition": "(("}]})
got = [b["verified"] for b in r["body"]["breakpoints"]] if ok(r) else r
check("function breakpoints: each has its answer", got == [True, False, False, False], r)
r = s.request("setFunctionBreakpoints", {"breakpoints": []})
s.request("setBreakpoints", {"source": {"path": src}, "breakpoints": []})
s.request("continue", {"threadId": 1})
check("an empty set takes them away: the program runs on", s.wait_event("stopped", 1.5) is None)
for command in ("continue", "next", "stepIn", "stepOut", "stackTrace", "scopes", "variables", "evaluate"):
    r = s.request(command, {"threadId": 1, "expression": "n"})
    check(f"{command} while it runs is refused, or is empty", no(r) or r["body"].get("stackFrames") == [], r)
check("it can be paused", ok(s.request("pause", {"threadId": 1})) and s.wait_event("stopped", 20) is not None)
check("terminate", ok(s.request("terminate")))
check("ends the session with exit code 0", s.close() == 0, s.proc.poll())

# What the program wrote to each of its streams, and the `output` events that came after the first that says it ended
def order(session):
    events = [m for m in list(session.log) if m.get("event") in ("output", "exited", "terminated")]
    ends = [i for i, m in enumerate(events) if m["event"] != "output"]
    out = {"stdout": "", "stderr": ""}
    for m in events[:ends[0]] if ends else events:
        out[m["body"]["category"]] += m["body"]["output"]
    return out["stdout"], out["stderr"], [m["body"] for m in events[ends[0]:] if m["event"] == "output"] if ends else ["no end"]


# an error, and Runtime->Exit, end the process the program shares with the debugger: the session ends in order all the same
for mode, status in (("fail", 1), ("exit", 7)):
    s = launched(mode)
    s.request("configurationDone")
    check(f"{mode}: terminated", s.wait_event("terminated", 20) is not None, s.proc.poll())
    if mode == "exit":
        event = s.wait_event("exited", 5)
        check("exit: exited, with the status", event is not None and event["body"]["exitCode"] == status, event)
        check("exit: a restart is refused", no(s.request("restart")))
    # Each stream by itself: they are two pipes, so an error can be sent between the "3" and its end of line
    out, err, after = order(s)
    check(f"{mode}: the output came before the end", out.endswith("3\n") and not after, (out, after))
    check(f"{mode}: and so did the error", "'Nil'" in err if mode == "fail" else not err, err)
    check(f"{mode}: requests are answered", s.request("threads") is not None and s.request("stackTrace", {"threadId": 1})["body"]["stackFrames"] == [])
    check(f"{mode}: the debugger ends in order", s.close() == 0, s.proc.poll())

# a client that is slow to read gets all of the output before the end, however long it takes. The sizes leave
# the program ended with output still in its pipe: 4 KB of it on Windows, 64 KB elsewhere, and as much on the way.
class Slow(common.Session):
    reading = threading.Event()

    def _read_msg(self):
        self.reading.wait()
        return super()._read_msg()


for lines in (45, 60, 75) if os.name == "nt" else (700, 850, 1000):
    Slow.reading.set()
    s = Slow(init={})
    s.request("launch", {"program": obe, "sourceDir": work, "args": f"print'{lines}"})
    Slow.reading.clear()
    s.send("configurationDone")
    time.sleep(4.5)
    Slow.reading.set()
    check(f"a slow client, {lines} lines: terminated", s.wait_event("terminated", 20) is not None)
    time.sleep(0.3)
    out, err, after = order(s)
    check(f"a slow client, {lines} lines: all the output came before it", out.count("x" * 99 + "\n") == lines and out.endswith("last\n") and not after,
          (len(out), len(after)))
    s.close()

# a client that goes away without a word takes the debugger with it, whether the program is stopped or running
for name, make in (("stopped", stopped), ("running", running)):
    s = make()
    s.proc.stdin.close()
    try:
        s.proc.wait(10)
    except Exception:
        pass
    check(f"end of input with the program {name}: the debugger ends", s.proc.poll() == 0, s.proc.poll())
    if s.proc.poll() is None:
        s.proc.kill()

s = initialized()
for command in ("restart", "pause", "continue"):
    check(f"{command} before launch is refused", no(s.request(command, {"threadId": 1})))
check("configurationDone before launch is taken", ok(s.request("configurationDone")))
s.send("launch", {"program": obe, "sourceDir": work, "args": ""})
check("and the program starts when it is launched", s.wait_event("terminated", 20) is not None)
check("pause after the end is refused", no(s.request("pause", {"threadId": 1})))
s.request("setBreakpoints", {"source": {"path": src}, "breakpoints": [{"line": line("DEEP")}]})
check("restart after the end", ok(s.request("restart")))
check("runs the program again", s.wait_event("stopped", 20) is not None and len(s.frames()) == 5)
check("disconnect", s.close() == 0, s.proc.poll())

s = initialized()
s.request("launch", {"program": obe + ".none", "sourceDir": work})
s.request("configurationDone")
check("a program that is not there: the session goes on", s.request("threads") is not None and s.proc.poll() is None)
check("and ends in order", s.close() == 0, s.proc.poll())

broken = work + "/broken.obe"
with open(broken, "wb") as f:
    f.write(open(obe, "rb").read()[:200])
s = initialized()
s.request("launch", {"program": broken, "sourceDir": work})
s.request("configurationDone")
check("a program that cannot be loaded ends with terminated", s.wait_event("terminated", 20) is not None, s.proc.poll())
check("and the session in order", s.close() == 0, s.proc.poll())

# both arrive before the first is handled
s = stopped()
first = s.send("terminate")
second = s.send("disconnect")
check("terminate and disconnect sent together are both answered", ok(s.wait_response_to(first)) and ok(s.wait_response_to(second)))
check("and the debugger ends", s.close() == 0, s.proc.poll())


# ---- messages that are no request
def raw(s, body):
    s.proc.stdin.write(b"Content-Length: " + str(len(body)).encode() + b"\r\n\r\n" + body)
    s.proc.stdin.flush()


s = stopped()
for body in (b"[]", b"1", b"null", b"\"x\"", b"{}", b"{", b"\xff\xfe", b"{\"seq\": \"1\", \"command\": \"threads\"}", b"{\"seq\": 1, \"command\": 5}",
             b"{\"seq\": 1e99, \"command\": \"threads\"}", b"{\"seq\": 1, \"type\": \"response\", \"command\": \"threads\"}", b"{\"seq\": 1, \"type\": 4}",
             b"{\"command\": \"cancel\", \"arguments\": {\"requestId\": 1e300}}", b"{\"command\": \"cancel\", \"arguments\": 3}",
             b"[" * 100000 + b"]" * 100000):
    raw(s, body)
    check(f"the session is alive after {body[:60]!r}", s.request("threads") is not None, s.proc.poll())
check("and stopped where it was", len(s.frames()) == 5)
s.close()

shutil.rmtree(work, ignore_errors=True)
results.finish()
