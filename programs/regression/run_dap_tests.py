#!/usr/bin/env python3
"""
DAP (Debug Adapter Protocol) regression tests for the Objeck debugger (obd --dap).

Drives `obd --dap` over stdio with framed JSON-RPC and asserts the editor-facing
features work: breakpoints, variables, setVariable, function breakpoints,
logpoints, restart, and exception breakpoints -- and that a program, source
and output named with non-ASCII text still come through as frames of valid
UTF-8 JSON (the interactive debugger's console mode must not reach them).

Usage:
  python3 run_dap_tests.py <bin_dir>

<bin_dir> must contain obc(.exe) and obd(.exe). The script compiles the test
programs in this directory with debug symbols, then runs the scenarios.
Exit code 0 = all passed, 1 = at least one failed.
"""
import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata

REG_DIR = os.path.dirname(os.path.abspath(__file__))
PASS = 0
FAIL = 0


def log_result(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"  [PASS] {name}")
    else:
        FAIL += 1
        print(f"  [FAIL] {name}  {detail}")


def make_env(bin_dir):
    """Environment so obc/obd resolve their libraries on every platform."""
    env = dict(os.environ)
    lib = os.path.join(os.path.dirname(bin_dir), "lib")
    native = os.path.join(lib, "native")
    env["OBJECK_LIB_PATH"] = lib + os.sep
    if sys.platform == "darwin":
        env["DYLD_LIBRARY_PATH"] = native + os.pathsep + env.get("DYLD_LIBRARY_PATH", "")
    elif os.name != "nt":
        env["LD_LIBRARY_PATH"] = native + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    return env


class DapClient:
    """Minimal DAP stdio client with a background reader."""

    def __init__(self, obd, source_dir, bin_dir):
        # run from bin_dir with lib env set so obd loads .obl/native libs
        self.proc = subprocess.Popen([obd, "--dap"], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, cwd=bin_dir,
                                     env=make_env(bin_dir))
        self.q = queue.Queue()
        self.bad_frames = []
        self.seq = 0
        self.source_dir = source_dir
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        buf = b""
        while True:
            c = self.proc.stdout.read(1)
            if not c:
                break
            buf += c
            while b"\r\n\r\n" in buf:
                head, rest = buf.split(b"\r\n\r\n", 1)
                try:
                    n = int(head.split(b"Content-Length: ")[1])
                except (IndexError, ValueError):
                    buf = rest
                    continue
                if len(rest) < n:
                    break
                body, buf = rest[:n], rest[n:]
                try:
                    self.q.put(json.loads(body.decode("utf-8")))
                except ValueError:
                    # not UTF-8, or not JSON: an editor would drop it too
                    self.bad_frames.append(body[:200])

    def send(self, command, args=None):
        self.seq += 1
        body = json.dumps({"seq": self.seq, "type": "request",
                           "command": command, "arguments": args or {}}).encode()
        try:
            self.proc.stdin.write(
                f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
            self.proc.stdin.flush()
        except OSError:
            pass

    def wait_for(self, pred, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            try:
                msg = self.q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                break
            if pred(msg):
                return msg
        return None

    def wait_response(self, command, timeout=15):
        return self.wait_for(lambda m: m.get("type") == "response"
                             and m.get("command") == command, timeout)

    def wait_stopped(self, timeout=15):
        return self.wait_for(lambda m: m.get("event") == "stopped", timeout)

    def close(self):
        self.send("disconnect")
        self.wait_response("disconnect", 5)
        try:
            return self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            return "TIMEOUT"


def compile_test(obc, src, dest, bin_dir, libs=None):
    log = os.path.join(REG_DIR, "results",
                       os.path.basename(dest) + "_compile.log")
    os.makedirs(os.path.join(REG_DIR, "results"), exist_ok=True)
    args = [obc, "-src", src, "-dest", dest, "-debug"]
    if libs:
        args += ["-lib", libs]
    # run from bin_dir (with lib env) so obc resolves its ../lib path
    with open(log, "wb") as f:
        rc = subprocess.run(args, stdout=f, stderr=subprocess.STDOUT,
                            cwd=bin_dir, env=make_env(bin_dir)).returncode
    return rc == 0 and os.path.exists(dest)


def run_core_scenarios(obd, src_obs, obe, source_dir, bin_dir):
    """breakpoint -> variables -> setVariable -> function bp -> logpoint -> restart."""
    c = DapClient(obd, source_dir, bin_dir)
    c.send("initialize", {"adapterID": "objeck"})
    init = c.wait_response("initialize")
    caps = (init or {}).get("body", {})
    log_result("initialize capabilities", bool(init) and
               caps.get("supportsSetVariable") and
               caps.get("supportsFunctionBreakpoints") and
               caps.get("supportsRestartRequest") and
               caps.get("supportsLogPoints") and
               caps.get("supportsValueFormattingOptions") and
               caps.get("supportsDelayedStackTraceLoading") and
               caps.get("supportsVariableType") and
               "exceptionBreakpointFilters" in caps,
               str(caps))

    c.send("launch", {"program": obe, "sourceDir": source_dir})
    c.wait_response("launch")

    # conditional breakpoint at line 51 (n == 3) + logpoint at 54
    c.send("setBreakpoints", {"source": {"path": src_obs}, "breakpoints": [
        {"line": 51, "condition": "n = 3"},
        {"line": 54, "logMessage": "fact n={n}"},
    ]})
    c.wait_response("setBreakpoints")
    c.send("configurationDone")

    st = c.wait_stopped()
    log_result("breakpoint stop", bool(st) and st["body"]["reason"] == "breakpoint")

    c.send("stackTrace", {"threadId": 1})
    stk = c.wait_response("stackTrace")
    frames = (stk or {}).get("body", {}).get("stackFrames", [])
    fid = frames[0]["id"] if frames else 0
    log_result("stackTrace frames", len(frames) >= 1 and frames[0]["line"] == 51)

    # A window of the stack: startFrame/levels page it, and totalFrames counts
    # every frame. A call stack can be 16384 frames deep now, and a client asks
    # for the top 20 first; the adapter used to ignore both and send them all.
    total = (stk or {}).get("body", {}).get("totalFrames")
    log_result("stackTrace totalFrames counts every frame", total == len(frames) and total >= 4,
               f"totalFrames={total} frames={len(frames)}")
    c.send("stackTrace", {"threadId": 1, "startFrame": 1, "levels": 2})
    win = c.wait_response("stackTrace")
    wbody = (win or {}).get("body", {})
    wframes = wbody.get("stackFrames", [])
    log_result("stackTrace startFrame/levels returns that window",
               [(f["id"], f["name"]) for f in wframes] == [(f["id"], f["name"]) for f in frames[1:3]]
               and wbody.get("totalFrames") == len(frames),
               f"window={[(f['id'], f['name']) for f in wframes]} all={[(f['id'], f['name']) for f in frames]}")
    c.send("stackTrace", {"threadId": 1, "startFrame": len(frames) - 1, "levels": 20})
    tail = c.wait_response("stackTrace")
    tframes = (tail or {}).get("body", {}).get("stackFrames", [])
    log_result("stackTrace window past the bottom returns what is left",
               len(tframes) == 1 and tframes[0]["id"] == frames[-1]["id"], f"got {len(tframes)} frame(s)")

    c.send("scopes", {"frameId": fid})
    sc = c.wait_response("scopes")
    locref = sc["body"]["scopes"][0]["variablesReference"] if sc else 0
    c.send("variables", {"variablesReference": locref})
    v = c.wait_response("variables")
    nval = next((x["value"] for x in (v or {}).get("body", {}).get("variables", [])
                 if x["name"] == "n"), None)
    log_result("variables (n == 3)", nval == "3", f"got {nval}")

    # format.hex: an Int in hexadecimal, and decimal again once the client stops asking
    c.send("variables", {"variablesReference": locref, "format": {"hex": True}})
    vh = c.wait_response("variables")
    hval = next((x["value"] for x in (vh or {}).get("body", {}).get("variables", [])
                 if x["name"] == "n"), None)
    log_result("variables format.hex shows an Int in hexadecimal", hval == "0x3", f"got {hval}")
    c.send("variables", {"variablesReference": locref})
    vd = c.wait_response("variables")
    dval = next((x["value"] for x in (vd or {}).get("body", {}).get("variables", [])
                 if x["name"] == "n"), None)
    log_result("variables without format.hex is decimal again", dval == "3", f"got {dval}")
    c.send("evaluate", {"expression": "n", "frameId": fid, "context": "watch", "format": {"hex": True}})
    eh = c.wait_response("evaluate")
    log_result("evaluate format.hex shows an Int in hexadecimal",
               (eh or {}).get("body", {}).get("result") == "0x3", f"got {(eh or {}).get('body')}")

    c.send("setVariable", {"variablesReference": locref, "name": "n", "value": "9"})
    sv = c.wait_response("setVariable")
    log_result("setVariable", bool(sv) and sv.get("success")
               and sv.get("body", {}).get("value") == "9")

    c.send("variables", {"variablesReference": locref})
    v2 = c.wait_response("variables")
    nval2 = next((x["value"] for x in (v2 or {}).get("body", {}).get("variables", [])
                  if x["name"] == "n"), None)
    log_result("setVariable readback", nval2 == "9", f"got {nval2}")

    # restart: should stop again at the same conditional breakpoint
    c.send("restart")
    c.wait_response("restart")
    st2 = c.wait_stopped()
    log_result("restart re-stop", bool(st2) and st2["body"]["reason"] == "breakpoint")
    c.send("stackTrace", {"threadId": 1})
    stk2 = c.wait_response("stackTrace")
    log_result("restart stackTrace usable",
               bool(stk2) and len(stk2.get("body", {}).get("stackFrames", [])) >= 1)

    # logpoints fire while running to completion
    logs = []
    c.send("continue", {"threadId": 1})
    end = time.time() + 8
    while time.time() < end:
        m = c.wait_for(lambda x: x.get("event") in ("output", "terminated"), 8)
        if not m:
            break
        if m.get("event") == "output":
            logs.append(m["body"].get("output", ""))
        else:
            break
    log_result("logpoints emitted", any("fact n=" in s for s in logs),
               f"{logs[:3]}")

    code = c.close()
    log_result("clean exit", code == 0, f"exit={code}")


def run_function_breakpoint(obd, obe, source_dir, bin_dir):
    c = DapClient(obd, source_dir, bin_dir)
    c.send("initialize", {"adapterID": "objeck"})
    c.wait_response("initialize")
    c.send("launch", {"program": obe, "sourceDir": source_dir})
    c.wait_response("launch")
    c.send("setFunctionBreakpoints", {"breakpoints": [{"name": "Main->Factorial"}]})
    fb = c.wait_response("setFunctionBreakpoints")
    verified = (fb or {}).get("body", {}).get("breakpoints", [{}])
    log_result("function breakpoint verified",
               bool(verified) and verified[0].get("verified") is True)
    c.send("configurationDone")
    st = c.wait_stopped()
    ok = bool(st) and st["body"]["reason"] == "breakpoint"
    c.send("stackTrace", {"threadId": 1})
    stk = c.wait_response("stackTrace")
    name = (stk or {}).get("body", {}).get("stackFrames", [{}])[0].get("name", "")
    log_result("function breakpoint stop in Factorial", ok and "Factorial" in name)
    c.send("continue", {"threadId": 1})
    c.wait_for(lambda m: m.get("event") == "terminated", 8)
    c.close()


def run_exception_breakpoint(obd, obe, source_dir, bin_dir):
    c = DapClient(obd, source_dir, bin_dir)
    c.send("initialize", {"adapterID": "objeck"})
    init = c.wait_response("initialize")
    filters = (init or {}).get("body", {}).get("exceptionBreakpointFilters", [])
    log_result("exception filter advertised",
               any(f.get("filter") == "uncaught" for f in filters))
    c.send("launch", {"program": obe, "sourceDir": source_dir})
    c.wait_response("launch")
    c.send("setExceptionBreakpoints", {"filters": ["uncaught"]})
    c.wait_response("setExceptionBreakpoints")
    c.send("configurationDone")
    st = c.wait_stopped()
    log_result("exception breakpoint stop",
               bool(st) and st["body"]["reason"] == "exception")
    if st:
        c.send("continue", {"threadId": 1})
    c.wait_for(lambda m: m.get("event") == "terminated", 8)
    c.close()


# A program, its source and its output named with Latin accents, CJK and a
# character outside the BMP
UNI_DIR = "donn\u00e9es_\u65e5\u672c_\U0001F642"
UNI_TEXT = "texte_\u00e9_\u65e5\u672c_\U0001F642"


def run_unicode_scenario(obc, obd, bin_dir):
    """A breakpoint in, and output from, a program under a non-ASCII directory."""
    work = tempfile.mkdtemp(prefix="dap-unicode-")
    try:
        root = os.path.join(work, UNI_DIR)
        os.makedirs(root)
        src = os.path.join(root, "debogue_\u00e9.obs")
        obe = os.path.join(root, "debogue_\u00e9.obe")
        with open(src, "w", encoding="utf-8", newline="\n") as f:
            f.write("class DapUnicodeText {\n"
                    "  function : Main(args : String[]) ~ Nil {\n"
                    f"    text := \"{UNI_TEXT}\";\n"
                    "    text->PrintLine();\n"
                    "  }\n"
                    "}\n")
        if not compile_test(obc, src, obe, bin_dir):
            log_result("compile the non-ASCII fixture", False)
            return

        c = DapClient(obd, root, bin_dir)
        c.send("initialize", {"adapterID": "objeck"})
        c.wait_response("initialize")
        c.send("launch", {"program": obe, "sourceDir": root})
        launched = c.wait_response("launch")
        log_result("launch a program at a non-ASCII path", bool(launched) and launched.get("success"),
                   str(launched))
        c.send("setBreakpoints", {"source": {"path": src}, "breakpoints": [{"line": 4}]})
        bp = c.wait_response("setBreakpoints")
        verified = (bp or {}).get("body", {}).get("breakpoints", [{}])
        log_result("breakpoint in a non-ASCII source verified",
                   bool(verified) and verified[0].get("verified") is True, str(bp))
        c.send("configurationDone")
        st = c.wait_stopped()
        log_result("stop in a non-ASCII source", bool(st) and st["body"]["reason"] == "breakpoint")
        c.send("stackTrace", {"threadId": 1})
        stk = c.wait_response("stackTrace")
        frames = (stk or {}).get("body", {}).get("stackFrames", [{}])
        path = frames[0].get("source", {}).get("path", "") if frames else ""
        # compared by real path and in one Unicode normalization form: macOS's
        # temp directory is a symlink (/var -> /private/var) that the adapter
        # resolves, and its file system may hand names back decomposed
        def same_file(a, b):
            def norm(p):
                return unicodedata.normalize("NFC", os.path.normcase(os.path.realpath(p)))
            return bool(a) and norm(a) == norm(b)
        log_result("stack frame names the non-ASCII source as written",
                   same_file(path, src), f"got {path!r}")

        outputs = []
        c.send("continue", {"threadId": 1})
        end = time.time() + 10
        while time.time() < end:
            m = c.wait_for(lambda x: x.get("event") in ("output", "terminated"), 10)
            if not m or m.get("event") == "terminated":
                break
            outputs.append(m["body"].get("output", ""))
        log_result("program's non-ASCII output arrives in an output event",
                   any(UNI_TEXT in s for s in outputs), f"{outputs[:4]!r}")
        code = c.close()
        log_result("every frame was valid UTF-8 JSON", not c.bad_frames, f"{c.bad_frames[:2]!r}")
        log_result("clean exit after the non-ASCII session", code == 0, f"exit={code}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def run_output_order_scenario(obc, obd, bin_dir):
    """Every `output` event of a run arrives before the `terminated` that ends it.

    The adapter forwards the program's stdout from a pipe on a reader thread,
    and used to send `terminated` as soon as the VM thread finished: a program
    whose last lines were still in the pipe had them delivered after the
    editor had been told the session was over (the non-ASCII scenario's one
    line lost that race on the macOS runners). Three quarters of a megabyte
    written in one go right before the end make the backlog certain: the pipe
    holds a fraction of it, so the reader is still forwarding when the VM
    thread finishes.
    """
    work = tempfile.mkdtemp(prefix="dap-order-")
    try:
        src = os.path.join(work, "order.obs")
        obe = os.path.join(work, "order.obe")
        lines = 1 << 17
        with open(src, "w", encoding="utf-8", newline="\n") as f:
            f.write("class DapOutputOrder {\n"
                    "  function : Main(args : String[]) ~ Nil {\n"
                    "    text := \"ligne\\n\";\n"
                    "    each(k : 17) {\n"
                    "      text += text;\n"
                    "    };\n"
                    "    text->Print();\n"
                    "    \"fin\"->PrintLine();\n"
                    "  }\n"
                    "}\n")
        if not compile_test(obc, src, obe, bin_dir):
            log_result("compile the output-order fixture", False)
            return

        c = DapClient(obd, work, bin_dir)
        c.send("initialize", {"adapterID": "objeck"})
        c.wait_response("initialize")
        c.send("launch", {"program": obe, "sourceDir": work})
        c.wait_response("launch")
        c.send("configurationDone")

        before = []
        terminated = None
        end = time.time() + 30
        while time.time() < end:
            m = c.wait_for(lambda x: x.get("event") in ("output", "terminated"), max(0.05, end - time.time()))
            if not m:
                break
            if m.get("event") == "terminated":
                terminated = m
                break
            before.append(m["body"].get("output", ""))
        # anything the adapter still sends after `terminated`
        after = []
        end = time.time() + 2
        while time.time() < end:
            m = c.wait_for(lambda x: x.get("event") == "output", max(0.05, end - time.time()))
            if not m:
                break
            after.append(m["body"].get("output", ""))
        text_before = "".join(before)
        got_before = text_before.count("ligne")
        log_result("the run ends with a terminated event", terminated is not None)
        log_result(f"all {lines} lines and the last one arrive before terminated",
                   got_before == lines and "fin" in text_before,
                   f"{got_before} of {lines} before, 'fin' {'seen' if 'fin' in text_before else 'missing'}, {len(after)} output event(s) after")
        log_result("no output event follows terminated", not after,
                   f"{len(after)} after, first {after[0][:40]!r}" if after else "")
        code = c.close()
        log_result("clean exit after the output-order session", code == 0, f"exit={code}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def run_standalone_tests(bin_dir):
    """Run the self-contained dap_*_test.py suites.

    These live outside this file because they need stateful event handling and
    assertions on program output. They were only ever driven by
    run_dap_tests.sh, which POSIX CI does not use -- so everything they cover
    (drill-down, the newer protocol requests, data breakpoints) went untested
    on Linux and macOS. The deploy tree is handed down rather than probed for,
    since this runner already knows which one it was pointed at.
    """
    deploy_dir = os.path.dirname(os.path.abspath(bin_dir))
    env = dict(os.environ, DAP_TEST_DEPLOY_DIR=deploy_dir)

    # Each suite opens an already-compiled .obe next to its source. The shell
    # runner builds these up front, so they have to be built here too --
    # otherwise the tests run against whatever stale binary is lying around and
    # every breakpoint reports "never stopped".
    exe = ".exe" if os.name == "nt" else ""
    obc = os.path.join(bin_dir, "obc" + exe)
    for src_name, libs in (("debugger_test.obs", None),
                           ("dap_drilldown_test.obs", "gen_collect"),
                           ("dap_databreak_test.obs", None),
                           ("dap_frame_eval_test.obs", None),
                           ("dap_model_test.obs", "ai,gen_collect"),
                           ("dap_values_test.obs", None),
                           ("debugger_thread_test.obs", None),
                           ("dap_setvar_test.obs", None),
                           # obd_teardown_test.py debugs the VM-side #681
                           # reproducer rather than a fixture of its own.
                           ("thread_accept_exit_test.obs", None)):
        src = os.path.join(REG_DIR, src_name)
        if not os.path.exists(src):
            continue
        dest = os.path.splitext(src)[0] + ".obe"
        if not compile_test(obc, src, dest, bin_dir, libs):
            log_result("compile " + src_name, False)

    # dap_instance_var_test.py is deliberately absent: its breakpoint inside
    # Counter::Increment() verifies but never fires. Same omission as the
    # shell runner -- add it back once that is fixed.
    for name in ("dap_print_test.py", "dap_stepin_test.py",
                 "dap_stepout_types_test.py", "dap_drilldown_test.py",
                 "dap_protocol_test.py", "dap_databreak_test.py",
                 "dap_frame_eval_test.py", "dap_model_test.py", "dap_values_test.py", "dap_thread_test.py", "dap_setvar_test.py",
                 "dap_robustness_test.py", "dap_pause_test.py",
                 "dap_breakpoint_keys_test.py", "dap_halt_running_test.py", "dap_stdin_test.py",
                 "dap_breakpoint_verify_test.py",
                 "dap_stepin_targets_test.py",
                 "dap_goto_test.py",
                 "dap_cancel_progress_test.py",
                 "dap_disassemble_test.py",
                 "dap_model_step_test.py", "dap_fuzz_test.py",
                 "obd_teardown_test.py"):
        path = os.path.join(REG_DIR, name)
        if not os.path.exists(path):
            continue
        out = ""
        try:
            proc = subprocess.run([sys.executable, path], env=env,
                                  stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=300)
            ok = proc.returncode == 0
            out = proc.stdout.decode("utf-8", "replace")
        except subprocess.TimeoutExpired:
            ok, out = False, "timed out after 300s"
        log_result(name[:-3], ok)
        if not ok:
            for line in out.splitlines():
                print("    " + line)


def main():
    # the non-ASCII scenario's failure details quote non-ASCII paths, and
    # stdout may be a pipe in the ANSI code page (it is on the hosted Windows
    # runners): escape what it cannot hold rather than die mid-report
    sys.stdout.reconfigure(errors="backslashreplace")
    if len(sys.argv) < 2:
        print("usage: run_dap_tests.py <bin_dir>")
        return 2
    # absolute so subprocesses launched with cwd=bin_dir still resolve binaries
    bin_dir = os.path.abspath(sys.argv[1])
    exe = ".exe" if os.name == "nt" else ""
    obc = os.path.join(bin_dir, "obc" + exe)
    obd = os.path.join(bin_dir, "obd" + exe)
    if not os.path.exists(obd):
        print(f"ERROR: obd not found at {obd}")
        return 1

    print("========================================")
    print("  Objeck DAP Test Suite")
    print("========================================")

    core_src = os.path.join(REG_DIR, "debugger_test.obs")
    core_obe = os.path.join(REG_DIR, "dap_debugger_test.obe")
    exc_src = os.path.join(REG_DIR, "dap_exception_test.obs")
    exc_obe = os.path.join(REG_DIR, "dap_exception_test.obe")

    if not compile_test(obc, core_src, core_obe, bin_dir):
        print("ERROR: failed to compile debugger_test.obs")
        return 1
    if not compile_test(obc, exc_src, exc_obe, bin_dir):
        print("ERROR: failed to compile dap_exception_test.obs")
        return 1

    print("\nCore scenarios (breakpoint/variables/setVariable/logpoint/restart):")
    run_core_scenarios(obd, core_src, core_obe, REG_DIR, bin_dir)
    print("\nFunction breakpoints:")
    run_function_breakpoint(obd, core_obe, REG_DIR, bin_dir)
    print("\nException breakpoints:")
    run_exception_breakpoint(obd, exc_obe, REG_DIR, bin_dir)
    print("\nNon-ASCII program, source and output:")
    run_unicode_scenario(obc, obd, bin_dir)
    print("\nOutput before terminated:")
    run_output_order_scenario(obc, obd, bin_dir)
    print("")
    print("Standalone suites (drill-down, protocol, data breakpoints, teardown):")
    run_standalone_tests(bin_dir)

    for f in (core_obe, exc_obe):
        try:
            os.remove(f)
        except OSError:
            pass

    print("\n========================================")
    print(f"  Results: {PASS} passed, {FAIL} failed")
    print("========================================")
    return 1 if FAIL else 0


if __name__ == "__main__":
    sys.exit(main())
