#!/usr/bin/env python3
"""
LSP regression tests for the Objeck language server (objeck_lsp.obe).

Drives the server with framed JSON-RPC and asserts the editor-facing features
actually respond: the advertised capability set, diagnostics, and the
navigation/edit handlers a user touches every day.

Usage:
  python3 run_lsp_tests.py <bin_dir> [server_dir]

<bin_dir> must contain obr(.exe). <server_dir> defaults to ../server relative to
this file and must contain objeck_lsp.obe and objk_apis.json (build them with
tools/lsp/server/build_server.sh).

Exit code 0 = all passed, 1 = at least one failed.

Transport: TCP, so the harness needs no environment setup. The server's stdio
mode works too, but only with OBJECK_STDIO=binary set -- which every shipped
editor client does. Without it the VM reads the header through std::wcin and
the body through fread(stdin) (core/vm/common.cpp), and that wide/byte mix
yields one character per body. TCP drives the same request handlers.

Handler assertions run against lsp_probe.obs, a single self-contained fixture,
so a red test means a handler regressed rather than that project configuration
drifted. A separate workspace-mode check covers build.json loading against
ws_lsp_features/.

Positions are located by searching the fixture text at runtime rather than being
hardcoded. Hand-written line numbers drift out of sync with the fixtures they
describe; searching keeps this harness from rotting that way.
"""
import glob
import json
import os
import re
import queue
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(TESTS_DIR, "..", "..", ".."))
WS_DIR = os.path.join(TESTS_DIR, "ws_lsp_features")
PASS = 0
FAIL = 0

# Every capability the server advertises (server.obs CallbackInitialize).
# Adding a handler without adding it here is fine; removing one breaks this.
EXPECTED_CAPS = [
    "textDocumentSync", "completionProvider", "signatureHelpProvider",
    "documentSymbolProvider", "codeActionProvider", "referencesProvider",
    "declarationProvider", "definitionProvider", "renameProvider",
    "hoverProvider", "documentFormattingProvider",
    "documentRangeFormattingProvider", "workspaceSymbolProvider",
    "documentHighlightProvider", "foldingRangeProvider",
    "selectionRangeProvider", "typeDefinitionProvider",
    "implementationProvider", "inlayHintProvider", "callHierarchyProvider",
    "typeHierarchyProvider", "semanticTokensProvider", "inlineValueProvider",
    "linkedEditingRangeProvider", "documentOnTypeFormattingProvider",
    "inlineCompletionProvider",
]


KNOWN = 0

# Handlers that crash the server today. All three die the same way:
#
#   >>> Invalid object cast: '?' to 'System.Diagnostics.Result' <<<
#     System.Diagnostics.Analysis->SemanticTokens(...)
#
# i.e. the Result[] return pattern that FindReferences/GetSymbols were already
# converted away from (to the @-instance-var pattern) in diags.obs. These three
# never were. They are reported but not counted as failures so the suite can
# gate everything else; when one is fixed the harness says so and asks for the
# entry to be removed.
KNOWN_BROKEN = {}


def log_result(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"  [PASS] {name}")
    else:
        FAIL += 1
        print(f"  [FAIL] {name}  {detail}")


def make_env(bin_dir):
    """Environment so obr resolves its libraries on every platform."""
    env = dict(os.environ)
    lib = os.path.join(os.path.dirname(bin_dir), "lib")
    native = os.path.join(lib, "native")
    env["OBJECK_LIB_PATH"] = lib + os.sep
    if sys.platform == "darwin":
        env["DYLD_LIBRARY_PATH"] = native + os.pathsep + env.get("DYLD_LIBRARY_PATH", "")
    elif os.name != "nt":
        env["LD_LIBRARY_PATH"] = native + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    # No JIT pin: the "crashes after a handful of requests" flake was the TRAP
    # *_ARY_LEN operand over-count, fixed in the VM (ProcessReturn clamp) and
    # compiler (TRAP 5->4). Running at the default threshold keeps that fix
    # covered; if this suite starts dying mid-run again, suspect a JIT
    # regression before suspecting the server.
    return env


def path_to_uri(path):
    path = os.path.abspath(path).replace("\\", "/")
    if not path.startswith("/"):
        path = "/" + path          # Windows drive letter
    return "file://" + path


def find_pos(text, needle, occurrence=1, offset=0):
    """(line, char) of the Nth occurrence of needle, 0-based, LSP style."""
    idx = -1
    for _ in range(occurrence):
        idx = text.find(needle, idx + 1)
        if idx < 0:
            raise AssertionError(f"fixture missing {needle!r} #{occurrence}")
    line = text.count("\n", 0, idx)
    char = idx - (text.rfind("\n", 0, idx) + 1)
    return line, char + offset


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def position_in(text, uri, needle, occurrence=1, offset=0):
    """A textDocument/position params dict for the Nth occurrence of needle."""
    line, char = find_pos(text, needle, occurrence, offset)
    return {"textDocument": {"uri": uri},
            "position": {"line": line, "character": char}}


class LspClient:
    """Minimal LSP TCP client with a background reader."""

    def __init__(self, obr, server_obe, apis_json, bin_dir, timeout=90,
                 stderr=subprocess.DEVNULL):
        self.port = free_port()
        self.proc = subprocess.Popen(
            [obr, server_obe, apis_json, str(self.port)],
            stdout=subprocess.DEVNULL, stderr=stderr,
            cwd=bin_dir, env=make_env(bin_dir))
        self.q = queue.Queue()
        self.notifications = []
        # requests the server sent us (client/registerCapability), in order
        self.server_requests = []
        self.rid = 0

        # The server loads a 600KB API index before it binds, so retry.
        end = time.time() + timeout
        self.sock = None
        while time.time() < end:
            if self.proc.poll() is not None:
                raise RuntimeError(
                    f"server exited early (code {self.proc.returncode})")
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.port), 2)
                break
            except OSError:
                time.sleep(0.5)
        if self.sock is None:
            self.proc.kill()
            raise RuntimeError(f"server never listened on port {self.port}")
        self.sock.settimeout(1.0)
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        buf = b""
        while True:
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            if not chunk:
                break
            buf += chunk
            while b"\r\n\r\n" in buf:
                head, rest = buf.split(b"\r\n\r\n", 1)
                try:
                    n = int(head.split(b"Content-Length: ")[1].split(b"\r\n")[0])
                except (IndexError, ValueError):
                    buf = rest
                    continue
                if len(rest) < n:
                    break
                body, buf = rest[:n], rest[n:]
                try:
                    self.q.put(json.loads(body))
                except json.JSONDecodeError:
                    pass

    def _write(self, msg):
        body = json.dumps(msg).encode("utf-8")
        try:
            self.sock.sendall(
                f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        except OSError:
            pass

    def notify(self, method, params=None):
        self._write({"jsonrpc": "2.0", "method": method, "params": params or {}})

    def request(self, method, params=None, timeout=20):
        self.rid += 1
        rid = self.rid
        self._write({"jsonrpc": "2.0", "id": rid, "method": method,
                     "params": params or {}})
        end = time.time() + timeout
        while time.time() < end:
            try:
                msg = self.q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                break
            if msg.get("id") == rid and ("result" in msg or "error" in msg):
                return msg
            self._keep(msg)
        return None

    def _keep(self, msg):
        if "method" in msg and "id" not in msg:
            self.notifications.append(msg)
        elif "method" in msg:
            self.server_requests.append(msg)

    def send_raw(self, body, headers=None):
        """Frame and send bytes as-is, with optional extra header lines first."""
        head = b"".join(h + b"\r\n" for h in (headers or []))
        try:
            self.sock.sendall(head + b"Content-Length: " + str(len(body)).encode()
                              + b"\r\n\r\n" + body)
        except OSError:
            pass

    def response_to(self, rid, timeout=20):
        """The response carrying this id (any JSON type), or None."""
        end = time.time() + timeout
        while time.time() < end:
            try:
                msg = self.q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                break
            if "method" not in msg and msg.get("id", "<absent>") == rid:
                return msg
            self._keep(msg)
        return None

    def drain(self, seconds):
        """Collect whatever arrives in the next few seconds."""
        end = time.time() + seconds
        while time.time() < end:
            try:
                self._keep(self.q.get(timeout=0.1))
            except queue.Empty:
                pass

    def diagnostics_for(self, uri, timeout=20):
        """Drain publishDiagnostics for a uri (may already have arrived)."""
        end = time.time() + timeout
        while True:
            for n in self.notifications:
                if (n.get("method") == "textDocument/publishDiagnostics"
                        and n.get("params", {}).get("uri", "").lower() == uri.lower()):
                    return n["params"].get("diagnostics", [])
            if time.time() >= end:
                return None
            try:
                msg = self.q.get(timeout=0.2)
            except queue.Empty:
                continue
            self._keep(msg)

    def close(self):
        try:
            self.request("shutdown", timeout=5)
            self.notify("exit")
        finally:
            try:
                self.sock.close()
            except OSError:
                pass
            try:
                # over TCP, exit ends the connection, not the multi-client process
                self.proc.wait(timeout=1)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def result_of(resp):
    """Response payload, or None when the call errored or timed out."""
    if not resp or "result" not in resp:
        return None
    return resp["result"]


def non_empty(resp):
    r = result_of(resp)
    if r is None:
        return False
    if isinstance(r, dict):
        # locations may come back as a single Location, or {data: [...]}
        return bool(r.get("data", r))
    return bool(r)


def offset_of(text, pos):
    """Index into text of an LSP position (UTF-16 columns)."""
    lines = text.split("\n")
    line = min(pos["line"], len(lines))
    index = sum(len(l) + 1 for l in lines[:line])
    if line < len(lines):
        units = lines[line].encode("utf-16-le")
        col = min(pos["character"] * 2, len(units))
        index += len(units[:col].decode("utf-16-le", errors="ignore"))
    return min(index, len(text))


def apply_edits(text, edits):
    """Apply TextEdit[] the way a client does: back to front."""
    spans = sorted(((offset_of(text, e["range"]["start"]),
                     offset_of(text, e["range"]["end"]), e.get("newText", ""))
                    for e in edits), reverse=True)
    for start, end, new in spans:
        text = text[:start] + new + text[end:]
    return text


def document_end(text):
    lines = text.split("\n")
    return {"line": len(lines) - 1,
            "character": len(lines[-1].encode("utf-16-le")) // 2}


def check_formatting_applies(edits, original, label):
    """A formatting answer is only correct if APPLYING it keeps the program.

    The handler used to escape its output twice: every newline reached the
    client as a literal backslash-n, so the edit collapsed the file onto one
    line. The old assertion was non_empty, which that passed (#1213).
    """
    if not edits:
        log_result(f"{label}: formatting edits apply", False, "no edits")
        return
    rng = edits[0].get("range", {})
    log_result(f"{label}: whole-document edit ends at the true end",
               rng.get("end") == document_end(original),
               f"end {rng.get('end')} vs {document_end(original)}")
    applied = apply_edits(original, edits)
    lines_in, lines_out = original.count("\n"), applied.count("\n")
    log_result(f"{label}: formatted text keeps its lines",
               lines_out * 4 >= lines_in * 3, f"{lines_in} lines in, {lines_out} out")
    log_result(f"{label}: formatting adds no backslashes",
               applied.count(chr(92)) == original.count(chr(92)),
               f"{original.count(chr(92))} in, {applied.count(chr(92))} out")


def check_formatting_literals(c):
    """String literals holding escapes must come back byte-for-byte."""
    bs = chr(92)
    lit_nl = '"a' + bs + 'nb"'
    lit_q = '"a' + bs + '"b"'
    text = ("class Lits {\n"
            "  function : Main(args : String[]) ~ Nil {\n"
            "    x := " + lit_nl + ";\n"
            "    y := " + lit_q + ";\n"
            "    x->PrintLine(); y->PrintLine();\n"
            "  }\n"
            "}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_format_literals.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    c.diagnostics_for(uri, timeout=60)
    edits = result_of(c.request("textDocument/formatting", {
        "textDocument": {"uri": uri},
        "options": {"tabSize": 2, "insertSpaces": True}}))
    check_formatting_applies(edits, text, "escaped literals")
    applied = apply_edits(text, edits or [])
    log_result("formatting keeps an escaped newline inside a literal",
               lit_nl in applied, repr(applied[:160]))
    log_result("formatting keeps an escaped quote inside a literal",
               lit_q in applied, repr(applied[:160]))
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_mixed_logic_hint(c):
    """`a & b | c` groups from the right (a & (b | c)), the opposite of C: the editor says so.

    A warning (severity 2) at the operator where an unparenthesized chain switches between '&'
    and '|'; parenthesized and single-operator code gets none. The compiler's own output is
    unchanged (the hint exists only in the diagnostics library).
    """
    n = chr(10)
    text = ("class MixedLogic {" + n +
            "  function : Main(args : String[]) ~ Nil {" + n +
            "    a := true; b := false; c := true;" + n +
            "    x := a & b | c;" + n +
            "    y := a | b & c;" + n +
            "    z := (a & b) | c;" + n +
            "    w := a & b & c;" + n +
            "    v := a | (b & c) | a;" + n +
            "    (x & y & z & w & v)->PrintLine();" + n +
            "  }" + n +
            "}" + n)
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_mixed_logic.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    diags = c.diagnostics_for(uri, timeout=60) or []
    hints = [d for d in diags if "same precedence" in str(d.get("message", ""))]
    lines = text.split(n)
    got = sorted(d["range"]["start"]["line"] for d in hints)
    log_result("mixed & and | without parentheses are hinted, once per switch, on the right lines",
               got == [3, 4], f"got lines {got}, diagnostics {diags}")
    on_op = all(lines[d["range"]["start"]["line"]][d["range"]["start"]["character"]] in "&|" for d in hints)
    log_result("the hint sits on the operator that switches", on_op and len(hints) == 2,
               str([d["range"]["start"] for d in hints]))
    log_result("the hint is a warning, not an error",
               all(d.get("severity") == 2 for d in hints), str([d.get("severity") for d in hints]))
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_escaped_text(c):
    """Quotes, backslashes and line breaks cross the wire decoded exactly once.

    The client sends the document as a JSON string, so every backslash in the
    source arrives escaped. Data.JSON's parser now decodes it; the server used
    to decode it a second time as well, which would turn the literal's
    backslash-n into a line break and move every later column and line. The
    diagnostic for zzz, after such a literal, must be where the client put it,
    and its message must come back intact through the serializer.
    """
    bs = chr(92)
    literal = '"C:' + bs + bs + 'new ' + bs + '"q' + bs + '" tab' + bs + 't"'
    text = ("class EscText {\n"
            "  function : Main(args : String[]) ~ Nil {\n"
            "    s := " + literal + "; s->PrintLine(); y := zzz;\n"
            "    t := \"line\"; t->PrintLine(); w := qqq;\n"
            "  }\n"
            "}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_escaped_text.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    diags = c.diagnostics_for(uri, timeout=60) or []
    lines = text.split("\n")
    for name, line_no in (("zzz", 2), ("qqq", 3)):
        want = {"line": line_no, "character": lines[line_no].index(name)}
        found = [d for d in diags if name in str(d.get("message", ""))]
        got = [d["range"]["start"] for d in found]
        log_result(f"after an escaped literal, the diagnostic for {name} is where the client put it",
                   want in got, f"want {want}, got {got}")
    messages = [str(d.get("message", "")) for d in diags]
    log_result("diagnostic messages carry no stray escapes",
               all(bs not in m for m in messages) and len(messages) >= 2, f"got: {messages!r}")

    # the server's own copy of the text: the formatter writes it back, and the
    # literal must come back exactly as the client sent it
    edits = result_of(c.request("textDocument/formatting", {
        "textDocument": {"uri": uri},
        "options": {"tabSize": 2, "insertSpaces": True}}))
    applied = apply_edits(text, edits or [])
    log_result("the server's copy keeps quotes, backslashes and tabs in a literal",
               literal in applied, repr(applied[:200]))
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_formatting_unterminated(c):
    """Formatting text that ends inside a literal or a comment answers.

    The formatter's scanner looped until the closing quote, the end of the
    block comment or the next line break, and never tested for the end of the
    text: an unterminated string, character or block comment, or a line
    comment on the last line with no newline after it, spun the server at
    full CPU and every later request went unanswered. A document is in that
    state every time someone types an opening quote.
    """
    bs = chr(92)
    shapes = [
        ("an unterminated string", 'class U1 {\n  function : Main(a : String[]) ~ Nil {\n    y := "a"b";\n  }\n}\n'),
        ("a string ending in an escaped backslash", 'class U2 {\n  function : Main(a : String[]) ~ Nil {\n    y := "a' + bs + bs + '"; z := 1;\n  }\n}\n'),
        ("an unterminated character", "class U3 {\n  function : Main(a : String[]) ~ Nil {\n    c := 'x;\n  }\n}\n"),
        ("an unterminated block comment", "class U4 {\n  #~ never closed\n  function : Main(a : String[]) ~ Nil {\n  }\n}\n"),
        ("a line comment on the last line", "class U5 {\n  function : Main(a : String[]) ~ Nil {\n  }\n}\n# last"),
    ]
    for n, (label, text) in enumerate(shapes):
        uri = path_to_uri(os.path.join(TESTS_DIR, f"lsp_unterminated_{n}.obs"))
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        c.diagnostics_for(uri, timeout=30)
        resp = c.request("textDocument/formatting", {
            "textDocument": {"uri": uri},
            "options": {"tabSize": 2, "insertSpaces": True}}, timeout=30)
        log_result(f"formatting {label} answers", resp is not None)
        if n == 1 and resp is not None:
            # valid code: the escaped backslash does not escape the closing quote
            applied = apply_edits(text, result_of(resp) or [])
            log_result("formatting keeps a literal that ends in an escaped backslash",
                       '"a' + bs + bs + '";' in applied and "z := 1;" in applied, repr(applied[:160]))
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
        if resp is None:
            return


def completion_items(resp):
    r = result_of(resp)
    if isinstance(r, dict):
        r = r.get("items")
    return r if isinstance(r, list) else []


def markup_value(doc):
    """The text of a MarkupContent, or None if it is not one."""
    if isinstance(doc, dict) and doc.get("kind") in ("markdown", "plaintext"):
        return doc.get("value")
    return None


def check_completion_docs(c, caps, probe_text, probe_uri):
    """Completion carries real signatures and documentation (#1228).

    Every item used to say "<name> details" and "<name> documentation", which
    the editor showed as written, and completionItem/resolve echoed the item
    back behind a resolveProvider of false.
    """
    log_result("completionProvider.resolveProvider is true",
               (caps.get("completionProvider") or {}).get("resolveProvider") is True,
               f"got: {caps.get('completionProvider')}")

    items = completion_items(c.request("textDocument/completion", dict(
        position_in(probe_text, probe_uri, "circle->GetArea", 1, 11),
        context={"triggerKind": 1})))
    placeholder = [i.get("label") for i in items
                   if " details" in str(i.get("detail", ""))
                   or " documentation" in str(i.get("documentation", ""))]
    log_result("no completion item carries placeholder text",
               bool(items) and not placeholder, f"{len(items)} items, placeholders on {placeholder[:5]}")
    keywords = [i for i in items if i.get("kind") == 14]
    log_result("keyword items say they are keywords",
               bool(keywords) and all(i.get("detail") == "keyword" for i in keywords),
               f"got: {[(i.get('label'), i.get('detail')) for i in keywords[:3]]}")

    area = next((i for i in items if i.get("label") == "GetArea"), None)
    log_result("completion offers the user method", area is not None,
               f"labels: {[i.get('label') for i in items][:12]}")
    if area:
        got = result_of(c.request("completionItem/resolve", area)) or {}
        log_result("resolve gives a user method its signature",
                   "GetArea" in str(got.get("detail", "")) and "Float" in str(got.get("detail", "")),
                   f"got: {got.get('detail')!r}")
        log_result("and documentation as MarkupContent",
                   "GetArea" in str(markup_value(got.get("documentation"))),
                   f"got: {got.get('documentation')!r}")
        log_result("resolve keeps the item's label and kind",
                   got.get("label") == "GetArea" and got.get("kind") == area.get("kind"),
                   f"got: {got.get('label')!r} {got.get('kind')!r}")

    # A library receiver: the documentation comes from objk_apis.json.
    text = ("class LibDocs {\n"
            "  function : Main(args : String[]) ~ Nil {\n"
            "    v := Collection.Vector->New()<String>;\n"
            "    v->AddBack(\"a\");\n"
            "    v->Each(" + chr(92) + "^(s) => s->PrintLine());\n"
            "  }\n"
            "}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_completion_docs.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    c.diagnostics_for(uri, timeout=60)

    def resolved(needle, offset, name):
        found = completion_items(c.request("textDocument/completion", dict(
            position_in(text, uri, needle, 1, offset), context={"triggerKind": 1})))
        item = next((i for i in found if i.get("label") == name), None)
        if item is None:
            return None, [i.get("label") for i in found][:12]
        return result_of(c.request("completionItem/resolve", item)) or {}, None

    got, labels = resolved("v->AddBack", 6, "AddBack")
    log_result("completion offers a library method", got is not None, f"labels: {labels}")
    if got is not None:
        log_result("resolve gives a library method its signature",
                   "Collection.Vector->AddBack" in str(got.get("detail", "")),
                   f"got: {got.get('detail')!r}")
        doc = markup_value(got.get("documentation"))
        log_result("and its documentation from the API index",
                   doc is not None and "Adds a value to the end" in doc
                   and got["documentation"].get("kind") == "markdown",
                   f"got: {got.get('documentation')!r}")

    got, labels = resolved("v->Each", 6, "Each")
    doc = markup_value((got or {}).get("documentation")) or ""
    # The index is written for the HTML pages: inside markdown code an entity
    # is shown literally, so it is decoded there (and only there -- outside
    # code the renderer decodes it, and a bare '<' could read as a tag).
    log_result("documentation code shows <H>, not &lt;H&gt;",
               "~ Vector<H>`" in doc and "~ Vector&lt;" not in doc, f"got: {doc[:200]!r}")
    # The index's strings are decoded once, by Data.JSON's parser: the example's
    # quotes and the lambda's backslash survive. The server used to decode them
    # itself as well, and a second decode drops a backslash it does not know
    # ("\(" is not a JSON escape).
    log_result("documentation keeps the example's quotes",
               'v->AddBack("a");' in doc, f"got: {doc[-160:]!r}")
    log_result("documentation keeps the example's backslash",
               chr(92) + "(String) ~ Nil" in doc and doc.count(chr(92) + chr(92)) == 0,
               f"got: {doc[-160:]!r}")

    hover = result_of(c.request("textDocument/hover",
                                position_in(text, uri, "AddBack", 1, 2))) or {}
    value = markup_value(hover.get("contents"))
    log_result("hover is MarkupContent",
               value is not None and hover["contents"].get("kind") == "markdown",
               f"got: {hover!r}"[:300])
    log_result("hover on a library method shows its documentation",
               "Adds a value to the end" in str(value), f"got: {str(value)[:160]!r}")

    hover = result_of(c.request("textDocument/hover",
                                position_in(probe_text, probe_uri, "circle := Circle", 1, 1))) or {}
    log_result("hover on a user type is MarkupContent too",
               markup_value(hover.get("contents")) is not None, f"got: {hover!r}"[:300])
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_enum_docs(c, apis_json):
    """Library enums: in the API index, completed after '->', and hovered.

    The index had no enums at all. doc_parser read them (the HTML reference has
    enum pages) but doc_json never wrote them out, so neither an enum nor its
    items had any documentation in the editor, and the analyzer only completes
    a program's own enums -- after 'ColumnType->' a library enum offered
    nothing but keywords.
    """
    with open(apis_json, encoding="utf-8") as f:
        index = json.load(f)
    enums = index.get("enum-details") or {}
    column_type = enums.get("Query.Structured.ColumnType") or {}
    log_result("API index lists bundle-level enums by bundle-qualified name",
               column_type.get("class") == "" and column_type.get("kind") == "enum"
               and [i.get("name") for i in column_type.get("items", [])][:2] == ["NONE", "INT"],
               f"got: {str(column_type)[:200]}")
    number_format = enums.get("System.Number#Format") or {}
    log_result("API index lists a class's enum as Bundle.Klass#Name, with values",
               number_format.get("class") == "System.Number"
               and ("HEX", "-18") in [(i.get("name"), i.get("value")) for i in number_format.get("items", [])],
               f"got: {str(number_format)[:200]}")
    protocol = enums.get("API.Inference.Client#Protocol") or {}
    log_result("API index keeps an enum item's own doc comment",
               "Open Inference Protocol" in str([i.get("description") for i in protocol.get("items", [])]),
               f"got: {str(protocol)[:200]}")

    text = ("use Query.Structured;\n"
            "\n"
            "class EnumDocs {\n"
            "  function : Main(args : String[]) ~ Nil {\n"
            "    t := ColumnType->INT;\n"
            "    q := Query.Structured.Compression->FAST;\n"
            "    f := Number->Format->HEX;\n"
            "    m := Mine->RED;\n"
            "  }\n"
            "}\n"
            "\n"
            "enum Mine {\n"
            "  RED,\n"
            "  GREEN\n"
            "}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_enum_docs.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    c.diagnostics_for(uri, timeout=60)

    def complete(needle, offset):
        return completion_items(c.request("textDocument/completion", dict(
            position_in(text, uri, needle, 1, offset), context={"triggerKind": 1})))

    def hover(needle, offset):
        got = result_of(c.request("textDocument/hover", position_in(text, uri, needle, 1, offset))) or {}
        return str(markup_value(got.get("contents")))

    items = complete("ColumnType->INT", len("ColumnType->"))
    labels = [i.get("label") for i in items]
    log_result("completion after a library enum's '->' lists its items",
               labels == ["NONE", "INT", "FLOAT", "STRING", "DATE", "BOOL", "OBJECT"]
               and all(i.get("kind") == 20 for i in items),
               f"got: {[(i.get('label'), i.get('kind')) for i in items][:10]}")
    log_result("and each item's value",
               any(i.get("detail") == "Query.Structured.ColumnType->INT = 1" for i in items),
               f"got: {[i.get('detail') for i in items][:3]}")

    items = complete("ColumnType->INT", len("ColumnType->I"))
    log_result("enum item completion filters by the typed prefix",
               [i.get("label") for i in items] == ["INT"], f"got: {[i.get('label') for i in items]}")

    items = complete("Compression->FAST", len("Compression->"))
    log_result("completion after a bundle-qualified enum",
               "FAST" in [i.get("label") for i in items], f"got: {[i.get('label') for i in items]}")

    items = complete("Format->HEX", len("Format->"))
    log_result("completion after a class's enum (Number->Format->)",
               "HEX" in [i.get("label") for i in items] and len(items) == 6,
               f"got: {[i.get('label') for i in items]}")

    items = complete("Mine->RED", len("Mine->"))
    log_result("a program's own enum is not taken for a library one",
               [i.get("label") for i in items if i.get("kind") == 20] == ["GREEN", "RED"]
               and not any("detail" in i for i in items if i.get("kind") == 20),
               f"got: {[(i.get('label'), i.get('detail')) for i in items][:8]}")

    labels = [i.get("label") for i in complete("ColumnType->INT", len("ColumnType->"))]
    log_result("index and analyzer items are merged without duplicates",
               len(labels) == len(set(labels)), f"got: {labels}")

    value = hover("ColumnType->INT", 2)
    log_result("hover on a library enum shows its documentation and items",
               "enum Query.Structured.ColumnType" in value and "storage type of a column" in value
               and "INT = 1" in value, f"got: {value[:200]!r}")

    value = hover("ColumnType->INT", len("ColumnType->I"))
    log_result("hover on a library enum item shows its value",
               "Query.Structured.ColumnType->INT = 1" in value, f"got: {value[:200]!r}")

    value = hover("Compression->FAST", 3)
    log_result("hover on a bundle-qualified enum",
               "enum Query.Structured.Compression" in value, f"got: {value[:200]!r}")

    value = hover("Format->HEX", len("Format->H"))
    log_result("hover on a class's enum item",
               "System.Number->Format->HEX = -18" in value, f"got: {value[:200]!r}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_rename_and_organize(c, probe_text, probe_uri):
    """prepareRename, name validation, and source.organizeImports (#1229)."""
    def prepare(needle, offset):
        return result_of(c.request("textDocument/prepareRename",
                                   position_in(probe_text, probe_uri, needle, 1, offset)))

    got = prepare("circle := Circle", 2)
    line, char = find_pos(probe_text, "circle := Circle")
    log_result("prepareRename on a local gives its range and name",
               isinstance(got, dict) and got.get("placeholder") == "circle"
               and got.get("range") == {"start": {"line": line, "character": char},
                                        "end": {"line": line, "character": char + 6}},
               f"got: {got!r}")
    log_result("prepareRename declines a keyword", prepare("if(drawable", 0) is None)
    log_result("prepareRename declines a string literal", prepare('"circle"', 2) is None)
    log_result("prepareRename declines a library method",
               prepare("total->PrintLine", 9) is None)
    got = prepare("@radius := radius", 3)
    log_result("prepareRename on an instance variable includes its '@'",
               isinstance(got, dict) and got.get("placeholder") == "@radius", f"got: {got!r}")

    for bad in ("x y", "if", "1abc", "a-b"):
        resp = c.request("textDocument/rename", dict(
            position_in(probe_text, probe_uri, "circle := Circle", 1, 2), newName=bad))
        log_result(f"rename refuses {bad!r}",
                   bool(resp) and "result" not in resp
                   and resp.get("error", {}).get("code") == -32803, f"got: {resp!r}"[:200])

    # Renaming an instance variable wrote the new name over '@radius' without
    # its '@', and missed the class-level declaration: either way the result
    # did not compile.
    ren = result_of(c.request("textDocument/rename", dict(
        position_in(probe_text, probe_uri, "@radius := radius", 1, 3), newName="rad")))
    edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
    applied = apply_edits(probe_text, edits)
    log_result("renaming an instance variable keeps its '@'",
               bool(edits) and all(e.get("newText") == "@rad" for e in edits),
               f"newTexts: {sorted({e.get('newText') for e in edits})}")
    dline, _ = find_pos(probe_text, "@radius : Float")
    log_result("and renames its declaration",
               any(e["range"]["start"]["line"] == dline for e in edits)
               and "@radius" not in applied and "@rad : Float" in applied,
               f"edit lines: {sorted(e['range']['start']['line'] for e in edits)}")

    # --- organizeImports ---------------------------------------------------
    def organize(name, text, only=("source.organizeImports",)):
        uri = path_to_uri(os.path.join(TESTS_DIR, f"lsp_organize_{name}.obs"))
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        context = {"diagnostics": []}
        if only is not None:
            context["only"] = list(only)
        got = result_of(c.request("textDocument/codeAction", {
            "textDocument": {"uri": uri},
            "range": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 0}},
            "context": context})) or []
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
        actions = [a for a in got if isinstance(a, dict) and a.get("kind") == "source.organizeImports"]
        if not actions:
            return None
        return apply_edits(text, actions[0].get("edit", {}).get("changes", {}).get(uri, []))

    body = "class Org {\n  function : Main(args : String[]) ~ Nil {\n  }\n}\n"
    messy = "#~\nheader\n~#\n\nuse System.IO;\nuse Collection;\n\nuse System.IO;\n\n" + body
    log_result("organizeImports sorts and deduplicates the 'use' block",
               organize("messy", messy) == "#~\nheader\n~#\n\nuse Collection;\nuse System.IO;\n\n" + body,
               repr(organize("messy", messy))[:200])
    log_result("organizeImports keeps one statement as one statement",
               organize("single", "use System.IO, Collection;\n\n" + body)
               == "use Collection, System.IO;\n\n" + body)
    log_result("organizeImports is answered for the parent kind 'source'",
               organize("parent", messy, ("source",)) is not None)
    log_result("organizeImports offers nothing for a sorted block",
               organize("sorted", "use Collection;\nuse System.IO;\n\n" + body) is None)
    log_result("organizeImports is not offered at a plain lightbulb",
               organize("lightbulb", messy, None) is None)
    crlf = ("use System.IO;\nuse Collection;\n\n" + body).replace("\n", "\r\n")
    log_result("organizeImports keeps CRLF line endings",
               organize("crlf", crlf) == ("use Collection;\nuse System.IO;\n\n" + body).replace("\n", "\r\n"))


def range_key(r):
    return ((r["start"]["line"], r["start"]["character"]),
            (r["end"]["line"], r["end"]["character"]))


def inside(inner, outer):
    (a, b), (c, d) = range_key(inner), range_key(outer)
    return c <= a and b <= d


def symbol_tree_faults(symbols, text, parent=None, path=""):
    """Every rule a client enforces on DocumentSymbol[], as a list of faults.

    VS Code rejects the WHOLE answer when one selectionRange falls outside its
    range, so a single bad node empties the outline.
    """
    lines = text.split("\n")
    faults = []
    previous = None
    for s in symbols:
        name = f"{path}/{s.get('name')}"
        rng, sel = s.get("range"), s.get("selectionRange")
        if not rng or not sel:
            faults.append(f"{name}: no range or selectionRange")
            continue
        if not inside(sel, rng):
            faults.append(f"{name}: selectionRange {range_key(sel)} outside range {range_key(rng)}")
        if parent and not inside(rng, parent):
            faults.append(f"{name}: range outside its parent's")
        if previous and range_key(previous)[1] > range_key(rng)[0]:
            faults.append(f"{name}: overlaps the symbol before it")
        line = lines[sel["start"]["line"]] if sel["start"]["line"] < len(lines) else ""
        selected = line[sel["start"]["character"]:sel["end"]["character"]]
        if selected != s.get("name"):
            faults.append(f"{name}: selectionRange selects {selected!r}")
        previous = rng
        faults += symbol_tree_faults(s.get("children") or [], text, rng, name)
    return faults


def check_document_symbol_tree(c, probe_text, probe_uri):
    """documentSymbol answers a DocumentSymbol tree to a client that takes one (#1230)."""
    syms = result_of(c.request("textDocument/documentSymbol",
                               {"textDocument": {"uri": probe_uri}})) or []
    top = {s.get("name"): s for s in syms if isinstance(s, dict)}
    log_result("documentSymbol answers a tree (DocumentSymbol[])",
               bool(top) and all("selectionRange" in s and "location" not in s for s in top.values()),
               f"got: {json.dumps(syms)[:200]}")
    probe = top.get("Probe") or {}
    kids = {k.get("name"): k for k in probe.get("children") or []}
    log_result("methods are nested under their class",
               {"Main", "Describe"} <= set(kids), f"Probe's children: {sorted(kids)}")
    log_result("an enum declared in a class is nested under it",
               (kids.get("Kind") or {}).get("kind") == 10, f"Probe's children: {sorted(kids)}")
    log_result("an interface is reported as an interface",
               (top.get("Drawable") or {}).get("kind") == 11,
               f"got kind {(top.get('Drawable') or {}).get('kind')}")
    faults = symbol_tree_faults(syms, probe_text)
    log_result("every symbol range holds its name and its children", not faults, f"{faults[:4]}")

    path = os.path.join(REPO_ROOT, "core", "compiler", "lib_src", "json.obs")
    with open(path, encoding="utf-8") as fh:
        text = fh.read()
    uri = path_to_uri(path)
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    syms = result_of(c.request("textDocument/documentSymbol",
                               {"textDocument": {"uri": uri}}, timeout=60)) or []
    bundles = [s for s in syms if isinstance(s, dict) and s.get("kind") == 3]
    classes = [k for b in bundles for k in b.get("children") or []]
    log_result("a real library file nests its classes under their bundles",
               len(bundles) >= 2 and any(k.get("name") == "JsonElement"
                                         and k.get("detail") == "Data.JSON.JsonElement" for k in classes),
               f"bundles {[b.get('name') for b in bundles]}, classes {[k.get('name') for k in classes][:6]}")
    faults = symbol_tree_faults(syms, text)
    log_result("and every range in it is well formed", not faults, f"{len(faults)}: {faults[:3]}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})

    # Every library source (about 30 s). The probe and json.obs were clean
    # while nine of these were not: lambdas' synthetic classes, a default-
    # parameter method compiled into one overload per arity at one position,
    # and native method ends that ran into the next method, which nested
    # methods inside methods six deep.
    bad = []
    sources = sorted(glob.glob(os.path.join(REPO_ROOT, "core", "compiler", "lib_src", "*.obs")))
    for path in sources:
        with open(path, encoding="utf-8", errors="replace") as fh:
            text = fh.read()
        uri = path_to_uri(path)
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        resp = c.request("textDocument/documentSymbol", {"textDocument": {"uri": uri}}, timeout=120)
        faults = symbol_tree_faults(result_of(resp) or [], text)
        if resp is None or "error" in resp or faults:
            bad.append((os.path.basename(path), faults[:2] if faults else resp))
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
    log_result(f"every library source has a well-formed outline ({len(sources)} files)",
               len(sources) > 40 and not bad, f"{len(bad)} bad: {bad[:3]}")


def flatten_symbols(symbols):
    out = []
    for s in symbols or []:
        if isinstance(s, dict):
            out.append(s)
            out += flatten_symbols(s.get("children"))
    return out


def decode_tokens(data):
    """LSP's relative token encoding -> absolute (line, char, length, type, mods)."""
    out, line, char = [], 0, 0
    for i in range(0, len(data or []) - 4, 5):
        dl, dc, length, typ, mods = data[i:i + 5]
        line += dl
        char = char + dc if dl == 0 else dc
        out.append((line, char, length, typ, mods))
    return out


def apply_token_edits(data, edits):
    data = list(data)
    for e in sorted(edits, key=lambda e: e["start"], reverse=True):
        data[e["start"]:e["start"] + e.get("deleteCount", 0)] = e.get("data", [])
    return data


def check_tokens_lens_links(c, caps, probe_text, probe_uri):
    """semanticTokens range and delta, codeLens and documentLink (#1235)."""
    sem = caps.get("semanticTokensProvider") or {}
    log_result("semantic tokens advertise range and full/delta",
               sem.get("range") is True and sem.get("full") == {"delta": True}, f"got: {sem}")
    log_result("codeLens and documentLink are advertised",
               "codeLensProvider" in caps and "documentLinkProvider" in caps)

    full = result_of(c.request("textDocument/semanticTokens/full",
                               {"textDocument": {"uri": probe_uri}})) or {}
    tokens = decode_tokens(full.get("data"))
    log_result("full semantic tokens carry a resultId", bool(full.get("resultId")) and bool(tokens),
               f"got keys {sorted(full)}")
    lo, hi = 70, 90
    ranged = result_of(c.request("textDocument/semanticTokens/range", {
        "textDocument": {"uri": probe_uri},
        "range": {"start": {"line": lo, "character": 0}, "end": {"line": hi, "character": 0}}})) or {}
    want = [t for t in tokens if lo <= t[0] <= hi]
    log_result("range tokens are the full tokens on those lines",
               bool(want) and decode_tokens(ranged.get("data")) == want,
               f"{len(decode_tokens(ranged.get('data')))} vs {len(want)}")

    # a delta, applied to the tokens it follows, gives the new tokens
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_tokens_delta.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": probe_text}})
    c.diagnostics_for(uri, timeout=60)
    before = result_of(c.request("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})) or {}
    line, _ = find_pos(probe_text, "total->PrintLine")
    c.notifications.clear()
    c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2}, "contentChanges": [{
        "range": {"start": {"line": line, "character": 0}, "end": {"line": line, "character": 0}},
        "text": "\t\tsquare->Draw()->PrintLine();\n"}]})
    c.diagnostics_for(uri, timeout=60)
    delta = result_of(c.request("textDocument/semanticTokens/full/delta", {
        "textDocument": {"uri": uri}, "previousResultId": before.get("resultId")})) or {}
    after = result_of(c.request("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})) or {}
    edits = delta.get("edits")
    log_result("a delta answers edits, not every token",
               isinstance(edits, list) and len(edits) == 1 and "data" not in delta,
               f"got keys {sorted(delta)}")
    log_result("applying the delta gives the new tokens",
               isinstance(edits, list) and after.get("data")
               and apply_token_edits(before.get("data") or [], edits) == after["data"],
               f"{len(before.get('data') or [])} -> {len(after.get('data') or [])}")
    stale = result_of(c.request("textDocument/semanticTokens/full/delta", {
        "textDocument": {"uri": uri}, "previousResultId": "no-such-result"})) or {}
    log_result("a delta from an unknown result answers full tokens",
               stale.get("data") == after.get("data") and "edits" not in stale, f"got keys {sorted(stale)}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})

    # codeLens: how to run the program, here as a label (no client command)
    lenses = result_of(c.request("textDocument/codeLens", {"textDocument": {"uri": probe_uri}})) or []
    main_line, main_char = find_pos(probe_text, "function : Main(", 1, len("function : "))
    title = ((lenses[0] if lenses else {}).get("command") or {}).get("title", "")
    log_result("a code lens sits on Main",
               len(lenses) == 1 and lenses[0]["range"]["start"] == {"line": main_line, "character": main_char},
               f"got: {lenses}")
    log_result("and says how to build and run the file",
               title == "Run: obc -src lsp_probe.obs -dest lsp_probe.obe && obr lsp_probe.obe", f"title {title!r}")

    # documentLink: each documented 'use' bundle
    text = "use Collection, System.IO;\nuse Bogus.Bundle;\n\nclass Links {\n  function : Main(args : String[]) ~ Nil {\n  }\n}\n"
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_links.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    links = result_of(c.request("textDocument/documentLink", {"textDocument": {"uri": uri}})) or []
    lines = text.split("\n")
    linked = {lines[l["range"]["start"]["line"]][l["range"]["start"]["character"]:l["range"]["end"]["character"]]:
              l.get("target") for l in links}
    log_result("documentLink links each documented 'use' bundle",
               set(linked) == {"Collection", "System.IO"}, f"got: {linked}")
    log_result("to its entry in the API reference",
               linked.get("Collection") == "https://www.objeck.org/api/latest/index.html?scrollTo=collection",
               f"got: {linked.get('Collection')!r}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_large_real_file(c):
    """Every read-only handler over a real library source, errors and all.

    lsp_probe.obs is deliberately small and clean. lib_src/json.obs is neither:
    2.5k lines, two bundles, and -- opened without its build.json -- ten
    diagnostics. documentSymbol killed the server on it, because the native
    symbol walk lost every bundle but the last (#1214).
    """
    path = os.path.join(REPO_ROOT, "core", "compiler", "lib_src", "json.obs")
    if not os.path.exists(path):
        log_result("large real file: fixture present", False, path)
        return
    with open(path, encoding="utf-8") as fh:
        text = fh.read()
    uri = path_to_uri(path)
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    log_result("large real file: diagnostics published",
               c.diagnostics_for(uri, timeout=60) is not None)

    doc = {"textDocument": {"uri": uri}}
    mid = {"line": text[:text.find("class JsonElement")].count("\n"), "character": 8}
    last = text.count("\n")
    requests = [
        ("documentSymbol", "textDocument/documentSymbol", doc),
        ("semanticTokens/full", "textDocument/semanticTokens/full", doc),
        ("foldingRange", "textDocument/foldingRange", doc),
        ("selectionRange", "textDocument/selectionRange", dict(doc, positions=[mid])),
        ("inlayHint", "textDocument/inlayHint", dict(doc, range={
            "start": {"line": 0, "character": 0}, "end": {"line": last, "character": 0}})),
        ("hover", "textDocument/hover", dict(doc, position=mid)),
        ("documentHighlight", "textDocument/documentHighlight", dict(doc, position=mid)),
    ]
    symbols = None
    first = {}
    for label, method, params in requests:
        resp = c.request(method, params, timeout=60)
        first[label] = result_of(resp)
        if label == "documentSymbol":
            symbols = result_of(resp)
        log_result(f"large real file: {label} answers", resp is not None,
                   "no response (server down?)")

    # a tree (DocumentSymbol[]) or a flat list (SymbolInformation[]), either way
    flat = flatten_symbols(symbols)
    names = {s.get("detail") or s.get("name") for s in flat}
    log_result("large real file: symbols from both bundles",
               {"Data.JSON.JsonElement", "Data.JSON.Scheme.FunctionType"} <= names,
               f"{len(names)} names, e.g. {sorted(n for n in names if n)[:6]}")

    # A bundle spans its 'bundle' keyword to its closing brace. The start was the
    # file's first 'use', and a named bundle's end was never recorded, so it read
    # as uninitialized memory: 140421408 in one run and 0 in the next (#1218).
    lines = text.split("\n")
    opening = next(i for i, l in enumerate(lines) if l.startswith("bundle Data.JSON {"))
    second = next(i for i, l in enumerate(lines) if l.startswith("bundle Data.JSON.Scheme {"))
    closing = max(i for i, l in enumerate(lines[:second]) if l.startswith("}"))
    ns = next((s for s in flat if s.get("name") == "Data.JSON" and s.get("kind") == 3), None)
    rng = (ns or {}).get("range") or (ns or {}).get("location", {}).get("range", {})
    log_result("large real file: a bundle spans 'bundle' to its closing brace",
               rng.get("start", {}).get("line") == opening and rng.get("end", {}).get("line") == closing,
               f"got {rng}, want lines {opening}..{closing}")

    # The analysis is kept between requests now (#1218): asking again, with no
    # edit in between, must give the same answer, not a second, damaged analysis.
    again = result_of(c.request("textDocument/documentSymbol", doc, timeout=60))
    log_result("large real file: a repeated request gets the same answer",
               json.dumps(again, sort_keys=True) == json.dumps(symbols, sort_keys=True))
    tokens_again = c.request("textDocument/semanticTokens/full", doc, timeout=60)
    log_result("large real file: and so does a different one after it",
               tokens_again is not None
               and json.dumps(result_of(tokens_again), sort_keys=True)
               == json.dumps(first.get("semanticTokens/full"), sort_keys=True))

    # Several standalone documents are open by now. workspace/symbol then asks
    # for every open document's text, and that path dereferenced a Nil uri.
    ws = c.request("workspace/symbol", {"query": "JsonElement"}, timeout=60)
    log_result("workspace/symbol with several open documents answers", ws is not None,
               "no response (server down?)")
    log_result("and finds the class in the large file",
               any(str(s.get("name", "")).endswith("JsonElement")
                   for s in result_of(ws) or [] if isinstance(s, dict)),
               json.dumps(result_of(ws))[:160])
    c.notify("textDocument/didClose", doc)


def column(line, index, encoding):
    """The column of line[index] in the negotiated position encoding."""
    if encoding == "utf-32":
        return index
    return len(line[:index].encode("utf-16-le")) // 2


def check_text_encoding(c, caps):
    """Non-ASCII text, sent the two legal ways, lands where the client put it.

    A client may send a non-ASCII character raw (UTF-8) or as a \\u escape.
    The server kept escapes literally in its copy of the document, so every
    column after the character was off by five (BMP) or ten (an emoji) (#1216).
    """
    encoding = caps.get("positionEncoding")
    log_result("positionEncoding is advertised", encoding in ("utf-16", "utf-32"),
               f"got: {encoding}")
    if os.name == "nt":
        log_result("positionEncoding is utf-16 where a Char is UTF-16", encoding == "utf-16")
    else:
        log_result("positionEncoding is utf-32 where a Char is a code point and it is offered",
                   encoding == "utf-32", f"got: {encoding}")

    check_unicode_columns(c, encoding, "")


def check_unicode_columns(c, encoding, tag):
    """Diagnostics and edits after a non-ASCII character, in `encoding`."""
    shapes = [("comment", "# caf{ch}\nclass U{n} {{\n  function : Main(a : String[]) ~ Nil {{\n"
                          "    y := zzz;\n  }}\n}}\n", 3),
              ("literal", "class U{n} {{\n  function : Main(a : String[]) ~ Nil {{\n"
                          "    s := \"caf{ch}\"; s->PrintLine(); y := zzz;\n  }}\n}}\n", 2)]
    n = 0
    for where, template, line_no in shapes:
        for ch_name, ch in (("e-acute", "é"), ("emoji", "\U0001F600")):
            for escaped in (True, False):
                n += 1
                text = template.format(ch=ch, n=n)
                uri = path_to_uri(os.path.join(TESTS_DIR, f"lsp_unicode_{tag.strip(': ')}{n}.obs"))
                c.send_raw(json.dumps({"jsonrpc": "2.0", "method": "textDocument/didOpen",
                                       "params": {"textDocument": {
                                           "uri": uri, "languageId": "objeck", "version": 1,
                                           "text": text}}}, ensure_ascii=escaped).encode("utf-8"))
                diags = c.diagnostics_for(uri, timeout=60) or []
                line = text.split("\n")[line_no]
                want = {"line": line_no, "character": column(line, line.index("zzz"), encoding)}
                got = [d["range"]["start"] for d in diags if "zzz" in str(d.get("message", ""))]
                how = "escaped" if escaped else "raw"
                label = f"{tag}{where} with {ch_name} sent {how}"
                log_result(f"{label}: diagnostic column", want in got, f"want {want}, got {got}")

                # an edit after the character lands in the right place too
                c.notifications.clear()
                col = column(line, line.index("zzz"), encoding)
                c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
                         "contentChanges": [{"range": {
                             "start": {"line": line_no, "character": col},
                             "end": {"line": line_no, "character": col + 3}}, "text": "qqq"}]})
                diags = c.diagnostics_for(uri, timeout=60) or []
                got = [d["range"]["start"] for d in diags if "qqq" in str(d.get("message", ""))]
                log_result(f"{label}: an edit after it", want in got, f"want {want}, got {got}")
                c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_clamped_positions(c):
    # A position past the end of its line means the end of that line. It ran on
    # into the next line; one past the last line was dropped silently (#1216).
    text = "class Clamp {\n  function : Main(a : String[]) ~ Nil {\n  }\n}\n"
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_clamp.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    c.diagnostics_for(uri, timeout=60)
    c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
             "contentChanges": [
                 {"range": {"start": {"line": 0, "character": 40}, "end": {"line": 0, "character": 40}},
                  "text": " # past the end"},
                 {"range": {"start": {"line": 9, "character": 0}, "end": {"line": 9, "character": 0}},
                  "text": "# appended\n"}]})
    expected = text.replace("class Clamp {", "class Clamp { # past the end", 1) + "# appended\n"
    edits = result_of(c.request("textDocument/formatting", {
        "textDocument": {"uri": uri}, "options": {"tabSize": 2, "insertSpaces": True}}))
    end = (edits or [{}])[0].get("range", {}).get("end")
    log_result("positions past a line, or past the document, are clamped",
               end == document_end(expected), f"server's end {end}, editor's {document_end(expected)}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


def check_analyzer_enum_items(obr, server_obe, apis_json, bin_dir):
    """The analyzer's own enum-item completion, with the index's enums removed.

    ContextAnalyzer::GetCompletion looked for enum items inside its loop over
    the class's instance variables, so a class without one got none; it needed
    a typed prefix, and it found only a program enum declared in a class. A
    bundle-level enum, a library enum, or 'Enum->' with nothing typed after it
    offered only keywords.
    """
    with open(apis_json, encoding="utf-8") as f:
        index = json.load(f)
    index.pop("enum-details", None)
    tmp_dir = tempfile.mkdtemp(prefix="objk-lsp-")
    stripped = os.path.join(tmp_dir, "objk_apis.json")
    with open(stripped, "w", encoding="utf-8") as f:
        json.dump(index, f)

    c = LspClient(obr, server_obe, stripped, bin_dir)
    try:
        c.request("initialize", {"processId": os.getpid(), "rootUri": None, "capabilities": {}}, timeout=90)
        c.notify("initialized", {})

        text = ("class Holder {\n"
                "  enum Shade {\n"
                "    LIGHT,\n"
                "    DARK\n"
                "  }\n"
                "\n"
                "  function : Pick() ~ Int {\n"
                "    return Shade->DARK->As(Int);\n"
                "  }\n"
                "}\n"
                "\n"
                "class Analyzer {\n"
                "  function : Main(args : String[]) ~ Nil {\n"
                "    m := Mine->GREEN;\n"
                "    s := Holder->Shade->LIGHT;\n"
                "    f := Number->Format->HEX;\n"
                "  }\n"
                "}\n"
                "\n"
                "enum Mine {\n"
                "  RED,\n"
                "  GREEN\n"
                "}\n")
        uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_analyzer_enums.obs"))
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        c.diagnostics_for(uri, timeout=60)

        def enum_items(needle, offset):
            found = completion_items(c.request("textDocument/completion", dict(
                position_in(text, uri, needle, 1, offset), context={"triggerKind": 1})))
            return [i.get("label") for i in found if i.get("kind") == 20]

        got = enum_items("Mine->GREEN", len("Mine->"))
        log_result("analyzer: a program enum at bundle level, nothing typed after '->'",
                   got == ["GREEN", "RED"], f"got: {got}")
        got = enum_items("Mine->GREEN", len("Mine->G"))
        log_result("analyzer: enum items filter by the typed prefix", got == ["GREEN"], f"got: {got}")
        got = enum_items("Holder->Shade->LIGHT", len("Holder->Shade->"))
        log_result("analyzer: a program enum declared in another class",
                   got == ["DARK", "LIGHT"], f"got: {got}")
        got = enum_items("Shade->DARK", len("Shade->"))
        log_result("analyzer: a class's own enum, in a class with no fields",
                   got == ["DARK", "LIGHT"], f"got: {got}")
        got = enum_items("Format->HEX", len("Format->"))
        log_result("analyzer: a library enum declared in a class, through the linker",
                   sorted(got) == ["DEC", "DEFAULT", "FIXED", "HEX", "OCT", "SCIENTIFIC"], f"got: {got}")
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
    finally:
        c.close()
        shutil.rmtree(tmp_dir, ignore_errors=True)


def check_utf16_only_client(obr, server_obe, apis_json, bin_dir):
    """A client that offers only UTF-16 gets UTF-16 columns everywhere (#1226).

    Where a Char is a whole code point (Linux, macOS) the server counted an
    emoji as one column and the client as two, so every column after it on its
    line was one short -- diagnostics, navigation, semantic tokens, and the
    client's own edits. VS Code offers only UTF-16. On Windows a Char is a
    UTF-16 unit, so this holds by construction there.
    """
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        resp = c.request("initialize", {"processId": os.getpid(), "rootUri": None,
                                        "capabilities": {}}, timeout=90)
        encoding = ((result_of(resp) or {}).get("capabilities") or {}).get("positionEncoding")
        log_result("utf-16 client: positionEncoding is utf-16", encoding == "utf-16", f"got: {encoding}")
        c.notify("initialized", {})
        check_unicode_columns(c, "utf-16", "utf-16 client: ")

        # a request's position, and the ranges and tokens that come back
        text = ("class Wide {\n  function : Main(a : String[]) ~ Nil {\n"
                "    s := \"\U0001F600\"; t := s; t->PrintLine();\n  }\n}\n")
        uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_utf16_wide.obs"))
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        c.diagnostics_for(uri, timeout=60)
        line = text.split("\n")[2]
        use = line.index("t := s") + len("t := ")
        highlights = result_of(c.request("textDocument/documentHighlight", {
            "textDocument": {"uri": uri},
            "position": {"line": 2, "character": column(line, use, "utf-16")}})) or []
        starts = sorted(h["range"]["start"]["character"] for h in highlights)
        want = sorted({column(line, line.index("s := "), "utf-16"), column(line, use, "utf-16")})
        log_result("utf-16 client: a position after an emoji resolves, and its ranges come back in UTF-16",
                   starts == want, f"got {starts}, want {want}")

        tokens = decode_tokens((result_of(c.request("textDocument/semanticTokens/full", {
            "textDocument": {"uri": uri}})) or {}).get("data"))
        call_column = column(line, line.index("PrintLine"), "utf-16")
        log_result("utf-16 client: semantic tokens after an emoji sit at UTF-16 columns",
                   any(t[0] == 2 and t[1] == call_column and t[2] == len("PrintLine") for t in tokens),
                   f"line 2 tokens {[t for t in tokens if t[0] == 2]}, want one at {call_column}")
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
    finally:
        c.close()


def queued_batch(c, uri, attempt):
    """One run of the queued-batch scenario of check_batching.

    Opens a large file so the server is busy analyzing it, sends a request, its
    cancel, a hover about `uri`, a request that names no document and an edit of `uri`
    in ONE write, and reports how each was answered. `attempt` keeps the ids and the
    edit's version unique across runs.
    """
    path = os.path.join(REPO_ROOT, "core", "compiler", "lib_src", "lang.obs")
    with open(path, encoding="utf-8") as fh:
        big = fh.read()
    busy = path_to_uri(os.path.join(TESTS_DIR, "lsp_busy.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": busy, "languageId": "objeck", "version": 1, "text": big}})
    # let that analysis start, then send the four in one write so they are read
    # while it runs
    time.sleep(0.05)
    cancel_id, stale_id, none_id = (f"cancel-me-{attempt}", f"stale-{attempt}", f"no-document-{attempt}")
    queued = [
        {"jsonrpc": "2.0", "id": cancel_id, "method": "textDocument/documentSymbol",
         "params": {"textDocument": {"uri": uri}}},
        {"jsonrpc": "2.0", "method": "$/cancelRequest", "params": {"id": cancel_id}},
        {"jsonrpc": "2.0", "id": stale_id, "method": "textDocument/hover",
         "params": {"textDocument": {"uri": uri}, "position": {"line": 3, "character": 6}}},
        # names no document, so no edit can make it stale
        {"jsonrpc": "2.0", "id": none_id, "method": "workspace/symbol",
         "params": {"query": "Burst"}},
        {"jsonrpc": "2.0", "method": "textDocument/didChange", "params": {
            "textDocument": {"uri": uri, "version": 22 + attempt},
            "contentChanges": [{"range": {"start": {"line": 0, "character": 0},
                                          "end": {"line": 0, "character": 0}}, "text": "# edited\n"}]}},
    ]
    wire = b""
    for m in queued:
        head, body = frame(m)
        wire += head + body
    try:
        c.sock.sendall(wire)
    except OSError:
        pass
    cancelled = c.response_to(cancel_id, timeout=60)
    stale = c.response_to(stale_id, timeout=60)
    no_document = c.response_to(none_id, timeout=60)
    c.notify("textDocument/didClose", {"textDocument": {"uri": busy}})
    return {
        "cancelled": (cancelled or {}).get("error", {}).get("code") == -32800,
        "stale": (stale or {}).get("error", {}).get("code") == -32801,
        "no_document": no_document is not None and "result" in no_document,
        "cancelled_resp": cancelled, "stale_resp": stale, "no_document_resp": no_document,
    }


def check_batching(c):
    """A burst of edits costs one analysis, and queued work can be refused (#1217).

    The server read one message, handled it, then read the next: each
    keystroke paid for a whole-workspace analysis and published diagnostics,
    every request waited behind all of them, and a cancel arrived only after
    its request had been answered.
    """
    text = ("class Burst {\n  function : Main(a : String[]) ~ Nil {\n"
            "    x := 1;\n    x->PrintLine();\n  }\n}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_burst.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    c.diagnostics_for(uri, timeout=60)

    c.notifications.clear()
    final_text = text
    for v in range(2, 22):
        # typing 'y' at the start of line 2, twenty times
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": v},
                 "contentChanges": [{"range": {"start": {"line": 2, "character": 4},
                                               "end": {"line": 2, "character": 4}}, "text": "y"}]})
        final_text = final_text.replace("    ", "    y", 1) if v == 2 else \
            final_text.replace("    y", "    yy", 1)
    start = time.time()
    resp = c.request("textDocument/documentSymbol", {"textDocument": {"uri": uri}}, timeout=60)
    log_result("a request after a burst of edits is answered promptly",
               resp is not None and time.time() - start < 10,
               f"{time.time() - start:.2f}s")
    c.drain(1.5)
    pubs = [n for n in c.notifications if n.get("method") == "textDocument/publishDiagnostics"
            and n["params"].get("uri", "").lower() == uri.lower()]
    # once, normally; a scheduling stall mid-burst on a loaded runner may split it
    log_result("twenty edits publish diagnostics once", 1 <= len(pubs) <= 3, f"{len(pubs)} publishes")
    log_result("for the final version",
               bool(pubs) and pubs[-1]["params"].get("version") == 21,
               f"version {pubs[-1]['params'].get('version') if pubs else None}")

    # the coalesced result matches a fresh analysis of the same text
    fresh = path_to_uri(os.path.join(TESTS_DIR, "lsp_burst_fresh.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": fresh, "languageId": "objeck", "version": 1, "text": final_text}})
    want = sorted(d["message"] for d in (c.diagnostics_for(fresh, timeout=60) or []))
    got = sorted(d["message"] for d in (pubs[-1]["params"]["diagnostics"] if pubs else []))
    log_result("and match a fresh analysis of the same text", want == got,
               f"burst {got} vs fresh {want}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": fresh}})

    # Keep the server busy analyzing a large file, and meanwhile queue a request and
    # its cancel, then a hover and an edit to the hover's document: all four are
    # handled in one batch once the analysis ends. That only happens when the four
    # arrive WHILE it runs. A first version used a 2.8k-line file and slept 50 ms,
    # and on a fast runner the analysis finished before the messages were sent:
    # the server then read them one by one, answered the hover normally (a correct
    # reply) and the check failed. So the busy file is large enough that the
    # analysis outlasts the send by a wide margin, and the scenario may be run again
    # (three times at most, each with fresh ids) if a scheduling stall still splits
    # the batch. It fails only when no run shows all three behaviours.
    outcome = None
    for attempt in range(3):
        outcome = queued_batch(c, uri, attempt)
        if outcome["cancelled"] and outcome["stale"] and outcome["no_document"]:
            break
    log_result("a request cancelled while queued gets RequestCancelled",
               outcome["cancelled"], f"got: {outcome['cancelled_resp']}")
    log_result("a request whose document then changed gets ContentModified",
               outcome["stale"], f"got: {outcome['stale_resp']}")
    # It inherited the hover's 'changed later' mark: a loop-body local that was
    # declared but not assigned keeps the previous pass's value.
    log_result("a request that names no document is answered, not ContentModified",
               outcome["no_document"], f"got: {outcome['no_document_resp']}")
    c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})


FATAL_MAIN = """class FatalMain {
	function : Main(args : String[]) ~ Nil {
		"still here"->PrintLine();
	}
}
"""


def check_fatal_library(obr, server_obe, apis_json, bin_dir):
    """A library that cannot be linked is an error in the document, not the end of the server.

    The compiler's back end ended the process (exit(1)) when a library in the
    build.json could not be read: one misspelled name took the language server
    down with every open document. It throws now, the diagnostics library turns
    it into an error on the program, and the server answers on.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-fatal-")
    try:
        main_path = os.path.join(work, "main.obs")
        with open(main_path, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(FATAL_MAIN)

        def write_build(libs):
            with open(os.path.join(work, "build.json"), "w", encoding="utf-8") as fh:
                json.dump({"files": ["main.obs"], "libs": libs, "flags": ""}, fh)

        write_build(["no_such_library_zq.obl"])
        root = path_to_uri(work)
        main_uri = root + "/main.obs"

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": root, "capabilities": {},
                "workspaceFolders": [{"uri": root, "name": "fatal"}]}, timeout=90)
            c.notify("initialized", {})

            def fresh_diagnostics(timeout=60):
                end = time.time() + timeout
                while time.time() < end:
                    for n in c.notifications:
                        if (n.get("method") == "textDocument/publishDiagnostics"
                                and n["params"].get("uri", "").lower() == main_uri.lower()):
                            c.notifications.remove(n)
                            return n["params"].get("diagnostics", [])
                    if c.proc.poll() is not None:
                        return None
                    c.drain(0.2)
                return None

            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": main_uri, "languageId": "objeck", "version": 1, "text": FATAL_MAIN}})
            diags = fresh_diagnostics()
            messages = [d.get("message", "") for d in diags or [] if d.get("severity") == 1]
            log_result("fatal: an unreadable library is reported as an error on the document",
                       any("no_such_library_zq" in m for m in messages),
                       f"exit={c.proc.poll()} diagnostics={diags}")
            log_result("fatal: and the server is still running", c.proc.poll() is None,
                       f"exit code {c.proc.poll()}")

            # the other queries do not reach the dead analysis, and do not end the server
            hover = c.request("textDocument/hover", position_in(FATAL_MAIN, main_uri, "PrintLine", 1, 2),
                              timeout=60)
            log_result("fatal: a hover on the failed program is answered",
                       hover is not None and "error" not in hover, f"{hover}")
            log_result("fatal: and the server survives it", c.proc.poll() is None,
                       f"exit code {c.proc.poll()}")

            # mend the build.json: the same document analyzes cleanly again
            write_build(["gen_collect.obl"])
            c.notifications.clear()
            c.notify("workspace/didChangeWatchedFiles", {"changes": [
                {"uri": root + "/build.json", "type": 2}]})
            mended = fresh_diagnostics()
            errors = [d.get("message") for d in mended or [] if d.get("severity") == 1]
            log_result("fatal: after the build.json is fixed the document analyzes cleanly",
                       mended is not None and not errors, f"{mended}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


UNLINKED_MAIN = """use Query.Structured;

class Main {
	function : Main(args : String[]) ~ Nil {
		table := Table->New("t", ["a"]);
		table->Query("select a from t")->ToCsv()->Print();
	}
}
"""


def check_unlinked_bundle_hint(obr, server_obe, apis_json, bin_dir):
    """A library the program needs but the build.json omits is named in the error.

    'use Query.Structured;' with query.obl missing from the libs list used to
    report "not defined in program or linked libraries" and a screenful of
    cascading errors, with no word on what to add. It now says which library
    supplies the bundle, as the command line does for an unresolved class.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-unlinked-")
    try:
        main_path = os.path.join(work, "main.obs")
        with open(main_path, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(UNLINKED_MAIN)

        def write_build(libs):
            with open(os.path.join(work, "build.json"), "w", encoding="utf-8") as fh:
                json.dump({"files": ["main.obs"], "libs": libs, "flags": ""}, fh)

        write_build(["gen_collect.obl", "net.obl", "regex.obl", "csv.obl", "xml.obl", "json.obl", "misc.obl"])
        root = path_to_uri(work)
        main_uri = root + "/main.obs"

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": root, "capabilities": {},
                "workspaceFolders": [{"uri": root, "name": "unlinked"}]}, timeout=90)
            c.notify("initialized", {})

            def fresh_diagnostics(timeout=60):
                end = time.time() + timeout
                while time.time() < end:
                    for n in c.notifications:
                        if (n.get("method") == "textDocument/publishDiagnostics"
                                and n["params"].get("uri", "").lower() == main_uri.lower()):
                            c.notifications.remove(n)
                            return n["params"].get("diagnostics", [])
                    if c.proc.poll() is not None:
                        return None
                    c.drain(0.2)
                return None

            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": main_uri, "languageId": "objeck", "version": 1, "text": UNLINKED_MAIN}})
            diags = fresh_diagnostics()
            messages = [d.get("message", "") for d in diags or [] if d.get("severity") == 1]
            log_result("unlinked: the undefined bundle is still reported",
                       any("Query.Structured" in m and "not defined" in m for m in messages),
                       f"diagnostics={diags}")
            log_result("unlinked: and the error names the library to add",
                       any("Add it with '-lib query'" in m for m in messages), f"{messages[:2]}")
            log_result("unlinked: the server is still running", c.proc.poll() is None,
                       f"exit code {c.proc.poll()}")

            # list the library: the same document analyzes cleanly
            write_build(["gen_collect.obl", "net.obl", "regex.obl", "csv.obl", "xml.obl", "json.obl", "misc.obl",
                         "query.obl"])
            c.notifications.clear()
            c.notify("workspace/didChangeWatchedFiles", {"changes": [
                {"uri": root + "/build.json", "type": 2}]})
            mended = fresh_diagnostics()
            errors = [d.get("message") for d in mended or [] if d.get("severity") == 1]
            log_result("unlinked: after the library is listed the document analyzes cleanly",
                       mended is not None and not errors, f"{errors[:2]}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_multi_root(obr, server_obe, apis_json, bin_dir):
    """Each workspace folder is configured by its own build.json (#1232).

    The server kept one root and one file list, and each folder overwrote the
    last: with two folders open, the first was analyzed against the second's
    files. A removed folder was only logged, and a watched build.json change
    reloaded whichever folder had been configured last.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-multi-")
    try:
        folders = {}
        for name in ("ws_multi_a", "ws_multi_b"):
            shutil.copytree(os.path.join(TESTS_DIR, name), os.path.join(work, name))
            folders[name] = path_to_uri(os.path.join(work, name))
        a_main = folders["ws_multi_a"] + "/main.obs"
        b_main = folders["ws_multi_b"] + "/main.obs"

        def errors(diags):
            return [d.get("message") for d in diags or [] if d.get("severity") == 1]

        def fresh_diagnostics(uri, timeout=60):
            """The next publish for uri after the notifications seen so far."""
            end = time.time() + timeout
            while time.time() < end:
                for n in c.notifications:
                    if (n.get("method") == "textDocument/publishDiagnostics"
                            and n["params"].get("uri", "").lower() == uri.lower()):
                        c.notifications.remove(n)
                        return n["params"].get("diagnostics", [])
                c.drain(0.2)
            return None

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": folders["ws_multi_a"], "capabilities": {},
                "workspaceFolders": [{"uri": folders["ws_multi_a"], "name": "a"},
                                     {"uri": folders["ws_multi_b"], "name": "b"}],
            }, timeout=90)
            c.notify("initialized", {})
            for uri in (a_main, b_main):
                with open(os.path.join(work, uri.split("/")[-2], "main.obs"), encoding="utf-8") as fh:
                    c.notify("textDocument/didOpen", {"textDocument": {
                        "uri": uri, "languageId": "objeck", "version": 1, "text": fh.read()}})
            a_diags, b_diags = fresh_diagnostics(a_main), fresh_diagnostics(b_main)
            log_result("two folders: the first resolves against its own build.json",
                       a_diags is not None and not errors(a_diags), f"{errors(a_diags)}")
            log_result("two folders: and so does the second",
                       b_diags is not None and not errors(b_diags), f"{errors(b_diags)}")

            found = {s.get("name") for s in result_of(c.request(
                "workspace/symbol", {"query": "Main"})) or []}
            log_result("workspace/symbol searches every folder",
                       {"AlphaMain", "BetaMain"} <= found, f"got: {sorted(found)}")

            # a removed folder no longer configures its documents
            c.notifications.clear()
            c.notify("workspace/didChangeWorkspaceFolders", {"event": {
                "added": [], "removed": [{"uri": folders["ws_multi_b"], "name": "b"}]}})
            b_diags = fresh_diagnostics(b_main)
            log_result("a removed folder's document is analyzed without its build.json",
                       any("BetaShape" in str(m) for m in errors(b_diags)), f"{errors(b_diags)}")
            a_diags = fresh_diagnostics(a_main)
            log_result("and the remaining folder still resolves",
                       a_diags is not None and not errors(a_diags), f"{errors(a_diags)}")

            c.notifications.clear()
            c.notify("workspace/didChangeWorkspaceFolders", {"event": {
                "added": [{"uri": folders["ws_multi_b"], "name": "b"}], "removed": []}})
            b_diags = fresh_diagnostics(b_main)
            log_result("adding it back configures it again",
                       b_diags is not None and not errors(b_diags), f"{errors(b_diags)}")

            # a changed build.json reloads its own folder, not the other
            with open(os.path.join(work, "ws_multi_a", "build.json"), "w", encoding="utf-8") as fh:
                json.dump({"files": ["main.obs"], "libs": ["gen_collect.obl"], "flags": ""}, fh)
            c.notifications.clear()
            c.notify("workspace/didChangeWatchedFiles", {"changes": [
                {"uri": folders["ws_multi_a"] + "/build.json", "type": 2}]})
            a_diags = fresh_diagnostics(a_main)
            log_result("a changed build.json reloads its folder",
                       any("AlphaShape" in str(m) for m in errors(a_diags)), f"{errors(a_diags)}")
            b_diags = fresh_diagnostics(b_main)
            log_result("and leaves the other folder as it was",
                       b_diags is not None and not errors(b_diags), f"{errors(b_diags)}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


REUSE_TYPES = """class Shape {
	New() {}

	method : public : Area() ~ Int {
		return 4;
	}
}
"""

REUSE_MAIN = """class ReuseMain {
	function : Main(args : String[]) ~ Nil {
		shape := Shape->New();
		shape->Area()->PrintLine();
	}
}
"""


def check_program_reuse(obr, server_obe, apis_json, bin_dir):
    """A program is reused only for the texts and libraries it was made from (#1236).

    An edit retires the analyzed programs, and a request for the same texts claims
    one back instead of parsing and analyzing again. Hover answers from the last
    clean texts and diagnostics from the current ones, so a wrong match shows up
    as a hover that misses a method the last clean edit added, or that answers
    from a broken file instead of the last clean one.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-reuse-")
    try:
        for name, text in (("types.obs", REUSE_TYPES), ("main.obs", REUSE_MAIN)):
            with open(os.path.join(work, name), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(text)
        with open(os.path.join(work, "build.json"), "w", encoding="utf-8") as fh:
            json.dump({"files": ["types.obs", "main.obs"], "libs": ["gen_collect.obl"],
                       "flags": ""}, fh)
        root = path_to_uri(work)
        types_uri, main_uri = root + "/types.obs", root + "/main.obs"
        texts = {types_uri: REUSE_TYPES, main_uri: REUSE_MAIN}
        versions = {types_uri: 1, main_uri: 1}

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": root, "capabilities": {},
                "workspaceFolders": [{"uri": root, "name": "reuse"}]}, timeout=90)
            c.notify("initialized", {})

            def diagnostics(uri, timeout=60):
                end = time.time() + timeout
                while time.time() < end:
                    for n in c.notifications:
                        if (n.get("method") == "textDocument/publishDiagnostics"
                                and n["params"].get("uri", "").lower() == uri.lower()):
                            c.notifications.remove(n)
                            return n["params"].get("diagnostics", [])
                    c.drain(0.2)
                return None

            def errors(uri):
                return [d.get("message") for d in diagnostics(uri) or [] if d.get("severity") == 1]

            def replace(uri, old, new):
                text = texts[uri]
                line, char = find_pos(text, old)
                texts[uri] = text.replace(old, new, 1)
                versions[uri] += 1
                c.notifications.clear()
                c.notify("textDocument/didChange", {
                    "textDocument": {"uri": uri, "version": versions[uri]},
                    "contentChanges": [{"range": {
                        "start": {"line": line, "character": char},
                        "end": {"line": line + old.count("\n"),
                                "character": len(old.split("\n")[-1]) if "\n" in old
                                else char + len(old)}}, "text": new}]})

            def hover(needle):
                resp = c.request("textDocument/hover",
                                 position_in(texts[main_uri], main_uri, needle, 1, 2), timeout=60)
                return str(markup_value((result_of(resp) or {}).get("contents")) or "")

            for uri in (types_uri, main_uri):
                c.notify("textDocument/didOpen", {"textDocument": {
                    "uri": uri, "languageId": "objeck", "version": 1, "text": texts[uri]}})
            log_result("reuse: the workspace analyzes cleanly",
                       not errors(types_uri) and not errors(main_uri))
            log_result("reuse: hover answers before any edit", "Area" in hover("Area()"))

            # a clean edit in each file: hover must see the method it added
            replace(types_uri, "\tmethod : public : Area()",
                    "\tmethod : public : Perimeter() ~ Int {\n\t\treturn 8;\n\t}\n\n"
                    "\tmethod : public : Area()")
            types_errors = errors(types_uri)
            replace(main_uri, "shape->Area()->PrintLine();",
                    "shape->Area()->PrintLine();\n\t\tshape->Perimeter()->PrintLine();")
            main_errors = errors(main_uri)
            log_result("reuse: two clean edits analyze cleanly", not types_errors and not main_errors,
                       f"{types_errors} {main_errors}")
            got = hover("Perimeter()")
            log_result("reuse: hover sees the method a clean edit added", "Perimeter" in got,
                       f"got: {got[:160]!r}")

            # break the other file: hover answers from the last clean texts of both,
            # not from the program diagnostics now analyze
            replace(types_uri, "\t\treturn 8;", "\t\treturn 8 +;")
            broken = errors(types_uri)
            log_result("reuse: the broken file reports an error", bool(broken), f"{broken}")
            got = hover("Perimeter()")
            log_result("reuse: hover answers from the last clean program, not the broken one",
                       "Perimeter" in got, f"got: {got[:160]!r}")

            # and mended, the current program is the clean one again
            replace(types_uri, "\t\treturn 8 +;", "\t\treturn 8;")
            mended = errors(types_uri)
            got = hover("Perimeter()")
            log_result("reuse: after the fix, diagnostics and hover agree again",
                       not mended and "Perimeter" in got, f"{mended} {got[:120]!r}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_other_folder_kept(obr, server_obe, apis_json, bin_dir):
    """Edits in one folder keep another folder's program (#1236, phase 2).

    A program that stopped being current was released one generation later, so
    two edits in one folder released every other folder's program, and the next
    request there parsed and analyzed it again although none of its texts had
    changed. Counted with OBJECK_LSP_TIMING=1, which reports each analysis.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-keep-")
    saved = os.environ.get("OBJECK_LSP_TIMING")
    os.environ["OBJECK_LSP_TIMING"] = "1"
    c = None
    try:
        folders = {}
        for name in ("ws_multi_a", "ws_multi_b"):
            shutil.copytree(os.path.join(TESTS_DIR, name), os.path.join(work, name))
            folders[name] = path_to_uri(os.path.join(work, name))
        a_main = folders["ws_multi_a"] + "/main.obs"
        b_main = folders["ws_multi_b"] + "/main.obs"
        texts = {}
        for name, uri in (("ws_multi_a", a_main), ("ws_multi_b", b_main)):
            with open(os.path.join(work, name, "main.obs"), encoding="utf-8") as fh:
                texts[uri] = fh.read()

        c = LspClient(obr, server_obe, apis_json, bin_dir, stderr=subprocess.PIPE)
        analyses = [0]

        def read_stderr():
            for raw in iter(c.proc.stderr.readline, b""):
                if b"[lsp-timing] analyze" in raw.replace(b"\x00", b""):
                    analyses[0] += 1
        threading.Thread(target=read_stderr, daemon=True).start()

        def fresh_diagnostics(uri, timeout=60):
            end = time.time() + timeout
            while time.time() < end:
                for n in c.notifications:
                    if (n.get("method") == "textDocument/publishDiagnostics"
                            and n["params"].get("uri", "").lower() == uri.lower()):
                        c.notifications.remove(n)
                        return n["params"].get("diagnostics", [])
                c.drain(0.2)
            return None

        c.request("initialize", {
            "processId": os.getpid(), "rootUri": folders["ws_multi_a"], "capabilities": {},
            "workspaceFolders": [{"uri": folders["ws_multi_a"], "name": "a"},
                                 {"uri": folders["ws_multi_b"], "name": "b"}],
        }, timeout=90)
        c.notify("initialized", {})
        for uri in (a_main, b_main):
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "objeck", "version": 1, "text": texts[uri]}})
        fresh_diagnostics(a_main)
        fresh_diagnostics(b_main)

        hover_b = position_in(texts[b_main], b_main, "BetaShape->New", offset=1)
        first = result_of(c.request("textDocument/hover", hover_b, timeout=60))
        c.drain(0.5)

        # three edits in the first folder, each analyzed
        for version in range(2, 5):
            texts[a_main] += f"# edit {version}\n"
            c.notify("textDocument/didChange", {
                "textDocument": {"uri": a_main, "version": version},
                "contentChanges": [{"text": texts[a_main]}]})
            fresh_diagnostics(a_main)
        c.drain(0.5)

        before = analyses[0]
        again = result_of(c.request("textDocument/hover", hover_b, timeout=60))
        c.drain(0.5)
        log_result("an edited folder leaves the other folder's program: hover there analyzes nothing",
                   analyses[0] == before, f"{analyses[0] - before} analyses")
        log_result("and answers as before", again is not None and again == first,
                   f"before {first}, after {again}")

        # the count can move: an edit in the second folder is analyzed
        c.notify("textDocument/didChange", {
            "textDocument": {"uri": b_main, "version": 2},
            "contentChanges": [{"text": texts[b_main] + "# edit\n"}]})
        b_diags = fresh_diagnostics(b_main)
        c.drain(0.5)
        log_result("an edit in that folder is analyzed",
                   analyses[0] > before and b_diags is not None
                   and not [d for d in b_diags if d.get("severity") == 1],
                   f"{analyses[0] - before} analyses, {b_diags}")
    finally:
        if c is not None:
            c.close()
        if saved is None:
            os.environ.pop("OBJECK_LSP_TIMING", None)
        else:
            os.environ["OBJECK_LSP_TIMING"] = saved
        shutil.rmtree(work, ignore_errors=True)


CACHE_PROBE_LIB = """bundle CacheProbe {
	class Probe {
		function : %s() ~ Int {
			return 1;
		}
	}
}
"""

CACHE_PROBE_MAIN = """use CacheProbe;

class CacheMain {
	function : Main(args : String[]) ~ Nil {
		Probe->One()->PrintLine();
	}
}
"""


def check_library_cache_invalidation(obr, server_obe, apis_json, bin_dir):
    """A library rebuilt while the server runs is read again (#1236, phase 1).

    The diagnostics library keeps each library's inflated bytes and reuses them
    while the file's bytes are unchanged. Rebuilding a library the workspace links
    must reach the next analysis: a stale copy would keep a method the new build
    removed, and miss the one it added.
    """
    exe = ".exe" if os.name == "nt" else ""
    obc = os.path.join(bin_dir, "obc" + exe)
    if not os.path.exists(obc):
        log_result("library cache: obc present to build the probe library", False, obc)
        return

    work = tempfile.mkdtemp(prefix="objk-lsp-libcache-")
    try:
        lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
        probe_obl = os.path.join(work, "cache_probe.obl")
        try:
            # libraries are named relative to the library directory
            probe_ref = os.path.relpath(probe_obl, lib_dir).replace("\\", "/")
        except ValueError:
            log_result("library cache: probe library reachable from the library path", False,
                       f"{work} and {lib_dir} are on different drives")
            return

        def build_probe(method):
            src = os.path.join(work, "cache_probe.obs")
            with open(src, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(CACHE_PROBE_LIB % method)
            r = subprocess.run([obc, "-src", src, "-tar", "lib", "-dest", probe_obl],
                               cwd=bin_dir, env=make_env(bin_dir), capture_output=True, text=True)
            return r.returncode == 0 and os.path.exists(probe_obl)

        ws = os.path.join(work, "ws")
        os.makedirs(ws)
        with open(os.path.join(ws, "main.obs"), "w", encoding="utf-8", newline="\n") as fh:
            fh.write(CACHE_PROBE_MAIN)
        with open(os.path.join(ws, "build.json"), "w", encoding="utf-8") as fh:
            json.dump({"files": ["main.obs"], "libs": ["gen_collect.obl", probe_ref], "flags": ""}, fh)
        log_result("library cache: probe library builds", build_probe("One"))

        root = path_to_uri(ws)
        uri = root + "/main.obs"
        text = CACHE_PROBE_MAIN
        version = 1
        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": root, "capabilities": {},
                "workspaceFolders": [{"uri": root, "name": "libcache"}]}, timeout=90)
            c.notify("initialized", {})

            def errors(timeout=60):
                end = time.time() + timeout
                while time.time() < end:
                    for n in c.notifications:
                        if (n.get("method") == "textDocument/publishDiagnostics"
                                and n["params"].get("uri", "").lower() == uri.lower()):
                            c.notifications.remove(n)
                            return [d.get("message") for d in n["params"].get("diagnostics", [])
                                    if d.get("severity") == 1]
                    c.drain(0.2)
                return None

            def edit(new_text):
                nonlocal text, version
                version += 1
                c.notifications.clear()
                c.notify("textDocument/didChange", {
                    "textDocument": {"uri": uri, "version": version},
                    "contentChanges": [{"text": new_text}]})
                text = new_text

            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
            first = errors()
            log_result("library cache: a workspace linking the probe library analyzes cleanly",
                       first == [], f"{first}")

            # a second analysis reads the unchanged library from the cache
            edit(text + "# again\n")
            again = errors()
            log_result("library cache: and again, from the cache", again == [], f"{again}")

            # rebuilt with One renamed: the next analysis must see the new library
            log_result("library cache: the probe library rebuilds with One renamed to Two",
                       build_probe("Two"))
            edit(text + "# rebuilt\n")
            stale = errors()
            log_result("library cache: a rebuilt library is read again, not served from the cache",
                       stale is not None and any("One" in str(m) for m in stale), f"{stale}")

            edit(text.replace("Probe->One()", "Probe->Two()"))
            fixed = errors()
            log_result("library cache: and the method the rebuild added resolves",
                       fixed == [], f"{fixed}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_progress_and_log(obr, server_obe, apis_json, bin_dir):
    """window/logMessage and work-done progress (#1234).

    The server sent neither: a build.json that could not be read went to a log
    file the user never sees, a multi-file analysis showed nothing in the
    editor, and a workDoneToken a client passed was ignored.
    """
    work = tempfile.mkdtemp(prefix="objk-lsp-progress-")
    try:
        good = os.path.join(work, "good")
        shutil.copytree(WS_DIR, good)
        bad = os.path.join(work, "bad")
        os.makedirs(bad)
        with open(os.path.join(bad, "build.json"), "w", encoding="utf-8") as fh:
            fh.write('{ "files": [ "main.obs" ')
        none = os.path.join(work, "none")
        os.makedirs(none)
        main_uri = path_to_uri(os.path.join(good, "main.obs"))
        with open(os.path.join(good, "main.obs"), encoding="utf-8") as fh:
            main_text = fh.read()
        folders = [{"uri": path_to_uri(d), "name": n} for n, d in (("good", good), ("bad", bad), ("none", none))]

        def progress(token):
            return [n["params"]["value"].get("kind") for n in c.notifications
                    if n.get("method") == "$/progress" and n["params"].get("token") == token]

        def wait_for(pred, seconds=30):
            end = time.time() + seconds
            while time.time() < end:
                found = pred()
                if found:
                    return found
                c.drain(0.2)
            return pred()

        def creates():
            return [r for r in c.server_requests if r.get("method") == "window/workDoneProgress/create"]

        def reply(req, error=False):
            msg = {"jsonrpc": "2.0", "id": req["id"]}
            if error:
                msg["error"] = {"code": -32603, "message": "declined by the test"}
            else:
                msg["result"] = None
            c._write(msg)

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {"processId": os.getpid(), "rootUri": folders[0]["uri"],
                                     "capabilities": {"window": {"workDoneProgress": True}},
                                     "workspaceFolders": folders}, timeout=90)
            logs = [(n["params"].get("type"), n["params"].get("message", "")) for n in c.notifications
                    if n.get("method") == "window/logMessage"]
            log_result("logMessage reports a folder's build.json",
                       any(t == 3 and "'good'" in m and "3 file" in m for t, m in logs), f"{logs}")
            log_result("logMessage reports a build.json that can't be parsed as an error",
                       any(t == 1 and "'bad'" in m and "build.json" in m for t, m in logs), f"{logs}")
            log_result("logMessage says a folder has no build.json",
                       any(t == 3 and "'none'" in m and "no build.json" in m for t, m in logs), f"{logs}")

            c.notify("initialized", {})
            first = wait_for(creates)
            log_result("a client that shows progress is asked for a token after 'initialized'",
                       len(first) == 1, f"{c.server_requests}")
            if first:
                token = first[0]["params"]["token"]
                reply(first[0])
                time.sleep(0.3)
                c.notify("textDocument/didOpen", {"textDocument": {
                    "uri": main_uri, "languageId": "objeck", "version": 1, "text": main_text}})
                c.diagnostics_for(main_uri, timeout=90)
                kinds = wait_for(lambda: progress(token) if "end" in progress(token) else None)
                log_result("a workspace analysis reports begin and end on that token",
                           kinds == ["begin", "end"], f"got {kinds}")
                title = next((n["params"]["value"].get("title") for n in c.notifications
                              if n.get("method") == "$/progress" and n["params"].get("token") == token
                              and n["params"]["value"].get("kind") == "begin"), "")
                log_result("and names the folder", "good" in str(title), f"title {title!r}")

                second = wait_for(lambda: creates()[1:] or None)
                log_result("a used token is replaced at once", bool(second), f"{c.server_requests}")
                if second:
                    # a rejected request reaches the client's log, not just a file
                    c.notifications.clear()
                    reply(second[0], error=True)
                    warned = wait_for(lambda: [n for n in c.notifications if n.get("method") == "window/logMessage"
                                               and n["params"].get("type") == 2])
                    log_result("a server request the client rejects is logged as a warning",
                               bool(warned), f"{c.notifications}")

            # a token the client passes with a request
            c.notifications.clear()
            resp = c.request("textDocument/references", dict(
                position_in(main_text, main_uri, "Main", 1, 0),
                context={"includeDeclaration": True}, workDoneToken="client-token"))
            c.drain(0.5)
            log_result("a request's workDoneToken gets begin and end",
                       resp is not None and progress("client-token") == ["begin", "end"],
                       f"got {progress('client-token')}")
        finally:
            c.close()

        # a client that doesn't show progress is never asked
        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {"processId": os.getpid(), "rootUri": folders[0]["uri"],
                                     "capabilities": {}, "workspaceFolders": folders[:1]}, timeout=90)
            c.notify("initialized", {})
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": main_uri, "languageId": "objeck", "version": 1, "text": main_text}})
            c.diagnostics_for(main_uri, timeout=90)
            c.drain(0.5)
            log_result("a client without window.workDoneProgress gets no tokens or progress",
                       not creates() and not any(n.get("method") == "$/progress" for n in c.notifications),
                       f"{c.server_requests}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_pull_diagnostics(obr, server_obe, apis_json, bin_dir):
    """textDocument/diagnostic, for a client that pulls (#1231)."""
    broken = ("class PullCheck {\n  function : Main(args : String[]) ~ Nil {\n"
              "    x := Undefined->New();\n  }\n}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_pull.obs"))

    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        resp = c.request("initialize", {"processId": os.getpid(), "rootUri": None, "capabilities": {
            "textDocument": {"diagnostic": {"dynamicRegistration": False}},
            "workspace": {"diagnostics": {"refreshSupport": True}}}}, timeout=90)
        provider = ((result_of(resp) or {}).get("capabilities") or {}).get("diagnosticProvider")
        log_result("a pull client is offered diagnosticProvider",
                   isinstance(provider, dict) and provider.get("interFileDependencies") is True
                   and provider.get("workspaceDiagnostics") is False, f"got: {provider}")
        c.notify("initialized", {})

        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": broken}})
        c.drain(1.5)
        log_result("nothing is pushed to a pull client",
                   not [n for n in c.notifications if n.get("method") == "textDocument/publishDiagnostics"])

        first = result_of(c.request("textDocument/diagnostic", {"textDocument": {"uri": uri}})) or {}
        log_result("a pull answers a full report with the document's diagnostics",
                   first.get("kind") == "full" and bool(first.get("resultId"))
                   and any("Undefined" in str(d.get("message")) for d in first.get("items", [])),
                   f"got: {json.dumps(first)[:200]}")
        again = result_of(c.request("textDocument/diagnostic", {
            "textDocument": {"uri": uri}, "previousResultId": first.get("resultId")})) or {}
        log_result("and 'unchanged' when nothing has changed",
                   again == {"kind": "unchanged", "resultId": first.get("resultId")}, f"got: {again}")

        fixed = broken.replace("x := Undefined->New();", "x := 1;" + chr(10) + "    x->PrintLine();")
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2},
                                            "contentChanges": [{"text": fixed}]})
        after = result_of(c.request("textDocument/diagnostic", {
            "textDocument": {"uri": uri}, "previousResultId": first.get("resultId")})) or {}
        log_result("after an edit, a new report for the new text",
                   after.get("kind") == "full" and after.get("items") == []
                   and after.get("resultId") not in (None, first.get("resultId")), f"got: {after}")

        # results elsewhere may have changed: the client is asked to pull again
        c.notify("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": path_to_uri(TESTS_DIR) + "/build.json", "type": 2}]})
        c.drain(1.5)
        log_result("a configuration change asks the client to pull again",
                   any(r.get("method") == "workspace/diagnostic/refresh" and "params" not in r
                       for r in c.server_requests), f"{c.server_requests}")
        c.notify("textDocument/didClose", {"textDocument": {"uri": uri}})
        c.drain(0.5)
        pushed = [n for n in c.notifications if n.get("method") == "textDocument/publishDiagnostics"]
        log_result("and closing a document pushes nothing either", not pushed, f"{pushed}")
    finally:
        c.close()


class FakeOllama:
    """A local stand-in for Ollama's /api/generate: no network, no keys.

    mode 'ok' answers 'reply'; 'error' answers HTTP 500; 'hang' never answers
    (until stop). 'requests' holds the JSON bodies it was sent."""

    def __init__(self):
        import http.server
        outer = self
        self.mode = "ok"
        self.reply = ""
        self.requests = []
        self.release = threading.Event()

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_POST(self):
                length = int(self.headers.get("Content-Length") or 0)
                body = self.rfile.read(length)
                try:
                    outer.requests.append(json.loads(body))
                except ValueError:
                    outer.requests.append(None)
                if outer.mode == "hang":
                    outer.release.wait(60)
                    return
                if outer.mode == "error":
                    data = b'{"error":"model exploded"}'
                    self.send_response(500)
                else:
                    data = json.dumps({"model": "fake", "response": outer.reply,
                                       "done": True}).encode()
                    self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.server.daemon_threads = True
        self.port = self.server.server_address[1]
        self.url = f"http://127.0.0.1:{self.port}"
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def stop(self):
        self.release.set()
        self.server.shutdown()
        self.server.server_close()


def check_inline_completion(obr, server_obe, apis_json, bin_dir):
    """textDocument/inlineCompletion (LSP 3.18): off by default, local first, and
    never an error. Driven against a fake Ollama on loopback."""
    text = ("class Demo {\n  function : Main(args : String[]) ~ Nil {\n"
            "    total := 0;\n    \n  }\n}\n")
    uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_inline.obs"))
    where = {"textDocument": {"uri": uri}, "position": {"line": 3, "character": 4},
             "context": {"triggerKind": 2}}
    fake = FakeOllama()

    def session(options, env=None, stderr=subprocess.DEVNULL):
        saved = {}
        for k, v in (env or {}).items():
            saved[k] = os.environ.get(k)
            os.environ[k] = v
        try:
            c = LspClient(obr, server_obe, apis_json, bin_dir, stderr=stderr)
        finally:
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v
        init = {"processId": os.getpid(), "rootUri": None, "capabilities": {}}
        if options is not None:
            init["initializationOptions"] = {"inlineCompletion": options}
        resp = c.request("initialize", init, timeout=90)
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        return c, resp

    def items_of(resp):
        result = result_of(resp)
        return result.get("items") if isinstance(result, dict) else None

    try:
        # --- off by default: nothing is asked of anyone ------------------------
        c, init = session(None)
        try:
            caps = (result_of(init) or {}).get("capabilities") or {}
            log_result("inlineCompletionProvider is advertised", caps.get("inlineCompletionProvider") is True,
                       f"got: {caps.get('inlineCompletionProvider')}")
            resp = c.request("textDocument/inlineCompletion", where)
            log_result("provider none (the default) answers an empty list, not an error",
                       items_of(resp) == [], f"got: {resp}")
            log_result("and sends nothing anywhere", fake.requests == [])

            # a configuration change turns it on, and back off
            fake.reply = "total += 1;"
            c.notify("workspace/didChangeConfiguration", {"settings": {"objeck": {"inlineCompletion": {
                "provider": "ollama", "ollamaHost": fake.url, "model": "tiny-model"}}}})
            resp = c.request("textDocument/inlineCompletion", where)
            got = items_of(resp) or []
            log_result("didChangeConfiguration enables ollama", len(got) == 1
                       and got[0].get("insertText", "").strip() == "total += 1;", f"got: {resp}")
            c.notify("workspace/didChangeConfiguration", {"settings": {"inlineCompletion": {"provider": "none"}}})
            before = len(fake.requests)
            resp = c.request("textDocument/inlineCompletion", where)
            log_result("and a later change turns it off again",
                       items_of(resp) == [] and len(fake.requests) == before, f"got: {resp}")
        finally:
            c.close()

        # --- ollama against the fake -------------------------------------------
        fake.requests.clear()
        fake.reply = "```objeck\n    total += 1;\n    total += 2;\n\n    other();\n```"
        c, init = session({"provider": "ollama", "ollamaHost": fake.url + "/", "model": "tiny-model"})
        try:
            resp = c.request("textDocument/inlineCompletion", where)
            got = items_of(resp) or []
            item = got[0] if got else {}
            rng = item.get("range") or {}
            log_result("ollama: one item, the fake's text trimmed to the first statement",
                       len(got) == 1 and item.get("insertText", "").strip() == "total += 1;",
                       f"got: {resp}")
            log_result("the range is the cursor position",
                       rng.get("start") == {"line": 3, "character": 4} and rng.get("end") == {"line": 3, "character": 4},
                       f"got: {rng}")
            sent = fake.requests[0] if fake.requests else {}
            prompt = sent.get("prompt", "")
            log_result("the request names the model and carries the text around the cursor",
                       sent.get("model") == "tiny-model" and "total := 0;" in prompt
                       and "<CURSOR>" in prompt and prompt.rstrip().endswith("}") and sent.get("stream") is False,
                       f"got: {json.dumps(sent)[:300]}")

            # a block comes back whole, and no more than the first one
            fake.reply = "if(total = 0) {\n      total := 5;\n    };\n    next();"
            got = items_of(c.request("textDocument/inlineCompletion", where)) or []
            log_result("a block is kept to its closing line",
                       len(got) == 1 and got[0].get("insertText", "").count("\n") == 2
                       and "next" not in got[0].get("insertText", ""), f"got: {got}")

            # nothing to say is an empty list too
            fake.reply = "   \n\n"
            log_result("a blank reply is an empty list", items_of(c.request("textDocument/inlineCompletion", where)) == [])

            # a 500 is an empty list, not an error
            fake.mode = "error"
            resp = c.request("textDocument/inlineCompletion", where)
            log_result("an HTTP 500 answers an empty list, not an error", items_of(resp) == [], f"got: {resp}")
            fake.mode = "ok"
            log_result("the server still answers afterward",
                       c.request("textDocument/hover", position_in(text, uri, "total", 1), timeout=10) is not None)
        finally:
            c.close()

        # --- a hung provider times out ----------------------------------------
        fake.mode = "hang"
        fake.requests.clear()
        c, init = session({"provider": "ollama", "ollamaHost": fake.url, "timeoutMs": 600})
        try:
            start = time.time()
            resp = c.request("textDocument/inlineCompletion", where, timeout=15)
            took = time.time() - start
            log_result("a hung provider times out to an empty list", items_of(resp) == [] and took < 5,
                       f"took {took:.1f}s, got: {resp}")
            start = time.time()
            resp = c.request("textDocument/inlineCompletion", where, timeout=15)
            log_result("and a request while it is still stuck is answered at once, empty",
                       items_of(resp) == [] and time.time() - start < 1.0 and len(fake.requests) == 1,
                       f"got: {resp}, {len(fake.requests)} requests")
            log_result("other requests are not held up", c.request("textDocument/documentSymbol",
                       {"textDocument": {"uri": uri}}, timeout=10) is not None)
        finally:
            c.close()

        # --- cancellation ------------------------------------------------------
        fake.requests.clear()
        c, init = session({"provider": "ollama", "ollamaHost": fake.url, "timeoutMs": 20000})
        try:
            c.rid += 1
            rid = c.rid
            c._write({"jsonrpc": "2.0", "id": rid, "method": "textDocument/inlineCompletion", "params": where})
            time.sleep(0.5)
            c.notify("$/cancelRequest", {"id": rid})
            start = time.time()
            resp = c.response_to(rid, timeout=10)
            log_result("$/cancelRequest ends the wait with RequestCancelled",
                       resp is not None and (resp.get("error") or {}).get("code") == -32800
                       and time.time() - start < 5, f"got: {resp}")
        finally:
            c.close()

        # --- cloud providers: no key, no request; and no key under insecure TLS ---
        # stderr is kept: with no answer, only it and the exit code say what happened
        errors = tempfile.TemporaryFile()
        c, init = session({"provider": "anthropic"},
                          env={"ANTHROPIC_API_KEY": "sk-test-not-real",
                               "OBJECK_TLS_INSECURE_SKIP_VERIFY": "1"}, stderr=errors)
        try:
            start = time.time()
            resp = c.request("textDocument/inlineCompletion", where, timeout=30)
            took = time.time() - start
            detail = f"got: {resp}"
            if items_of(resp) != []:
                errors.seek(0)
                said = errors.read().decode("utf-8", "replace")[-2000:]
                detail += f", after {took:.1f}s, server exit code {c.proc.poll()}, stderr: {said!r}"
            log_result("a cloud provider refuses its key while certificate checking is off",
                       items_of(resp) == [], detail)
        finally:
            c.close()
            errors.close()

        c, init = session({"provider": "no-such-provider"})
        try:
            resp = c.request("textDocument/inlineCompletion", where)
            log_result("an unknown provider is none", items_of(resp) == [], f"got: {resp}")
        finally:
            c.close()
    finally:
        fake.stop()


def check_jsonrpc_conformance(obr, server_obe, apis_json, bin_dir):
    """The base protocol, not the language features (#1215)."""
    init_params = {"processId": os.getpid(), "rootUri": None, "capabilities": {}}

    # --- before initialize, and the framing --------------------------------
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        early = c.request("workspace/symbol", {"query": "x"}, timeout=20)
        log_result("a request before initialize gets ServerNotInitialized",
                   (early or {}).get("error", {}).get("code") == -32002, f"got: {early}")

        # Content-Type is a legal header, and some clients send it first
        body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": "initialize",
                           "params": init_params}).encode()
        c.send_raw(body, [b"Content-Type: application/vscode-jsonrpc; charset=utf-8"])
        init = c.response_to(1, timeout=60)
        log_result("a Content-Type header before Content-Length is accepted",
                   bool((init or {}).get("result", {}).get("capabilities")), f"got: {init}")

        # no dynamicRegistration in these capabilities: nothing may be registered
        c.notify("initialized", {})
        c.drain(1.5)
        log_result("no registerCapability for a client that cannot take one",
                   not c.server_requests, f"got: {c.server_requests}")

        # ids are 'integer | string' and come back unchanged
        c.send_raw(json.dumps({"jsonrpc": "2.0", "id": "abc-7", "method": "workspace/symbol",
                               "params": {"query": "x"}}).encode())
        sid = c.response_to("abc-7", timeout=20)
        log_result("a string request id is echoed back unchanged", sid is not None,
                   "no response carrying id 'abc-7'")

        unknown = c.request("textDocument/noSuchMethod", {"textDocument": {"uri": "file:///x.obs"}})
        log_result("an unknown request gets MethodNotFound",
                   (unknown or {}).get("error", {}).get("code") == -32601, f"got: {unknown}")

        c.send_raw(b"{not json")
        bad = c.response_to(None, timeout=20)
        log_result("a body that is not JSON gets ParseError",
                   (bad or {}).get("error", {}).get("code") == -32700, f"got: {bad}")
        alive = c.request("workspace/symbol", {"query": "x"})
        log_result("and the session carries on", alive is not None and "result" in alive)

        # --- shutdown: only exit is valid afterwards --------------------------
        down = c.request("shutdown")
        log_result("shutdown answers null", down is not None and down.get("result") is None,
                   f"got: {down}")
        after = c.request("workspace/symbol", {"query": "x"})
        log_result("a request after shutdown gets InvalidRequest",
                   (after or {}).get("error", {}).get("code") == -32600, f"got: {after}")
    finally:
        try:
            c.notify("exit")
            c.sock.close()
        except OSError:
            pass
        c.proc.kill()

    # --- dynamic registration waits for 'initialized' -------------------------
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        c.request("initialize", dict(init_params, capabilities={"workspace": {
            "didChangeWatchedFiles": {"dynamicRegistration": True}}}), timeout=90)
        c.drain(1.5)
        log_result("registerCapability is not sent before 'initialized'",
                   not c.server_requests, f"got: {c.server_requests}")
        c.notify("initialized", {})
        c.drain(1.5)
        regs = [r for r in c.server_requests if r.get("method") == "client/registerCapability"]
        log_result("and is sent after it, to a client that supports it", len(regs) == 1,
                   f"got: {c.server_requests}")
        if regs:
            # the client's reply is a response, not a request to be answered
            c._write({"jsonrpc": "2.0", "id": regs[0]["id"], "result": None})
            c.drain(1.0)
            alive = c.request("workspace/symbol", {"query": "x"})
            log_result("the client's reply to it is not treated as a request",
                       alive is not None and "result" in alive, f"got: {alive}")
    finally:
        c.close()

    # --- exit codes, over stdio (the process is the client's to end) ---------
    for label, shutdown_first, expected in (("after shutdown", True, 0),
                                            ("without shutdown", False, 1)):
        rc = stdio_exit_code(obr, server_obe, apis_json, bin_dir, shutdown_first)
        log_result(f"exit {label} ends the process with {expected}", rc == expected,
                   f"exit code {rc}")

    # --- a standard input that cannot be read is logged; one that ends is not --
    for label, refused in (("cannot be read is logged", True), ("has ended is not", False)):
        logged = stdio_input_logged(obr, server_obe, apis_json, bin_dir, refused)
        log_result(f"a standard input that {label}", logged == refused, f"logged: {logged}")

    if os.name == "nt":
        check_pipe_transport(obr, server_obe, apis_json, bin_dir)


def frame(obj):
    body = json.dumps(obj).encode("utf-8")
    return b"Content-Length: " + str(len(body)).encode() + b"\r\n\r\n", body


def stdio_exit_code(obr, server_obe, apis_json, bin_dir, shutdown_first):
    env = make_env(bin_dir)
    env["OBJECK_STDIO"] = "binary"
    proc = subprocess.Popen([obr, server_obe, apis_json, "stdio"], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                            cwd=bin_dir, env=env)
    try:
        msgs = [{"jsonrpc": "2.0", "id": 1, "method": "initialize",
                 "params": {"processId": os.getpid(), "rootUri": None, "capabilities": {}}},
                {"jsonrpc": "2.0", "method": "initialized", "params": {}}]
        if shutdown_first:
            msgs.append({"jsonrpc": "2.0", "id": 2, "method": "shutdown"})
        msgs.append({"jsonrpc": "2.0", "method": "exit"})
        for m in msgs:
            head, body = frame(m)
            proc.stdin.write(head + body)
        proc.stdin.flush()
        threading.Thread(target=proc.stdout.read, daemon=True).start()
        return proc.wait(timeout=90)
    except (subprocess.TimeoutExpired, OSError) as e:
        proc.kill()
        return f"no exit ({type(e).__name__})"


def stdio_input_logged(obr, server_obe, apis_json, bin_dir, refused):
    """Whether a server whose standard input is empty, or refuses every read, logs that it failed."""
    env = make_env(bin_dir)
    env["OBJECK_STDIO"] = "binary"
    with tempfile.TemporaryDirectory() as tmp:
        # where the logger writes: TEMP on Windows, the system's directory elsewhere
        env["TEMP"] = env["TMP"] = tmp
        pattern = os.path.join(tmp if os.name == "nt" else "/tmp", "objk-err-*.log")
        before = set(glob.glob(pattern))
        path = os.path.join(tmp, "stdin")
        open(path, "wb").close()
        with open(path, "ab" if refused else "rb") as stdin:
            try:
                subprocess.run([obr, server_obe, apis_json, "stdio"], stdin=stdin, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, cwd=bin_dir, env=env, timeout=90)
            except subprocess.TimeoutExpired:
                return "no exit"
        for name in set(glob.glob(pattern)) - before:
            with open(name, encoding="utf-8", errors="replace") as f:
                if "The input could not be read" in f.read():
                    return True
        return False


class StdioClient(LspClient):
    """The same client over the server's stdin/stdout, as editors start it."""

    def __init__(self, obr, server_obe, apis_json, bin_dir, transport="stdio"):
        env = make_env(bin_dir)
        env["OBJECK_STDIO"] = "binary"
        self.proc = subprocess.Popen([obr, server_obe, apis_json, transport],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, cwd=bin_dir, env=env)
        self.q = queue.Queue()
        self.notifications = []
        self.server_requests = []
        self.rid = 0
        self.lock = threading.Lock()
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        out = self.proc.stdout
        while True:
            length = None
            while True:
                line = out.readline()
                if not line:
                    return
                line = line.strip()
                if not line:
                    break
                if line.lower().startswith(b"content-length:"):
                    length = int(line.split(b":", 1)[1])
            if length is None:
                continue
            body = out.read(length)
            if len(body) < length:
                return
            try:
                self.q.put(json.loads(body))
            except json.JSONDecodeError:
                pass

    def _write(self, msg):
        head, body = frame(msg)
        with self.lock:
            try:
                self.proc.stdin.write(head + body)
                self.proc.stdin.flush()
            except OSError:
                pass

    def close(self):
        """shutdown, then exit; the exit code (0 means a clean shutdown)."""
        try:
            self.request("shutdown", timeout=10)
            self.notify("exit")
            return self.proc.wait(timeout=30)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            return "no exit"


def check_stdio_sessions(obr, server_obe, apis_json, bin_dir):
    """A whole session over stdio, two servers side by side (#1233).

    The VS Code client now starts one server per window over stdio, where it
    used to share a fixed named pipe between windows. Every other shipped
    client already used stdio, and this harness drove it only as far as
    initialize and exit.
    """
    probe_obs = os.path.join(TESTS_DIR, "lsp_probe.obs")
    with open(probe_obs, encoding="utf-8") as fh:
        probe_text = fh.read()
    probe_uri = path_to_uri(probe_obs)
    other_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_stdio_other.obs"))
    other_text = "class StdioOther {\n  function : Main(args : String[]) ~ Nil {\n  }\n}\n"

    # the second as vscode-languageclient starts a stdio server, with '--stdio'
    first = StdioClient(obr, server_obe, apis_json, bin_dir)
    second = StdioClient(obr, server_obe, apis_json, bin_dir, "--stdio")
    try:
        for name, c in (("stdio", first), ("--stdio", second)):
            resp = c.request("initialize", {"processId": os.getpid(), "rootUri": None,
                                            "capabilities": {}}, timeout=90)
            log_result(f"{name}: initialize answers",
                       bool((result_of(resp) or {}).get("capabilities")), f"got: {resp!r}"[:160])
            c.notify("initialized", {})

        first.notify("textDocument/didOpen", {"textDocument": {
            "uri": probe_uri, "languageId": "objeck", "version": 1, "text": probe_text}})
        second.notify("textDocument/didOpen", {"textDocument": {
            "uri": other_uri, "languageId": "objeck", "version": 1, "text": other_text}})
        diags = first.diagnostics_for(probe_uri, timeout=90)
        log_result("stdio: diagnostics are published", diags is not None and not diags,
                   f"got: {diags!r}"[:160])
        log_result("stdio: hover answers", non_empty(first.request(
            "textDocument/hover", position_in(probe_text, probe_uri, "circle := Circle", 1, 1))))

        # each window's server sees only its own documents
        mine = {s.get("name") for s in result_of(first.request(
            "workspace/symbol", {"query": "Stdio"})) or []}
        theirs = {s.get("name") for s in result_of(second.request(
            "workspace/symbol", {"query": "Stdio"})) or []}
        log_result("two stdio servers keep their documents apart",
                   "StdioOther" not in mine and "StdioOther" in theirs,
                   f"first saw {sorted(mine)}, second saw {sorted(theirs)}")

        # non-ASCII text out and back: formatting returns the whole document
        literal = '"héllo \U0001F600"'
        text = ("class StdioText {\n  function : Main(args : String[]) ~ Nil {\n"
                "    x := " + literal + ";\n    x->PrintLine();\n  }\n}\n")
        uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_stdio_text.obs"))
        second.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        second.diagnostics_for(uri, timeout=60)
        edits = result_of(second.request("textDocument/formatting", {
            "textDocument": {"uri": uri}, "options": {"tabSize": 2, "insertSpaces": True}})) or []
        log_result("stdio: non-ASCII text survives the round trip",
                   any(literal in str(e.get("newText", "")) for e in edits),
                   f"got: {json.dumps(edits)[:160]}")
        log_result("stdio: and the stream stays framed after it", second.request(
            "textDocument/foldingRange", {"textDocument": {"uri": uri}}) is not None)
    finally:
        codes = (first.close(), second.close())
    log_result("both stdio servers shut down cleanly", codes == (0, 0), f"exit codes {codes}")


def check_pipe_transport(obr, server_obe, apis_json, bin_dir):
    """VS Code's transport on Windows: a message-mode named pipe.

    vscode-jsonrpc writes the header and the body separately, and a 56 KB
    document is far over the VM's 8 KB pipe read. The server read the pipe as
    if each read were one whole message, so the first lost every body and the
    second lost the document (#1215).
    """
    pipe_name = r"\\.\pipe\objk-pipe"
    proc = subprocess.Popen([obr, server_obe, apis_json, "pipe"], stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, cwd=bin_dir, env=make_env(bin_dir))
    f = None
    try:
        end = time.time() + 60
        while time.time() < end and f is None:
            try:
                f = open(pipe_name, "r+b", buffering=0)
            except OSError:
                time.sleep(0.5)
        if f is None:
            log_result("named pipe: server listens", False, pipe_name)
            return

        pending = [b""]

        def read_until(pred, timeout):
            # a synchronous pipe handle cannot read and write at once, so reads
            # happen only here, one at a time
            stop = time.time() + timeout
            while time.time() < stop:
                while b"\r\n\r\n" in pending[0]:
                    head, rest = pending[0].split(b"\r\n\r\n", 1)
                    n = int(head.split(b"Content-Length: ")[1].split(b"\r\n")[0])
                    if len(rest) < n:
                        break
                    pending[0] = rest[n:]
                    msg = json.loads(rest[:n])
                    if pred(msg):
                        return msg
                got = [None]
                t = threading.Thread(target=lambda: got.__setitem__(0, f.read(65536)), daemon=True)
                t.start()
                t.join(max(0.1, stop - time.time()))
                if t.is_alive() or not got[0]:
                    return None
                pending[0] += got[0]
            return None

        def send(obj):
            head, body = frame(obj)
            f.write(head)       # two writes, as vscode-jsonrpc does
            f.write(body)

        send({"jsonrpc": "2.0", "id": 1, "method": "initialize",
              "params": {"processId": os.getpid(), "rootUri": None, "capabilities": {}}})
        log_result("named pipe: initialize with header and body written separately",
                   read_until(lambda m: m.get("id") == 1, 60) is not None)
        send({"jsonrpc": "2.0", "method": "initialized", "params": {}})

        path = os.path.join(REPO_ROOT, "core", "compiler", "lib_src", "json.obs")
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        uri = path_to_uri(path)
        send({"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}}})
        diag = read_until(lambda m: m.get("method") == "textDocument/publishDiagnostics", 60)
        log_result("named pipe: a document larger than one pipe read arrives whole",
                   diag is not None, f"{len(text)} characters")
    finally:
        if f is not None:
            try:
                f.close()
            except OSError:
                pass
        proc.kill()


class RawConn:
    """A bare TCP connection to a running server: the bytes go out exactly as
    given, so a frame can be as wrong as a test needs."""

    def __init__(self, port, host="127.0.0.1", timeout=5):
        self.sock = socket.create_connection((host, port), timeout)
        self.sock.settimeout(1.0)
        self.buf = b""

    def send(self, data):
        try:
            self.sock.sendall(data)
        except OSError:
            pass

    def send_msg(self, obj):
        head, body = frame(obj)
        self.send(head + body)

    def read_msg(self, timeout=15):
        """One framed message, or None on timeout or close."""
        end = time.time() + timeout
        while time.time() < end:
            if b"\r\n\r\n" in self.buf:
                head, rest = self.buf.split(b"\r\n\r\n", 1)
                n = int(head.split(b"Content-Length: ")[1].split(b"\r\n")[0])
                if len(rest) >= n:
                    self.buf = rest[n:]
                    return json.loads(rest[:n])
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                return None
            if not chunk:
                return None
            self.buf += chunk
        return None

    def ends(self, timeout=15):
        """(closed, received): did the server close this connection, and did it
        send anything first."""
        end = time.time() + timeout
        got = self.buf
        while time.time() < end:
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                continue
            except OSError:
                return True, got
            if not chunk:
                return True, got
            got += chunk
        return False, got

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def server_alive(c, label):
    """The server still answers on its first connection. A request before
    'initialize' is answered ServerNotInitialized, which is all this needs; a
    server that halted answers nothing."""
    if c.proc.poll() is not None:
        log_result(label, False, f"the server process exited ({c.proc.returncode})")
        return False
    resp = c.request("workspace/symbol", {"query": "x"}, timeout=15)
    log_result(label, resp is not None, "no answer: the server is gone")
    return resp is not None


def check_framing(obr, server_obe, apis_json, bin_dir):
    """Content-Length comes from the peer. A bad one must end THAT connection,
    not halt the VM (which takes every connection and the editor's features)."""
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        bad = [("negative", b"-5"), ("not a number", b"abc"), ("a fraction", b"2.5"),
               ("empty", b""), ("beyond any allocation", b"99999999999999"),
               ("one over the 64 MB cap", b"67108865")]
        for name, value in bad:
            raw = RawConn(c.port)
            raw.send(b"Content-Length: " + value + b"\r\n\r\n")
            closed, _ = raw.ends(timeout=15)
            log_result(f"a Content-Length that is {name} ends that connection", closed,
                       "the connection stayed open")
            raw.close()
            if not server_alive(c, f"and the server carries on after a Content-Length that is {name}"):
                # carry on with a fresh server so every case is judged alone
                c.close()
                c = LspClient(obr, server_obe, apis_json, bin_dir)

        # a body cut short is a closed stream, not a message
        raw = RawConn(c.port)
        raw.send(b"Content-Length: 100\r\n\r\n" + b'{"jsonrpc": "2.0", ')
        raw.sock.shutdown(socket.SHUT_WR)
        closed, received = raw.ends(timeout=15)
        log_result("a body that ends early closes the connection without an answer",
                   closed and not received, f"closed={closed} received={received[:80]!r}")
        raw.close()
        if not server_alive(c, "and the server carries on after a truncated body"):
            c.close()
            c = LspClient(obr, server_obe, apis_json, bin_dir)

        # the largest legal frame still works: 1 MB of padding in a valid request
        raw = RawConn(c.port)
        raw.send_msg({"jsonrpc": "2.0", "id": 5, "method": "workspace/symbol",
                      "params": {"query": "x" * (1 << 20)}})
        answer = raw.read_msg(timeout=30)
        log_result("a large well-formed message is still read whole",
                   (answer or {}).get("id") == 5, f"got: {str(answer)[:100]}")
        raw.close()
    finally:
        c.close()


# every request the server answers with a field it reads unchecked
REQUESTS_NEEDING_PARAMS = [
    "textDocument/completion", "textDocument/hover", "textDocument/definition",
    "textDocument/declaration", "textDocument/references", "textDocument/typeDefinition",
    "textDocument/implementation", "textDocument/signatureHelp",
    "textDocument/prepareRename", "textDocument/documentHighlight",
    "textDocument/prepareCallHierarchy", "textDocument/prepareTypeHierarchy",
    "textDocument/rename", "callHierarchy/incomingCalls", "callHierarchy/outgoingCalls",
    "typeHierarchy/supertypes", "typeHierarchy/subtypes", "textDocument/formatting",
    "textDocument/rangeFormatting", "textDocument/codeAction", "textDocument/inlayHint",
    "textDocument/semanticTokens/range", "textDocument/selectionRange",
    "textDocument/semanticTokens/full", "textDocument/semanticTokens/full/delta",
    "textDocument/foldingRange", "textDocument/documentSymbol",
    "textDocument/documentLink", "textDocument/codeLens", "workspace/symbol",
    "textDocument/inlineValue", "textDocument/linkedEditingRange",
    "textDocument/onTypeFormatting", "workspace/willRenameFiles",
]

NOTIFICATIONS_NEEDING_PARAMS = [
    "textDocument/didOpen", "textDocument/didChange", "textDocument/didSave",
    "textDocument/didClose", "workspace/didChangeWatchedFiles",
    "workspace/didChangeWorkspaceFolders", "$/cancelRequest",
]


def check_invalid_params(obr, server_obe, apis_json, bin_dir):
    """A request without the fields a handler reads is answered InvalidParams.
    Objeck cannot catch a nil dereference, so before this the handler halted the
    VM and the editor lost every language feature until it restarted the server."""
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        init = c.request("initialize", {"processId": os.getpid(), "rootUri": None,
                                        "capabilities": {}}, timeout=90)
        if not (init or {}).get("result"):
            log_result("initialize before the params checks", False, f"got: {init}")
            return
        c.notify("initialized", {})

        # 1. no usable params at all, for every request that reads some
        refused = []
        for method in REQUESTS_NEEDING_PARAMS:
            if c.proc.poll() is not None:
                refused.append(f"{method}: the server process died")
                break
            resp = c.request(method, {}, timeout=20)
            code = ((resp or {}).get("error") or {}).get("code")
            if code != -32602:
                refused.append(f"{method}: {resp}")
                if resp is None:
                    break
        log_result(f"all {len(REQUESTS_NEEDING_PARAMS)} requests answer InvalidParams when their fields are missing",
                   not refused, "; ".join(refused[:3]))
        if not server_alive(c, "the server is alive after empty params to every request"):
            return

        # 2. the error names the field, which is what makes it fixable
        resp = c.request("textDocument/hover", {"textDocument": {"uri": "file:///x.obs"}})
        err = (resp or {}).get("error") or {}
        log_result("the error names the missing field",
                   err.get("code") == -32602 and "position/line" in err.get("message", ""),
                   f"got: {resp}")

        # 3. no 'params' member at all, and a params that is not an object
        c.send_raw(json.dumps({"jsonrpc": "2.0", "id": "np", "method": "textDocument/hover"}).encode())
        resp = c.response_to("np", timeout=20)
        log_result("a request with no params member is refused, not dereferenced",
                   ((resp or {}).get("error") or {}).get("code") == -32602, f"got: {resp}")
        c.send_raw(json.dumps({"jsonrpc": "2.0", "id": "ar", "method": "textDocument/hover",
                               "params": [1, 2]}).encode())
        resp = c.response_to("ar", timeout=20)
        log_result("and so is one whose params is an array",
                   ((resp or {}).get("error") or {}).get("code") == -32602, f"got: {resp}")

        # 4. a field of the wrong kind
        uri = "file:///x.obs"
        mistyped = [
            ("textDocument/hover", {"textDocument": {"uri": uri}, "position": "here"}),
            ("textDocument/hover", {"textDocument": {"uri": uri}, "position": {"line": "1", "character": 2}}),
            ("textDocument/hover", {"textDocument": uri, "position": {"line": 1, "character": 2}}),
            ("textDocument/completion", {"textDocument": {"uri": 7}, "position": {"line": 1, "character": 2}}),
            ("textDocument/formatting", {"textDocument": {"uri": uri}, "options": {"tabSize": 4, "insertSpaces": "yes"}}),
            ("textDocument/codeAction", {"textDocument": {"uri": uri},
                                         "range": {"start": {"line": 0, "character": 0}},
                                         "context": {"diagnostics": "none"}}),
            ("textDocument/codeAction", {"textDocument": {"uri": uri},
                                         "range": {"start": {"line": 0, "character": 0}},
                                         "context": {"diagnostics": [{"message": "m"}]}}),
            ("textDocument/selectionRange", {"textDocument": {"uri": uri}, "positions": [{"line": 1}]}),
            ("callHierarchy/incomingCalls", {"item": 5}),
            ("workspace/symbol", {"query": 5}),
        ]
        wrong = []
        for method, params in mistyped:
            resp = c.request(method, params, timeout=20)
            if ((resp or {}).get("error") or {}).get("code") != -32602:
                wrong.append(f"{method} {json.dumps(params)[:60]}: {resp}")
                if resp is None:
                    break
        log_result("a field of the wrong kind is InvalidParams too", not wrong, "; ".join(wrong[:2]))
        if not server_alive(c, "the server is alive after mistyped params"):
            return

        # 5. notifications have no reply to carry an error: dropped, never fatal
        for method in NOTIFICATIONS_NEEDING_PARAMS:
            c.notify(method, {})
            c.notify(method, {"textDocument": 3, "event": "x", "changes": [{}], "contentChanges": [{}]})
        c.send_raw(json.dumps({"jsonrpc": "2.0", "method": "textDocument/didOpen"}).encode())
        c.drain(1.0)
        server_alive(c, "the server is alive after notifications with missing or mistyped params")

        # 6. and a valid request is still answered, so the checks refuse nothing real
        resp = c.request("workspace/symbol", {"query": "Hash"}, timeout=30)
        log_result("a well-formed request is still answered with a result",
                   resp is not None and "result" in resp, f"got: {resp}")
    finally:
        c.close()


def shown_messages(c):
    return [n.get("params", {}) for n in c.notifications if n.get("method") == "window/showMessage"]


def start_session(obr, server_obe, apis_json, bin_dir):
    """A connected, initialized client; the caller closes it."""
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    init = c.request("initialize", {"processId": os.getpid(), "rootUri": None,
                                    "capabilities": {}}, timeout=90)
    ok = bool((init or {}).get("result"))
    c.notify("initialized", {})
    c.drain(2.0)
    return c, ok


def check_docs_and_versions(obr, server_obe, apis_json, bin_dir):
    """The API index and the version handshake. A missing or unreadable index used
    to crash the server or end it with a line on stderr; neither told the user
    anything, and nothing compared the three versions that have to agree."""
    work = tempfile.mkdtemp(prefix="lsp-docs-")
    try:
        with open(apis_json, encoding="utf-8") as f:
            real = f.read()

        cases = [
            ("missing", os.path.join(work, "absent.json"), None, "not found"),
            ("empty", os.path.join(work, "empty.json"), "", "empty"),
            ("not JSON", os.path.join(work, "garbage.json"), "{not json at all", "not valid JSON"),
            ("lacking its sections", os.path.join(work, "bare.json"), '{"version": "1"}', "no class-details"),
        ]
        for name, path, content, expect in cases:
            if content is not None:
                with open(path, "w", encoding="utf-8") as f:
                    f.write(content)
            try:
                c, ok = start_session(obr, server_obe, path, bin_dir)
            except RuntimeError as e:
                log_result(f"a {name} API index leaves the server running", False, str(e))
                continue
            try:
                log_result(f"a {name} API index leaves the server running", ok, "initialize failed")
                msgs = shown_messages(c)
                log_result(f"and tells the user, as an error ({name})",
                           any(m.get("type") == 1 and expect in m.get("message", "") for m in msgs),
                           f"got: {msgs}")
                resp = c.request("workspace/symbol", {"query": "x"}, timeout=30)
                log_result(f"and still answers requests ({name})", resp is not None and "result" in resp,
                           f"got: {resp}")
            finally:
                c.close()

        # a matching index is silent: no false alarm
        c, ok = start_session(obr, server_obe, apis_json, bin_dir)
        try:
            log_result("the bundled index and a matching runtime show no message",
                       ok and not shown_messages(c), f"got: {shown_messages(c)}")
        finally:
            c.close()

        # an index generated for another release is reported
        stale = os.path.join(work, "stale.json")
        with open(stale, "w", encoding="utf-8") as f:
            f.write(re.sub(r'"version":\s*"[^"]*"', '"version": "1999.1.1"', real, count=1))
        c, ok = start_session(obr, server_obe, stale, bin_dir)
        try:
            msgs = shown_messages(c)
            log_result("an index for another release is reported as a warning",
                       any(m.get("type") == 2 and "1999.1.1" in m.get("message", "") for m in msgs),
                       f"got: {msgs}")
        finally:
            c.close()

        # an index that predates the version stamp is not an error
        old = os.path.join(work, "unstamped.json")
        with open(old, "w", encoding="utf-8") as f:
            f.write(re.sub(r'"version":\s*"[^"]*",\s*', "", real, count=1))
        c, ok = start_session(obr, server_obe, old, bin_dir)
        try:
            log_result("an index with no version stamp is accepted silently",
                       ok and not shown_messages(c), f"got: {shown_messages(c)}")
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def local_address():
    """An address of this machine that is not loopback, or None."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.0.2.1", 9))
        ip = s.getsockname()[0]
        return None if ip.startswith("127.") or ip == "0.0.0.0" else ip
    except OSError:
        return None
    finally:
        s.close()


def check_tcp_limits(obr, server_obe, apis_json, bin_dir):
    """TCP mode: loopback only, and a bounded number of connections."""
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        ip = local_address()
        if ip is None:
            print("  [SKIP] no non-loopback address on this machine: loopback-only bind not checked")
        else:
            try:
                s = socket.create_connection((ip, c.port), 3)
                s.close()
                reachable = True
            except OSError:
                reachable = False
            log_result(f"the server is not reachable on {ip}, only on loopback", not reachable,
                       "a connection to the machine's own address was accepted")

        ping = {"jsonrpc": "2.0", "id": 1, "method": "workspace/symbol", "params": {"query": "x"}}
        limit = 8  # LintServer MAX_CONNECTIONS; the first is the client above
        held = []
        try:
            answered = 0
            for _ in range(limit - 1):
                raw = RawConn(c.port)
                raw.send_msg(ping)
                held.append(raw)
                if (raw.read_msg(timeout=20) or {}).get("id") == 1:
                    answered += 1
            log_result(f"{limit} concurrent connections are served", answered == limit - 1,
                       f"{answered} of {limit - 1} extra connections answered")

            over = RawConn(c.port)
            over.send_msg(ping)
            closed, received = over.ends(timeout=15)
            log_result("the next one is closed without being served", closed and not received,
                       f"closed={closed} received={received[:60]!r}")
            over.close()

            # a connection that ends frees its place
            held.pop().close()
            time.sleep(2)
            again = RawConn(c.port)
            again.send_msg(ping)
            answer = again.read_msg(timeout=20)
            log_result("and a place is free again once a connection has ended",
                       (answer or {}).get("id") == 1, f"got: {answer}")
            again.close()
        finally:
            for raw in held:
                raw.close()
    finally:
        c.close()


def leading_space(text):
    return text[:len(text) - len(text.lstrip(" \t"))]


def check_editor_features(c, caps):
    """Inline values, linked editing and on-type formatting, against lsp_editor.obs.

    The fixture keeps a local named 'sum' in two methods and a parameter named
    'count' in both, so each answer has to stop at the end of its method, and an
    instance variable, a method and a class each have a name that must not be
    taken for a variable.
    """
    on_type = caps.get("documentOnTypeFormattingProvider") or {}
    log_result("onTypeFormatting names '}' first and ';' and a new line after it",
               on_type.get("firstTriggerCharacter") == "}"
               and sorted(on_type.get("moreTriggerCharacter") or []) == ["\n", ";"],
               f"got: {on_type}")
    log_result("inlineValue and linkedEditingRange are advertised",
               caps.get("inlineValueProvider") is True and caps.get("linkedEditingRangeProvider") is True)
    filters = ((caps.get("workspace") or {}).get("fileOperations") or {}).get("willRename", {}).get("filters")
    log_result("willRename is advertised for source files and directories",
               isinstance(filters, list)
               and {(f["pattern"]["glob"], f["pattern"]["matches"]) for f in filters}
               == {("**/*.obs", "file"), ("**", "folder")}, f"got: {filters}")

    path = os.path.join(TESTS_DIR, "lsp_editor.obs")
    with open(path, encoding="utf-8") as fh:
        text = fh.read()
    uri = path_to_uri(path)
    lines = text.split("\n")
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
    diags = c.diagnostics_for(uri, timeout=60)
    log_result("the editor fixture is clean", diags == [], f"got: {diags}")

    def span(rng):
        return lines[rng["start"]["line"]][rng["start"]["character"]:rng["end"]["character"]]

    sum_line, _ = find_pos(text, "method : public : Sum(")
    twice_line, _ = find_pos(text, "method : public : Twice(")
    main_line, _ = find_pos(text, "function : Main(")

    # --- the analyzer's classification, which both features stand on ------------
    full = result_of(c.request("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})) or {}
    tokens = decode_tokens(full.get("data"))
    by_kind = {}
    for line, col, length, kind, mods in tokens:
        by_kind.setdefault(kind, set()).add(lines[line][col:col + length])
    log_result("semantic tokens classify locals, parameters and instance variables",
               {"sum", "i", "editor"} <= by_kind.get(8, set()) and {"count", "total"} <= by_kind.get(9, set())
               and "@total" in by_kind.get(7, set()), f"got: {by_kind}")
    count_decl = [t for t in tokens if t[0] == sum_line and lines[t[0]][t[1]:t[1] + t[2]] == "count"]
    log_result("a parameter's declaration carries the declaration modifier",
               len(count_decl) == 1 and count_decl[0][3] == 9 and count_decl[0][4] & 1, f"got: {count_decl}")

    # --- textDocument/inlineValue ---------------------------------------------
    def inline(first, last, start_char=0, end_char=0):
        return result_of(c.request("textDocument/inlineValue", {
            "textDocument": {"uri": uri},
            "range": {"start": {"line": first, "character": start_char},
                      "end": {"line": last, "character": end_char}},
            "context": {"frameId": 1, "stoppedLocation": {
                "start": {"line": first, "character": 0}, "end": {"line": first, "character": 1}}}}))

    whole = inline(0, len(lines))
    lookups = [v for v in whole or [] if "variableName" in v]
    exprs = [v for v in whole or [] if "expression" in v]
    log_result("inlineValue answers the whole document", isinstance(whole, list) and bool(whole), f"got: {whole!r:.200}")
    log_result("each variable lookup names the text it covers, case-sensitively",
               bool(lookups) and all(span(v["range"]) == v["variableName"] and v.get("caseSensitiveLookup") is True
                                     for v in lookups), f"got: {lookups!r:.300}")
    log_result("locals and parameters are looked up, nothing else is",
               {v["variableName"] for v in lookups} == {"sum", "i", "count", "total", "editor", "args"},
               f"got: {sorted({v['variableName'] for v in lookups})}")
    log_result("an instance variable is an expression to evaluate",
               bool(exprs) and all(v["expression"] == "@total" == span(v["range"]) for v in exprs),
               f"got: {exprs!r:.300}")
    log_result("a method, a class and a call's name are not asked for",
               not {"Sum", "Twice", "Editor", "PrintLine", "New", "Main"}
               & ({v["variableName"] for v in lookups} | {v["expression"] for v in exprs}))

    twice = inline(twice_line + 1, twice_line + 3)
    log_result("inlineValue stays inside the range it is asked about",
               [v["variableName"] for v in twice or []] == ["sum", "count", "sum"]
               and all(twice_line + 1 <= v["range"]["start"]["line"] <= twice_line + 3 for v in twice or []),
               f"got: {twice!r:.300}")
    ret_line, ret_col = find_pos(text, "return sum;", 2)
    narrow = inline(ret_line, ret_line, ret_col, ret_col + len("return sum;"))
    log_result("and inside a range that starts and ends mid-line",
               [v.get("variableName") for v in narrow or []] == ["sum"], f"got: {narrow!r:.200}")
    clipped = inline(ret_line, ret_line, ret_col, ret_col + len("return su"))
    log_result("a name the range ends inside is left out", clipped == [], f"got: {clipped!r:.200}")
    header = inline(0, 8)
    log_result("a range with no code in it is an empty list, not null", header == [], f"got: {header!r:.200}")
    missing = result_of(c.request("textDocument/inlineValue", {
        "textDocument": {"uri": "file:///not/open.obs"},
        "range": {"start": {"line": 0, "character": 0}, "end": {"line": 1, "character": 0}},
        "context": {"frameId": 1, "stoppedLocation": {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 1}}}}))
    log_result("inlineValue on a document that is not open is null", missing is None, f"got: {missing!r}")

    # --- textDocument/linkedEditingRange ---------------------------------------
    def linked(needle, occurrence=1, offset=1):
        line, col = find_pos(text, needle, occurrence)
        return result_of(c.request("textDocument/linkedEditingRange", {
            "textDocument": {"uri": uri}, "position": {"line": line, "character": col + offset}}))

    def ranges_of(answer):
        return [(r["start"]["line"], r["start"]["character"], r["end"]["character"])
                for r in (answer or {}).get("ranges", [])]

    sum_decl = linked("sum := 0")
    sum_ranges = ranges_of(sum_decl)
    log_result("a local's occurrences, in its method and no other",
               len(sum_ranges) == 4 and all(sum_line < r[0] < twice_line for r in sum_ranges)
               and all(lines[r[0]][r[1]:r[2]] == "sum" for r in sum_ranges), f"got: {sum_decl!r:.300}")
    log_result("linkedEditingRange carries a word pattern an identifier matches",
               re.fullmatch((sum_decl or {}).get("wordPattern", "(?!)"), "sum2") is not None
               and re.fullmatch((sum_decl or {}).get("wordPattern", "(?!)"), "2sum") is None,
               f"got: {(sum_decl or {}).get('wordPattern')!r}")
    log_result("from any occurrence, the same ranges",
               sorted(ranges_of(linked("return sum;", 1, 8))) == sorted(sum_ranges)
               and sorted(ranges_of(linked("sum += i", 1, 3))) == sorted(sum_ranges))
    other_sum = ranges_of(linked("sum := count", 1, 1))
    log_result("the same name in another method is a separate set",
               len(other_sum) == 2 and all(twice_line < r[0] < main_line for r in other_sum)
               and not set(other_sum) & set(sum_ranges), f"got: {other_sum}")
    param = ranges_of(linked("count : Int", 1, 2))
    log_result("a parameter's declaration and uses, from the declaration",
               len(param) == 2 and param[0][0] == sum_line and all(sum_line <= r[0] < twice_line for r in param)
               and all(lines[r[0]][r[1]:r[2]] == "count" for r in param), f"got: {param}")
    log_result("and from a use",
               sorted(ranges_of(linked("< count", 1, 3))) == sorted(param))
    log_result("the second method's parameter is its own",
               len(ranges_of(linked("count : Int", 2, 2))) == 2
               and not set(ranges_of(linked("count : Int", 2, 2))) & set(param))

    # an edit made to every range is what the client applies as the user types
    renamed = apply_edits(text, [{"range": {"start": {"line": r[0], "character": r[1]},
                                            "end": {"line": r[0], "character": r[2]}}, "newText": "total_sum"}
                                 for r in sum_ranges])
    log_result("typing in every range renames one variable and leaves the other",
               renamed.count("total_sum") == 4 and renamed.count("sum := count * 2") == 1
               and "@total := total_sum + @total" in renamed, "")

    log_result("an instance variable is not linked", linked("@total := sum", 1, 3) is None)
    log_result("a method name is not linked", linked("editor->Sum", 1, 10) is None)
    log_result("a class name is not linked", linked("Editor->New", 1, 3) is None)
    log_result("a keyword is not linked", linked("return sum;", 1, 2) is None)
    log_result("punctuation is not linked", linked("sum := 0", 1, 4) is None)
    log_result("a word in a comment is not linked", linked("Fixture for", 1, 2) is None)
    log_result("linkedEditingRange on a document that is not open is null", result_of(c.request(
        "textDocument/linkedEditingRange", {"textDocument": {"uri": "file:///not/open.obs"},
                                            "position": {"line": 0, "character": 0}})) is None)

    # --- textDocument/onTypeFormatting -----------------------------------------
    def typed(doc_uri, doc_text, line, trigger, tab_size=4, spaces=True):
        doc_lines = doc_text.split("\n")
        column = 0 if trigger == "\n" or line >= len(doc_lines) else len(doc_lines[line])
        edits = result_of(c.request("textDocument/onTypeFormatting", {
            "textDocument": {"uri": doc_uri}, "position": {"line": line, "character": column},
            "ch": trigger, "options": {"tabSize": tab_size, "insertSpaces": spaces}}))
        applied = apply_edits(doc_text, edits or []).split("\n")
        return edits, applied[line] if line < len(applied) else ""

    messy = ("class Fmt {\n"
             "\tfunction : Main(args : String[]) ~ Nil {\n"
             "\t\tif(true) {\n"
             "x := 1;\n"
             "   }\n"
             "\t\t\t}\n"
             "  }\n")
    messy_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_ontype.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": messy_uri, "languageId": "objeck", "version": 1, "text": messy}})
    c.diagnostics_for(messy_uri, timeout=60)
    _, got = typed(messy_uri, messy, 3, ";")
    log_result("';' indents the line to its nesting, in spaces", got == "            x := 1;", repr(got))
    _, got = typed(messy_uri, messy, 3, ";", spaces=False)
    log_result("or in tabs", got == "\t\t\tx := 1;", repr(got))
    _, got = typed(messy_uri, messy, 4, "}")
    log_result("'}' puts a closing brace at the depth of the line that opened it", got == "        }", repr(got))
    _, got = typed(messy_uri, messy, 5, "}", tab_size=2)
    log_result("at the tab width the client asked for", got == "  }", repr(got))
    _, got = typed(messy_uri, messy, 6, "}")
    log_result("and the last brace of a class is at column 0", got == "}", repr(got))
    edits, _ = typed(messy_uri, messy, 1, ";", spaces=False)
    log_result("a line already at its depth gets no edit", edits == [], f"got: {edits!r}")
    edits, got = typed(messy_uri, messy, 3, "x")
    log_result("any other character is none of its business", edits == [] and got == "x := 1;", f"got: {edits!r}")
    edits, _ = typed(messy_uri, messy, 40, ";")
    log_result("a line past the end of the document is an empty answer", edits == [], f"got: {edits!r}")
    log_result("onTypeFormatting on a document that is not open is null", result_of(c.request(
        "textDocument/onTypeFormatting", {"textDocument": {"uri": "file:///not/open.obs"},
                                          "position": {"line": 0, "character": 0}, "ch": ";",
                                          "options": {"tabSize": 4, "insertSpaces": True}})) is None)

    blank = "class Fmt {\n\tfunction : Main(args : String[]) ~ Nil {\n\n\t}\n}\n"
    blank_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_ontype_blank.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": blank_uri, "languageId": "objeck", "version": 1, "text": blank}})
    _, got = typed(blank_uri, blank, 2, "\n", tab_size=2)
    log_result("a new line inside a block starts at the block's depth", got == "    ", repr(got))

    # comments: a line comment is indented like code, and does not shift the lines
    # after it; the inside of a block comment is left alone
    comments = ("class C {\n"
                "# one\n"
                "# two\n"
                "#~\n"
                "  kept\n"
                "~#\n"
                "function : Main(args : String[]) ~ Nil {\n"
                "# three\n"
                "x := 1;\n"
                "}\n"
                "}\n")
    comments_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_ontype_comments.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": comments_uri, "languageId": "objeck", "version": 1, "text": comments}})
    want = {1: "  # one", 2: "  # two", 4: "  kept", 6: "  function : Main(args : String[]) ~ Nil {",
            7: "    # three", 8: "    x := 1;", 9: "  }", 10: "}"}
    got = {line: typed(comments_uri, comments, line, ";", tab_size=2)[1] for line in want}
    wrong = {line: got[line] for line in want if got[line] != want[line]}
    log_result("indentation after line comments and a block comment is by the real line",
               not wrong, f"got: {wrong}")
    log_result("a block comment's own lines are not touched",
               typed(comments_uri, comments, 4, ";", tab_size=2)[0] == [])

    # a function type's backslash is no token to the formatter's scanner, which ends
    # the process on it; typing in such a file must not take the server down
    bs = chr(92)
    func_type = ("class F {\n"
                 "\tfunction : Main(args : String[]) ~ Nil {\n"
                 "f : " + bs + "Funcs->Op := Twice(Int) ~ Int;\n"
                 "\t}\n"
                 "}\n")
    func_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_ontype_functype.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": func_uri, "languageId": "objeck", "version": 1, "text": func_type}})
    _, got = typed(func_uri, func_type, 2, ";", spaces=False)
    log_result("a function type in the file does not end the server, and the line is indented",
               c.proc.poll() is None and got == "\t\tf : " + bs + "Funcs->Op := Twice(Int) ~ Int;", repr(got))
    c.notify("textDocument/didClose", {"textDocument": {"uri": func_uri}})

    # the formatter's own answer: every line it leaves in place, it indents as
    # this does (its first member, after the class line, is indented a column
    # short, so New is left out)
    body = "\n".join(lines[lines.index("class Editor {"):])
    body_uri = path_to_uri(os.path.join(TESTS_DIR, "lsp_ontype_body.obs"))
    c.notify("textDocument/didOpen", {"textDocument": {
        "uri": body_uri, "languageId": "objeck", "version": 1, "text": body}})
    c.diagnostics_for(body_uri, timeout=60)
    formatted = apply_edits(body, result_of(c.request("textDocument/formatting", {
        "textDocument": {"uri": body_uri}, "options": {"tabSize": 4, "insertSpaces": True}})) or [])
    body_lines, formatted_lines = body.split("\n"), formatted.split("\n")
    compared = agree = 0
    off = []
    for number, original in enumerate(body_lines):
        if original.strip() and not original.strip().startswith("New(") and number < len(formatted_lines) \
                and formatted_lines[number].strip() == original.strip():
            compared += 1
            _, got = typed(body_uri, body, number, ";" if original.rstrip().endswith(";") else "}")
            if leading_space(got) == leading_space(formatted_lines[number]):
                agree += 1
            else:
                off.append((number, original, got, formatted_lines[number]))
    log_result("the lines the formatter keeps are indented as it indents them",
               compared >= 15 and agree == compared, f"{agree}/{compared}: {off[:2]}")

    for doc_uri in (uri, messy_uri, blank_uri, comments_uri, body_uri):
        c.notify("textDocument/didClose", {"textDocument": {"uri": doc_uri}})

    # no workspace folder lists any file
    renamed = result_of(c.request("workspace/willRenameFiles", {"files": [
        {"oldUri": "file:///a/old.obs", "newUri": "file:///a/new.obs"}]}))
    log_result("willRenameFiles with no workspace folder is null", renamed is None, f"got: {renamed!r}")


def check_will_rename(obr, server_obe, apis_json, bin_dir):
    """workspace/willRenameFiles edits build.json, the one place a source file's
    path is written down ('use' names a bundle, never a file)."""
    work = tempfile.mkdtemp(prefix="objk-lsp-rename-")
    try:
        os.makedirs(os.path.join(work, "src"))
        build = ('{\n\t"files": [\n\t\t"shapes.obs",\n\t\t"src/animals.obs",\n\t\t"src/main.obs"\n\t],\n'
                 '\t"libs": [\n\t\t"gen_collect.obl"\n\t],\n\t"flags": ""\n}\n')
        with open(os.path.join(work, "build.json"), "w", encoding="utf-8", newline="\n") as fh:
            fh.write(build)
        folder = path_to_uri(work)
        build_uri = folder + "/build.json"

        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {
                "processId": os.getpid(), "rootUri": folder, "capabilities": {},
                "workspaceFolders": [{"uri": folder, "name": "ws"}]}, timeout=90)
            c.notify("initialized", {})
            c.drain(1.0)

            def rename(*pairs):
                return result_of(c.request("workspace/willRenameFiles", {"files": [
                    {"oldUri": folder + "/" + old, "newUri": folder + "/" + new} for old, new in pairs]}))

            def files_after(edit):
                edits = ((edit or {}).get("changes") or {}).get(build_uri)
                return json.loads(apply_edits(build, edits or []))["files"] if edits else None

            edit = rename(("shapes.obs", "forms.obs"))
            log_result("renaming a listed file edits build.json, and only build.json",
                       list((edit or {}).get("changes", {})) == [build_uri], f"got: {edit!r:.300}")
            log_result("the edit replaces the path inside the quotes",
                       files_after(edit) == ["forms.obs", "src/animals.obs", "src/main.obs"]
                       and len(edit["changes"][build_uri]) == 1
                       and edit["changes"][build_uri][0]["range"]["start"] == {"line": 2, "character": 3},
                       f"got: {edit!r:.300}")
            log_result("a file moved into a directory takes the directory's path",
                       files_after(rename(("shapes.obs", "src/shapes.obs")))
                       == ["src/shapes.obs", "src/animals.obs", "src/main.obs"])
            log_result("renaming a directory renames the files it holds",
                       files_after(rename(("src", "lib"))) == ["shapes.obs", "lib/animals.obs", "lib/main.obs"])
            log_result("several files at once are one edit of each",
                       files_after(rename(("shapes.obs", "forms.obs"), ("src/main.obs", "src/app.obs")))
                       == ["forms.obs", "src/animals.obs", "src/app.obs"])
            log_result("a file build.json does not list is not its business",
                       rename(("notes.obs", "memo.obs")) is None)
            log_result("a name that merely starts like a listed directory is not inside it",
                       rename(("src2", "lib")) is None)
            outside = result_of(c.request("workspace/willRenameFiles", {"files": [
                {"oldUri": folder + "/shapes.obs",
                 "newUri": path_to_uri(os.path.join(os.path.dirname(work), "elsewhere", "shapes.obs"))}]}))
            log_result("a file moved out of the folder has no path to write, so no edit", outside is None,
                       f"got: {outside!r:.200}")
            log_result("a rename that changes nothing is no edit", rename(("shapes.obs", "shapes.obs")) is None)
            empty = result_of(c.request("workspace/willRenameFiles", {"files": []}))
            log_result("no files is null", empty is None, f"got: {empty!r}")
            log_result("the server is alive after the renames", c.proc.poll() is None)
        finally:
            c.close()
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_hardening(obr, server_obe, apis_json, bin_dir):
    check_framing(obr, server_obe, apis_json, bin_dir)
    check_invalid_params(obr, server_obe, apis_json, bin_dir)
    check_docs_and_versions(obr, server_obe, apis_json, bin_dir)
    check_tcp_limits(obr, server_obe, apis_json, bin_dir)


PROB_DIR = os.path.join(TESTS_DIR, "ws_prob")
PROB_BUNDLE_DIR = os.path.join(TESTS_DIR, "ws_prob_bundle")


MIXED_BUNDLE = """use Collection;

bundle Shapes {
	class Square {
		@side : Int;

		New(side : Int) {
			@side := side;
		}

		method : public : Area() ~ Int {
			total := @side * @side;
			sizes := Vector->New()<IntRef>;
			return total + sizes->Size();
		}
	}
}
"""

MIXED_PLAIN = """class Helper {
	function : Twice(n : Int) ~ Int {
		twice := n * 2;
		return twice;
	}
}

class Plain {
	function : Main(args : String[]) ~ Nil {
		value := Helper->Twice(21);
		value->PrintLine();
		Shapes.Square->New(3)->Area()->PrintLine();
	}
}
"""


def check_mixed_bundles(obr, server_obe, apis_json, bin_dir):
    """A program of a file with a bundle and one without, or with another: every question about a method was asked
    of the symbols of the last bundle only, so one of the two files had no hover, highlight, references or rename."""
    second = MIXED_BUNDLE.replace("Shapes", "Forms").replace("Square", "Block")
    for title, files in (("a bundle, then a file without one", (("a.obs", MIXED_BUNDLE), ("b.obs", MIXED_PLAIN))),
                         ("a file without a bundle, then one with", (("b.obs", MIXED_PLAIN), ("a.obs", MIXED_BUNDLE))),
                         ("two bundles", (("a.obs", MIXED_BUNDLE), ("c.obs", second), ("b.obs", MIXED_PLAIN)))):
        work = tempfile.mkdtemp(prefix="objk-lsp-mixed-")
        for name, text in files:
            with open(os.path.join(work, name), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(text)
        with open(os.path.join(work, "build.json"), "w", encoding="utf-8") as fh:
            json.dump({"files": [name for name, _ in files], "libs": ["gen_collect.obl"], "flags": ""}, fh)
        folder = path_to_uri(work)
        c = LspClient(obr, server_obe, apis_json, bin_dir)
        try:
            c.request("initialize", {"processId": os.getpid(), "rootUri": folder, "capabilities": {},
                                     "workspaceFolders": [{"uri": folder, "name": "mixed"}]}, timeout=90)
            c.notify("initialized", {})
            for name, text in files:
                uri = path_to_uri(os.path.join(work, name))
                c.notify("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "objeck", "version": 1, "text": text}})
                diags = c.diagnostics_for(uri, timeout=90)
                log_result(f"{title}: {name} has no diagnostics", diags == [], f"{[d.get('message') for d in diags or []]}")
                # (the text the place is found by, the variable there, how often it is written)
                for needle, word, count in ((("return twice", "twice", 2), ("value->Print", "value", 2)) if name == "b.obs" else (("return total", "total", 2),)):
                    at = position_in(text, uri, needle, 1, needle.index(word) + 1)
                    hover = result_of(c.request("textDocument/hover", at, timeout=30)) or {}
                    log_result(f"{title}: hover answers for {word} in {name}", "Int" in (markup_value(hover.get("contents")) or ""), f"got {hover}")
                    lights = result_of(c.request("textDocument/documentHighlight", at, timeout=30)) or []
                    log_result(f"{title}: highlight finds {word}", len(lights) == count, f"got {len(lights)}")
                    refs = result_of(c.request("textDocument/references", {**at, "context": {"includeDeclaration": True}}, timeout=30)) or []
                    log_result(f"{title}: references finds {word}", len(refs) == count, f"got {len(refs)}")
                    where = result_of(c.request("textDocument/declaration", at, timeout=30))
                    log_result(f"{title}: its declaration is found", bool(where), f"got {where}")
                    edits = result_of(c.request("textDocument/rename", {**at, "newName": "renamed"}, timeout=30)) or {}
                    changed = sum(len(e) for e in (edits.get("changes") or {}).values()) + sum(len(d.get("edits", [])) for d in edits.get("documentChanges") or [])
                    log_result(f"{title}: rename changes {word}", changed == count, f"got {changed}")
        finally:
            c.close()
            shutil.rmtree(work, ignore_errors=True)


def check_probabilistic(obr, server_obe, apis_json, bin_dir):
    """The probabilistic syntax: model, sample, observe and infer (2026.12.1).

    The parser writes a model out as a class, and reads its body in place from the user's lines.
    The analyzer sees that class, so what it reports has to be brought back to the file: a model's
    lines are inside its function, a name the compiler writes is not offered, and nothing is
    reported at a column past the end of its line (the generated code is one line long).
    """
    probe = os.path.join(PROB_DIR, "model_probe.obs")
    with open(probe, encoding="utf-8") as fh:
        text = fh.read()
    uri = path_to_uri(probe)
    lines = text.split("\n")
    ws_uri = path_to_uri(PROB_DIR)

    def slice_of(rng):
        line = lines[rng["start"]["line"]] if rng["start"]["line"] < len(lines) else ""
        return line[rng["start"]["character"]:rng["end"]["character"]]

    def on_text(rng, word=None):
        """The range lies inside its line, and (given a word) holds that word."""
        if rng["start"]["line"] != rng["end"]["line"] or rng["start"]["line"] >= len(lines):
            return False
        line = lines[rng["start"]["line"]]
        if rng["end"]["character"] > len(line):
            return False
        return word is None or slice_of(rng) == word

    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        init = c.request("initialize", {
            "processId": os.getpid(), "rootUri": ws_uri,
            "capabilities": {"textDocument": {"documentSymbol": {"hierarchicalDocumentSymbolSupport": True}}},
            "workspaceFolders": [{"uri": ws_uri, "name": "ws_prob"}],
        }, timeout=90)
        caps = (result_of(init) or {}).get("capabilities") or {}
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        diags = c.diagnostics_for(uri, timeout=90)
        log_result("a program with models and infer has no diagnostics", diags == [],
                   f"{[d.get('message') for d in diags or []]}")

        def at(needle, occurrence=1, offset=0):
            return position_in(text, uri, needle, occurrence, offset)

        # the outline: each model is a class that holds the lines of its body
        symbols = result_of(c.request("textDocument/documentSymbol", {"textDocument": {"uri": uri}})) or []
        by_name = {sym.get("name"): sym for sym in symbols}
        log_result("documentSymbol lists each model beside the class",
                   {"Rain", "Reading", "ModelProbe"} <= set(by_name), f"got {sorted(by_name)}")
        for name, last in (("Rain", "\treturn rain;"), ("Reading", "\treturn level;")):
            sym = by_name.get(name) or {}
            close_line = find_pos(text, last)[0] + 1
            sel = sym.get("selectionRange") or {"start": {"line": 0, "character": 0}, "end": {"line": 0, "character": 0}}
            log_result(f"the symbol of model {name} ends on its closing brace",
                       (sym.get("range") or {}).get("end", {}).get("line") == close_line
                       and lines[close_line].rstrip("\r") == "}", f"got {sym.get('range')}")
            log_result(f"and selects the name of model {name}", slice_of(sel) == name, f"got {slice_of(sel)!r}")
            log_result(f"and holds no Run or Model function the compiler wrote",
                       not (sym.get("children") or []), f"got {[ch.get('name') for ch in sym.get('children') or []]}")

        # hover and references inside a body find what the user wrote
        hover = result_of(c.request("textDocument/hover", at("Bernoulli(p_rain", 1, 10))) or {}
        value = markup_value(hover.get("contents")) or ""
        log_result("hover on a parameter inside a model body answers its type",
                   "Float" in value and "ProbTrace" not in value, f"got {value[:80]!r}")
        hover = result_of(c.request("textDocument/hover", at("observe rain | sprinkler", 1, 9))) or {}
        value = markup_value(hover.get("contents")) or ""
        log_result("hover on a variable in an observe is the variable, not the trace the compiler passes",
                   bool(value) and "ProbTrace" not in value, f"got {value[:80]!r}")
        hover = result_of(c.request("textDocument/hover", at("sample Bernoulli(p_rain", 1, 10))) or {}
        value = markup_value(hover.get("contents")) or ""
        log_result("hover on the distribution of a sample is not the trace the compiler passes to it",
                   "ProbTrace" not in value, f"got {value[:80]!r}")

        refs = result_of(c.request("textDocument/references", dict(at("Bernoulli(p_rain", 1, 10), context={"includeDeclaration": True}))) or []
        log_result("references of a model's parameter are the user's text",
                   bool(refs) and all(on_text(r["range"], "p_rain") for r in refs),
                   f"got {[(r['range']['start'], slice_of(r['range'])) for r in refs]}")
        lights = result_of(c.request("textDocument/documentHighlight", at("observe rain | sprinkler", 1, 9))) or []
        log_result("document highlight in a model body marks only the variable's own words",
                   len(lights) >= 3 and all(on_text(h["range"], "rain") for h in lights),
                   f"got {[(h['range']['start'], slice_of(h['range'])) for h in lights]}")
        rename = result_of(c.request("textDocument/rename", dict(at("Bernoulli(p_rain", 1, 10), newName="chance_of_rain"))) or {}
        edits = [e for ch in rename.get("documentChanges") or [] for e in ch.get("edits") or []]
        log_result("a rename edits the user's words and nothing the compiler wrote",
                   bool(edits) and all(on_text(e["range"], "p_rain") for e in edits),
                   f"got {[(e['range']['start'], slice_of(e['range'])) for e in edits]}")

        # semantic tokens: each is a whole word of the file, and a model's name is a class
        legend = (caps.get("semanticTokensProvider") or {}).get("legend", {}).get("tokenTypes", [])
        full = result_of(c.request("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})) or {}
        tokens = decode_tokens(full.get("data"))
        stray = []
        for line, char, length, kind, mods in tokens:
            word = lines[line][char:char + length] if line < len(lines) else ""
            before = lines[line][char - 1:char] if line < len(lines) and char > 0 else ""
            after = lines[line][char + length:char + length + 1] if line < len(lines) else ""
            whole = (len(word) == length and re.fullmatch(r"@?[A-Za-z_][A-Za-z_0-9]*", word) is not None
                     and not (before.isalnum() or before == "_") and not (after.isalnum() or after == "_"))
            if not whole:
                stray.append((line, char, length, legend[kind] if kind < len(legend) else kind, word))
        log_result("every semantic token covers a whole word of the file", bool(tokens) and not stray,
                   f"{len(stray)} of {len(tokens)}: {stray[:4]}")
        rain_line, rain_char = find_pos(text, "model Rain(", 1, len("model "))
        want_class = (rain_line, rain_char, 4, legend.index("class") if "class" in legend else -1)
        log_result("the name of a model is a class token on the name",
                   any(t[:4] == want_class for t in tokens), f"wanted {want_class}")
        param_line, param_char = find_pos(text, "model Rain(p_rain", 1, len("model Rain("))
        want_param = (param_line, param_char, 6, legend.index("parameter") if "parameter" in legend else -1)
        log_result("a model's parameter is a parameter token", any(t[:4] == want_param for t in tokens),
                   f"wanted {want_param}")
        log_result("the model's own variables have tokens in its body",
                   any(t[0] == find_pos(text, "\tprobability := 0.4;")[0] for t in tokens))

        # inlay hints: none past the end of a line, and the parameter's name before the model's argument
        hints = result_of(c.request("textDocument/inlayHint", {
            "textDocument": {"uri": uri},
            "range": {"start": {"line": 0, "character": 0}, "end": {"line": len(lines), "character": 0}}})) or []
        past = [h for h in hints if h["position"]["line"] >= len(lines)
                or h["position"]["character"] > len(lines[h["position"]["line"]])]
        log_result("no inlay hint is beyond the end of its line", bool(hints) and not past,
                   f"{[(h['label'], h['position']) for h in past[:4]]}")
        infer_line = find_pos(text, "exact := infer Rain(0.2)")[0]
        log_result("infer's model arguments get their parameter's name",
                   any(h["label"] == "p_rain:" and h["position"]["line"] == infer_line for h in hints),
                   f"got {[(h['label'], h['position']['line']) for h in hints]}")

        # completion: the words of the syntax where they are words, and not the compiler's names
        def completion(needle, offset):
            items = completion_items(c.request("textDocument/completion", at(needle, 1, offset), timeout=30))
            return ({i["label"] for i in items if i.get("kind") == 14}, {i["label"] for i in items if i.get("kind") != 14})
        words, names = completion("probability * 2.0", 4)
        log_result("a model body is offered sample, observe, infer and prompt",
                   {"sample", "observe", "infer", "prompt"} <= words, f"got {sorted(words)}")
        log_result("and its own variables, not the trace the compiler passes",
                   "probability" in names and not any(n.startswith("prob$") or "$" in n for n in names), f"got {sorted(names)}")
        # a name of the program that starts like the compiler's old names is the program's: offered in a model and in a method
        words, names = completion("return prob__heads", 8)
        log_result("a model's parameter and local named prob__... are offered, beside sample and observe",
                   {"prob__total", "prob__heads"} <= names and {"sample", "observe"} <= words, f"got {sorted(names)}")
        log_result("and nothing the compiler wrote (no '$' in a name)", not any("$" in n for n in names), f"got {sorted(names)}")
        words, names = completion("prob__total->PrintLine", 4)
        log_result("a local of an ordinary function named prob__total is offered", "prob__total" in names, f"got {sorted(names)}")
        words, names = completion("sampled->Probability", 3)
        log_result("an ordinary function is offered infer and prompt, but not sample or observe",
                   {"infer", "prompt"} <= words and not ({"sample", "observe"} & words), f"got {sorted(words)}")
        log_result("and its variables", "sampled" in names, f"got {sorted(names)}")

        # the words that begin a declaration, offered where one begins -- while the word is being typed,
        # which is a syntax error, so the text decides and not the analyzer
        def words_at(doc_text, line, character):
            doc_uri = path_to_uri(os.path.join(PROB_DIR, "model_words.obs"))
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": doc_uri, "languageId": "objeck", "version": 1, "text": doc_text}})
            items = completion_items(c.request("textDocument/completion", {
                "textDocument": {"uri": doc_uri}, "position": {"line": line, "character": character}}, timeout=30))
            c.notify("textDocument/didClose", {"textDocument": {"uri": doc_uri}})
            return {i["label"] for i in items if i.get("kind") == 14}

        body = "class Holder {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\t\"{\"->PrintLine();\n\t}\n}\n"
        top = words_at("use System.AI;\n\nmo\n\n" + body, 2, 2)
        log_result("the top of a file is offered model, for the word being typed", top == {"model"}, f"got {sorted(top)}")
        top = words_at("use System.AI;\n\n" + body + "\n", 1, 0)
        log_result("a blank line there is offered the declarations, model and agent among them",
                   {"model", "agent", "class", "record", "use"} <= top, f"got {sorted(top)}")
        inside = words_at("class Holder {\n\t# a { in a comment\n\t@s : String;\n\tfu\n\n" + body[body.index("\tfunction"):], 3, 3)
        log_result("a class body is offered function, and not model", inside == {"function"}, f"got {sorted(inside)}")
        inside = words_at("class Holder {\n\t\n" + body[body.index("\tfunction"):], 1, 1)
        log_result("a blank line in a class body is offered its declarations",
                   {"function", "method", "New"} <= inside and "model" not in inside and "class" not in inside, f"got {sorted(inside)}")
        statement = words_at("class Holder {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tmo\n\t}\n}\n", 2, 4)
        log_result("a method body is offered none of them", not statement, f"got {sorted(statement)}")
        model_body = words_at("model Coin ~ Bool {\n\tmo\n\treturn true;\n}\n", 1, 3)
        log_result("and neither is a model body", not model_body, f"got {sorted(model_body)}")

        # in a bundle, what the top of a file is offered but for 'use' and another bundle; its classes are classes
        bundled = "bundle Games.Dice {\n%s\n\tclass Inner {\n%s\n\t}\n}\n"
        inside = words_at(bundled % ("\tmod", "\t\t@s : String;"), 1, 4)
        log_result("the body of a bundle is offered model, for the word being typed", inside == {"model"}, f"got {sorted(inside)}")
        inside = words_at(bundled % ("\tage", "\t\t@s : String;"), 1, 4)
        log_result("and agent", inside == {"agent"}, f"got {sorted(inside)}")
        inside = words_at(bundled % ("\t", "\t\t@s : String;"), 1, 1)
        log_result("a blank line there is offered the declarations of a bundle",
                   {"model", "agent", "class", "interface", "record", "enum", "consts", "alias"} <= inside
                   and not ({"use", "bundle", "function", "method", "New"} & inside), f"got {sorted(inside)}")
        inside = words_at("use System.AI;\n\n# the first { of two\nbundle One {\n\tclass A {\n\t}\n}\n\nbundle Two {\n\tmo\n}\n", 9, 3)
        log_result("and so is the second bundle of a file", inside == {"model"}, f"got {sorted(inside)}")
        inside = words_at(bundled % ("", "\t\tme"), 3, 4)
        log_result("a class in a bundle is offered method", inside == {"method"}, f"got {sorted(inside)}")
        inside = words_at(bundled % ("", "\t\tmethod : A() ~ Nil {\n\t\t\tmo\n\t\t}"), 4, 5)
        log_result("a method of a class in a bundle is offered none", not inside, f"got {sorted(inside)}")

        # the API index knows the classes of the syntax, and not those whose author marked them '@hidden'
        with open(apis_json, encoding="utf-8") as fh:
            index = json.load(fh)
        log_result("the API index has System.AI.ProbTrace", "System.AI.ProbTrace" in index.get("class-details", {}))
        log_result("and names ai.obl as its library, which is a library that is built",
                   index.get("class-bundle-names", {}).get("ProbTrace") == [{"bundle": "System.AI", "file": "ai.obl"}],
                   f"got {index.get('class-bundle-names', {}).get('ProbTrace')}")
        hidden = {"ProbSum", "ProbBands", "ProbShare", "ProbTable"}
        log_result("a class marked @hidden is not in it", not hidden & {name.split(".")[-1] for name in index["class-details"]}
                   and not hidden & set(index["class-bundle-names"]), f"got {sorted(hidden & set(index['class-bundle-names']))}")

        # a hidden method of a class that is not: the compiled library does not say it is, the index does
        method_text = ("use System.AI;\n\nclass Mine {\n\tNew() { }\n\tmethod : public : IsMissing() ~ Bool { return false; }\n}\n\n"
                       "class Hold {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tvalue := ProbValue->Of(1);\n\t\tmine := Mine->New();\n"
                       "\t\ta := value->IsMissing();\n\t\tb := mine->IsMissing();\n\t}\n}\n")
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 2}, "contentChanges": [{"text": method_text}]})
        c.diagnostics_for(uri, timeout=30)
        for line, who, wanted in ((11, "a library's class", False), (12, "the user's own class", True)):
            items = completion_items(c.request("textDocument/completion", {
                "textDocument": {"uri": uri}, "position": {"line": line, "character": 16 if line == 11 else 15}}, timeout=30))
            found = {i["label"] for i in items if i.get("kind") != 14}
            log_result(f"IsMissing of {who} is {'offered' if wanted else 'not offered: it is @hidden'}",
                       ("IsMissing" in found) == wanted and (wanted or "IsNumeric" in found), f"got {sorted(found)}")
        c.notify("textDocument/didChange", {"textDocument": {"uri": uri, "version": 3}, "contentChanges": [{"text": text}]})

        # nor offered: by the fix for an unknown class, or by completion
        for word, wanted in (("ProbTrace", True), ("ProbSum", False), ("ProbBands", False), ("ProbShare", False)):
            fix_uri = path_to_uri(os.path.join(PROB_DIR, f"model_fix_{word}.obs"))
            fix_text = "class Fix {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tvalue := %s->New();\n\t}\n}\n" % word
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": fix_uri, "languageId": "objeck", "version": 1, "text": fix_text}})
            found = c.diagnostics_for(fix_uri, timeout=30) or []
            span = {"start": {"line": 2, "character": 11}, "end": {"line": 2, "character": 11 + len(word)}}
            actions = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": fix_uri}, "range": span, "context": {"diagnostics": found}}, timeout=30)) or []
            offers = [a.get("title") for a in actions if "System.AI" in json.dumps(a)]
            log_result(f"the fix for an unknown {word} is {'offered' if wanted else 'not offered: it is @hidden'}",
                       bool(offers) == wanted, f"got {[a.get('title') for a in actions]}")
            c.notify("textDocument/didClose", {"textDocument": {"uri": fix_uri}})
    finally:
        c.close()

    # a model in a bundle: its function ended on the header's line, so a place in the body was in no function
    games_path = os.path.join(PROB_BUNDLE_DIR, "model_bundle.obs")
    with open(games_path, encoding="utf-8") as fh:
        games = fh.read()
    games_uri = path_to_uri(games_path)
    folder = path_to_uri(PROB_BUNDLE_DIR)
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        c.request("initialize", {"processId": os.getpid(), "rootUri": folder, "capabilities": {},
                                 "workspaceFolders": [{"uri": folder, "name": "ws_prob_bundle"}]}, timeout=90)
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": games_uri, "languageId": "objeck", "version": 1, "text": games}})
        diags = c.diagnostics_for(games_uri, timeout=90)
        log_result("a model in a bundle has no diagnostics", diags == [], f"{[d.get('message') for d in diags or []]}")
        items = completion_items(c.request("textDocument/completion", position_in(games, games_uri, "return thrown", 1, 9), timeout=30))
        names = {i["label"] for i in items}
        log_result("the body of a model in a bundle is offered its variable, sample and observe",
                   {"thrown", "sample", "observe"} <= names, f"got {sorted(names)[:12]}")
        hover = result_of(c.request("textDocument/hover", position_in(games, games_uri, "UniformInt(1, sides", 1, 15))) or {}
        value = markup_value(hover.get("contents")) or ""
        log_result("and hover there answers its parameter's type", "Int" in value, f"got {value[:80]!r}")
        lights = result_of(c.request("textDocument/documentHighlight", position_in(games, games_uri, "observe thrown", 1, 9))) or []
        log_result("and highlight finds each use of its variable", len(lights) == 3, f"got {[h['range']['start'] for h in lights]}")
    finally:
        c.close()

    check_mixed_bundles(obr, server_obe, apis_json, bin_dir)

    # formatting writes the syntax as it is written everywhere else
    messy = ("use System.AI;\n\nmodel   Coin( p : Float )~Bool{\nloaded:=sample Bernoulli( p );\n"
             "  chance := 0.5;\nif(loaded){\nchance:=0.9;\n};\nobserve true~Bernoulli(chance);\n return loaded;\n}\n\n"
             "model Weather ~ String {\n\treturn \"sun\";\n}\n\n"
             "class Main {\nfunction:Main(args:String[])~Nil{\npost:=infer Coin(0.2)using importance(100,1);\n"
             "post2 := infer   Coin( 0.3 )  using   enumerate( );\npost->Probability(true)->PrintLine();\npost2->Probability(true)->PrintLine();\n}\n}\n")
    tidy = ("use System.AI;\n\nmodel Coin(p : Float) ~ Bool {\n\tloaded := sample Bernoulli(p);\n"
            "\tchance := 0.5;\n\tif(loaded) {\n\t\tchance := 0.9;\n\t};\n\tobserve true ~ Bernoulli(chance);\n\treturn loaded;\n}\n\n"
            "model Weather ~ String {\n\treturn \"sun\";\n}\n\n"
            "class Main {\n\tfunction : Main(args : String[]) ~ Nil {\n\t\tpost := infer Coin(0.2) using importance(100, 1);\n"
            "\t\tpost2 := infer Coin(0.3) using enumerate();\n\t\tpost->Probability(true)->PrintLine();\n\t\tpost2->Probability(true)->PrintLine();\n\t}\n}\n")
    fmt_uri = path_to_uri(os.path.join(PROB_DIR, "model_format.obs"))
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        c.request("initialize", {"processId": os.getpid(), "rootUri": None, "capabilities": {}}, timeout=90)
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": fmt_uri, "languageId": "objeck", "version": 1, "text": messy}})
        edits = result_of(c.request("textDocument/formatting", {
            "textDocument": {"uri": fmt_uri}, "options": {"tabSize": 2, "insertSpaces": False}}, timeout=30)) or []
        # the formatter does not write the file's last newline
        formatted = apply_edits(messy, edits) if edits else None
        log_result("formatting lays out model, sample, observe and infer",
                   formatted is not None and formatted.rstrip("\n") == tidy.rstrip("\n"), f"got {formatted!r}")
        c.notify("textDocument/didChange", {"textDocument": {"uri": fmt_uri, "version": 2},
                                            "contentChanges": [{"text": tidy}]})
        edits = result_of(c.request("textDocument/formatting", {
            "textDocument": {"uri": fmt_uri}, "options": {"tabSize": 2, "insertSpaces": False}}, timeout=30)) or []
        again = apply_edits(tidy, edits) if edits else tidy
        log_result("and the result is what formatting leaves alone", again.rstrip("\n") == tidy.rstrip("\n"), f"got {again!r}")

        # an observe reads as a statement, which a parenthesized value after it spaced like a call does not:
        # the space the author wrote after the word stays (the parser takes both spellings the same way)
        messy2 = ("model Gauge(x : Float) ~ Float {\nobserve (x+1.0)~Normal(0.0,1.0);\nobserve(x+2.0)~Normal(0.0,1.0);\n"
                  "observe   (x*2.0)  ~  Normal(0.0,1.0);\nobserve x~Normal(0.0,1.0);\nreturn x;\n}\n")
        tidy2 = ("model Gauge(x : Float) ~ Float {\n\tobserve (x + 1.0) ~ Normal(0.0, 1.0);\n\tobserve(x + 2.0) ~ Normal(0.0, 1.0);\n"
                 "\tobserve (x * 2.0) ~ Normal(0.0, 1.0);\n\tobserve x ~ Normal(0.0, 1.0);\n\treturn x;\n}\n")
        c.notify("textDocument/didChange", {"textDocument": {"uri": fmt_uri, "version": 3},
                                            "contentChanges": [{"text": messy2}]})
        edits = result_of(c.request("textDocument/formatting", {
            "textDocument": {"uri": fmt_uri}, "options": {"tabSize": 2, "insertSpaces": False}}, timeout=30)) or []
        formatted2 = apply_edits(messy2, edits) if edits else None
        log_result("formatting keeps 'observe (value) ~' a statement, and 'observe(value)' as written",
                   formatted2 is not None and formatted2.rstrip("\n") == tidy2.rstrip("\n"), f"got {formatted2!r}")
        c.notify("textDocument/didChange", {"textDocument": {"uri": fmt_uri, "version": 4},
                                            "contentChanges": [{"text": tidy2}]})
        edits = result_of(c.request("textDocument/formatting", {
            "textDocument": {"uri": fmt_uri}, "options": {"tabSize": 2, "insertSpaces": False}}, timeout=30)) or []
        again2 = apply_edits(tidy2, edits) if edits else tidy2
        log_result("and that is left alone", again2.rstrip("\n") == tidy2.rstrip("\n"), f"got {again2!r}")
    finally:
        c.close()


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1

    bin_dir = os.path.abspath(sys.argv[1])
    server_dir = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 \
        else os.path.join(TESTS_DIR, "..", "server")
    server_dir = os.path.abspath(server_dir)

    exe = ".exe" if os.name == "nt" else ""
    obr = os.path.join(bin_dir, "obr" + exe)
    server_obe = os.path.join(server_dir, "objeck_lsp.obe")
    apis_json = os.path.join(server_dir, "objk_apis.json")

    for p in (obr, server_obe, apis_json):
        if not os.path.exists(p):
            print(f"Error: missing {p}")
            print("Build the server first: tools/lsp/server/build_server.sh")
            return 1

    if os.environ.get("LSP_TEST_ONLY") == "hardening":
        print("Objeck LSP hardening tests only")
        check_hardening(obr, server_obe, apis_json, bin_dir)
        print(f"\n  Results: {PASS} passed, {FAIL} failed")
        return 1 if FAIL else 0

    if os.environ.get("LSP_TEST_ONLY") == "probabilistic":
        print("Objeck LSP probabilistic-syntax tests only")
        check_probabilistic(obr, server_obe, apis_json, bin_dir)
        print(f"\n  Results: {PASS} passed, {FAIL} failed")
        return 1 if FAIL else 0

    probe_obs = os.path.join(TESTS_DIR, "lsp_probe.obs")
    with open(probe_obs, encoding="utf-8") as f:
        probe_text = f.read()
    probe_uri = path_to_uri(probe_obs)

    print("Objeck LSP regression tests")
    print(f"  server: {server_obe}")
    print(f"  bin:    {bin_dir}\n")

    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        # --- initialize -----------------------------------------------------
        # Offer both encodings: where a Char is a code point (Linux, macOS) the
        # server then answers in utf-32, which is exact there (#1216, #1226).
        resp = c.request("initialize", {
            "processId": os.getpid(),
            "rootUri": None,
            "capabilities": {"general": {"positionEncodings": ["utf-16", "utf-32"]},
                             "textDocument": {"documentSymbol": {
                                 "hierarchicalDocumentSymbolSupport": True}}},
        }, timeout=90)

        caps = (result_of(resp) or {}).get("capabilities")
        if caps is None:
            log_result("initialize returns capabilities", False, "no response")
            print("\n  Results: server did not initialize - aborting")
            return 1
        log_result("initialize returns capabilities", True)

        missing = [k for k in EXPECTED_CAPS if k not in caps]
        log_result("advertises all expected capabilities", not missing,
                   f"missing: {missing}")

        legend = caps.get("semanticTokensProvider", {}).get("legend", {})
        log_result("semantic tokens legend present",
                   bool(legend.get("tokenTypes")) and bool(legend.get("tokenModifiers")))

        # serverInfo: clients display this, and it is how a stale deployed
        # server gets noticed instead of silently answering old results.
        info = (result_of(resp) or {}).get("serverInfo") or {}
        log_result("reports serverInfo name and version",
                   bool(info.get("name")) and bool(info.get("version")),
                   f"got: {info}")

        # ...and it must be the CURRENT version. A note in server.obs asked for
        # a manual bump alongside version.h and was ignored through two
        # releases, leaving the server introducing itself as 2026.8.0. A
        # reminder nothing reads is not a reminder; this is what reads it.
        expected = None
        try:
            with open(os.path.join(REPO_ROOT, "core", "shared", "version.h"),
                      encoding="utf-8", errors="replace") as fh:
                m = re.search(r'VERSION_STRING\s+L"([0-9.]+)"', fh.read())
                expected = m.group(1) if m else None
        except OSError:
            pass
        log_result("serverInfo version matches core/shared/version.h",
                   expected is not None and info.get("version") == expected,
                   f"server said {info.get('version')!r}, version.h says {expected!r}")

        # The API index carries the release it was generated for (doc_json.obs
        # writes it; gen_json.sh takes the version), and the server warns the editor
        # when it differs. A stale stamp would warn every user, so it is gated the
        # same way as serverInfo above.
        try:
            with open(apis_json, encoding="utf-8") as fh:
                stamp = json.load(fh).get("version")
        except (OSError, ValueError):
            stamp = None
        log_result("objk_apis.json carries the current version stamp",
                   expected is not None and stamp == expected,
                   f"index says {stamp!r}, version.h says {expected!r} "
                   "(regenerate with tools/lsp/server/doc_json/gen_json.sh <version>, "
                   "or edit the top-level \"version\" in both objk_apis.json copies)")

        # codeActionProvider must name its kinds, otherwise clients cannot
        # filter them or route "Organize Imports" to the server.
        kinds = caps.get("codeActionProvider")
        kinds = kinds.get("codeActionKinds") if isinstance(kinds, dict) else None
        log_result("codeActionProvider declares codeActionKinds",
                   isinstance(kinds, list) and "quickfix" in kinds,
                   f"got: {kinds}")

        retrigger = caps.get("signatureHelpProvider", {}).get("retriggerCharacters")
        log_result("signatureHelp declares retriggerCharacters",
                   isinstance(retrigger, list) and len(retrigger) > 0,
                   f"got: {retrigger}")

        c.notify("initialized", {})

        # --- didOpen + diagnostics ------------------------------------------
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": probe_uri, "languageId": "objeck", "version": 1,
            "text": probe_text}})

        diags = c.diagnostics_for(probe_uri, timeout=90)
        if diags is None:
            log_result("publishDiagnostics for lsp_probe.obs", False, "none received")
        else:
            log_result("publishDiagnostics for lsp_probe.obs", True)
            log_result("clean fixture produces no diagnostics", not diags,
                       f"{len(diags)}: {[d.get('message') for d in diags[:3]]}")

        def at(needle, occurrence=1, offset=0):
            line, char = find_pos(probe_text, needle, occurrence, offset)
            return {"textDocument": {"uri": probe_uri},
                    "position": {"line": line, "character": char}}

        circle_decl = at("circle := Circle", 1, 1)
        describe_call = at("Describe(circle)", 1, 2)

        # --- navigation ------------------------------------------------------
        log_result("textDocument/definition",
                   non_empty(c.request("textDocument/definition", describe_call)))
        log_result("textDocument/typeDefinition",
                   non_empty(c.request("textDocument/typeDefinition", circle_decl)))
        log_result("textDocument/declaration",
                   non_empty(c.request("textDocument/declaration", describe_call)))
        log_result("textDocument/references",
                   non_empty(c.request("textDocument/references", dict(
                       describe_call, context={"includeDeclaration": True}))))
        log_result("textDocument/hover",
                   non_empty(c.request("textDocument/hover", circle_decl)))
        log_result("textDocument/documentHighlight",
                   non_empty(c.request("textDocument/documentHighlight", circle_decl)))
        log_result("textDocument/implementation", non_empty(c.request(
            "textDocument/implementation", at("interface Drawable", 1, 10))))

        # --- symbols ---------------------------------------------------------
        syms = result_of(c.request("textDocument/documentSymbol",
                                   {"textDocument": {"uri": probe_uri}}))
        names = json.dumps(syms) if syms else ""
        log_result("documentSymbol lists Circle and Describe",
                   bool(syms) and "Circle" in names and "Describe" in names,
                   f"got: {names[:120]}")
        log_result("workspace/symbol",
                   non_empty(c.request("workspace/symbol", {"query": "Circle"})))

        # --- editing ---------------------------------------------------------
        log_result("textDocument/completion", non_empty(c.request(
            "textDocument/completion",
            dict(at("circle->GetArea", 1, 8),
                 context={"triggerKind": 2, "triggerCharacter": ">"}))))
        fmt = result_of(c.request(
            "textDocument/formatting",
            {"textDocument": {"uri": probe_uri},
             "options": {"tabSize": 4, "insertSpaces": False}}))
        log_result("textDocument/formatting", bool(fmt))
        check_formatting_applies(fmt, probe_text, "lsp_probe.obs")
        check_formatting_literals(c)
        check_escaped_text(c)
        check_mixed_logic_hint(c)
        check_formatting_unterminated(c)
        log_result("textDocument/foldingRange", non_empty(c.request(
            "textDocument/foldingRange", {"textDocument": {"uri": probe_uri}})))
        log_result("textDocument/selectionRange", non_empty(c.request(
            "textDocument/selectionRange",
            {"textDocument": {"uri": probe_uri},
             "positions": [circle_decl["position"]]})))

        # Several positions: each answer is its own chain. Each was chained onto
        # the previous position's, because a loop-body local was declared but not
        # assigned and so kept its last value.
        first_pos = at("return 3.14159")["position"]
        second_pos = at("return @side * @side")["position"]
        chains = result_of(c.request("textDocument/selectionRange", {
            "textDocument": {"uri": probe_uri}, "positions": [first_pos, second_pos]})) or []

        def holds(rng, pos):
            return ((rng["start"]["line"], rng["start"]["character"]) <= (pos["line"], pos["character"])
                    <= (rng["end"]["line"], rng["end"]["character"]))

        def chain_ok(node, pos):
            while node:
                if not holds(node["range"], pos):
                    return False
                node = node.get("parent")
            return True
        log_result("selectionRange answers each position with its own chain",
                   len(chains) == 2 and chain_ok(chains[0], first_pos) and chain_ok(chains[1], second_pos),
                   f"got {len(chains)} chains")
        hints_resp = c.request(
            "textDocument/inlayHint",
            {"textDocument": {"uri": probe_uri},
             "range": {"start": {"line": 0, "character": 0},
                       "end": {"line": probe_text.count("\n"), "character": 0}}})
        log_result("textDocument/inlayHint", non_empty(hints_resp))

        # SHAPE, not just presence. The server wrapped the coordinates in a
        # "start" object -- InlayHint.position is a Position, not a Range -- so
        # every client dropped every hint while a non-empty check still passed.
        hints = result_of(hints_resp) or []
        first = hints[0] if isinstance(hints, list) and hints else {}
        pos = first.get("position") if isinstance(first, dict) else None
        log_result("inlayHint position is a Position, not a Range",
                   isinstance(pos, dict) and "line" in pos and "character" in pos
                   and "start" not in pos,
                   f"got: {pos}")

        # --- codeAction without context.only ---------------------------------
        # LSP makes context.only OPTIONAL, and VS Code omits it for an ordinary
        # lightbulb. The handler used to REQUIRE it -- and require an array of
        # exactly one -- so the common request returned null and quick fixes were
        # unreachable from the editor while codeActionProvider was advertised.
        ca_obs = os.path.join(TESTS_DIR, "lsp_codeaction.obs")
        with open(ca_obs, encoding="utf-8") as fh:
            ca_text = fh.read()
        ca_uri = path_to_uri(ca_obs)
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": ca_uri, "languageId": "objeck", "version": 1, "text": ca_text}})
        ca_diags = c.diagnostics_for(ca_uri, timeout=60) or []
        undefined = next((d for d in ca_diags
                          if str(d.get("message", "")).startswith("Undefined class")), None)
        log_result("fixture reports an Undefined class diagnostic",
                   undefined is not None, f"got: {[d.get('message') for d in ca_diags]}")
        if undefined:
            fixes = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": ca_uri},
                "range": undefined["range"],
                "context": {"diagnostics": [undefined]},   # no "only": the VS Code shape
            }))
            # The assertion is that the handler RAN: it now returns an array
            # (possibly empty) where it used to leave 'response' unassigned and
            # answer JSON null. Whether a fix is offered additionally depends on
            # the class-to-bundle index resolving the name, which this gate does
            # not control -- asserting on a fix would test that instead.
            log_result("codeAction runs when context.only is absent",
                       isinstance(fixes, list),
                       f"got: {fixes!r} (None means the null-answering path)")

            # A restriction that includes quickfix must still work.
            fixes_only = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": ca_uri},
                "range": undefined["range"],
                "context": {"diagnostics": [undefined], "only": ["quickfix"]},
            }))
            log_result("codeAction still honours an explicit quickfix filter",
                       isinstance(fixes_only, list), f"got: {fixes_only!r}")

            # ...and a filter that excludes quickfix must NOT be served.
            fixes_other = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": ca_uri},
                "range": undefined["range"],
                "context": {"diagnostics": [undefined], "only": ["refactor.extract"]},
            }))
            log_result("codeAction declines a filter that excludes quickfix",
                       fixes_other is None, f"got: {fixes_other!r}")

        # --- what the quick fix actually PRODUCES (#1055) --------------------
        # The case above asserts only that the handler ran. The fixtures below
        # assert what it PRODUCES, for both declaration styles.
        #
        # `v := Vector->New()` used to yield no fixes at all, so the applied
        # edits -- a 'use' insert, a variable qualification, a generated build
        # file -- had no coverage in the commonest style, which is how #1052
        # shipped a fix naming the wrong bundle for twenty-two class names. Two
        # things were wrong (#1057): the class name was taken from between the
        # FIRST and LAST quote of the message, which mangles the inferred
        # form's message because it carries a bundle hint with more quotes in
        # it; and an inferred local has no symbol-table entry to match, because
        # the entry is created during type inference and analysis aborts on this
        # very undefined class.
        def fix_titles(obs_name):
            obs = os.path.join(TESTS_DIR, obs_name)
            with open(obs, encoding="utf-8") as fh:
                text = fh.read()
            uri = path_to_uri(obs)
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
            diags = c.diagnostics_for(uri, timeout=60) or []
            undef = next((d for d in diags
                          if str(d.get("message", "")).startswith("Undefined class")), None)
            if undef is None:
                return None, [d.get("message") for d in diags]
            got = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": uri},
                "range": undef["range"],
                "context": {"diagnostics": [undef]},
            })) or []
            return [f.get("title", "") for f in got if isinstance(f, dict)], None

        def qualify_edit(obs_name):
            """Where a 'Fully qualify' fix would insert, and the source line.

            Returns (line, character, inserted_text, source_line) or None. The
            fix bundles the build-file creation edit when no build.json exists,
            so the qualifier is picked out as the short single-line insert
            ending in a dot.
            """
            obs = os.path.join(TESTS_DIR, obs_name)
            with open(obs, encoding="utf-8") as fh:
                text = fh.read()
            lines = text.split("\n")
            uri = path_to_uri(obs)
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
            diags = c.diagnostics_for(uri, timeout=60) or []
            undef = next((d for d in diags
                          if str(d.get("message", "")).startswith("Undefined class")), None)
            if undef is None:
                return None
            got = result_of(c.request("textDocument/codeAction", {
                "textDocument": {"uri": uri},
                "range": undef["range"],
                "context": {"diagnostics": [undef]},
            })) or []
            for f in got:
                if not isinstance(f, dict) or not str(f.get("title", "")).startswith("Fully qualify"):
                    continue
                for change in f.get("edit", {}).get("documentChanges", []):
                    if not isinstance(change, dict):
                        continue
                    for e in change.get("edits", []) or []:
                        rng = e.get("range", {}).get("start", {})
                        new_text = e.get("newText", "")
                        if "line" not in rng or "\n" in new_text or not new_text.endswith("."):
                            continue
                        ln = rng["line"]
                        src = lines[ln] if ln < len(lines) else ""
                        return ln, rng.get("character"), new_text, src
            return None

        titles, why = fix_titles("lsp_codeaction_declared.obs")
        log_result("a declared undefined class reports its diagnostic",
                   titles is not None, f"diagnostics: {why}")
        if titles is not None:
            log_result("the quick fix names the bundle that resolves the class",
                       any("use Collection;" in t for t in titles), f"titles: {titles}")
            log_result("and offers to qualify the variable with it",
                       any("Collection.Vector" in t for t in titles), f"titles: {titles}")

        # --- what the edits and messages carry is plain text (#1213) ---------
        # The server pre-escaped these before a serializer that escapes on its
        # own, so the 'use' fix inserted a literal backslash-r-backslash-n into
        # the user's file and multi-line diagnostics showed literal escapes.
        obs = os.path.join(TESTS_DIR, "lsp_codeaction.obs")
        with open(obs, encoding="utf-8") as fh:
            text = fh.read()
        uri = path_to_uri(obs)
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
        diags = c.diagnostics_for(uri, timeout=60) or []
        log_result("diagnostic messages carry no literal escapes",
                   bool(diags) and not any(chr(92) in str(d.get("message", "")) for d in diags),
                   f"messages: {[d.get('message') for d in diags][:3]}")
        undef = next((d for d in diags
                      if str(d.get("message", "")).startswith("Undefined class")), None)
        use_texts = []
        if undef is not None:
            for f in result_of(c.request("textDocument/codeAction", {
                    "textDocument": {"uri": uri}, "range": undef["range"],
                    "context": {"diagnostics": [undef]}})) or []:
                if isinstance(f, dict) and "use Collection;" in str(f.get("title", "")):
                    for change in f.get("edit", {}).get("documentChanges", []):
                        for e in (change.get("edits", []) if isinstance(change, dict) else []):
                            if str(e.get("newText", "")).startswith("use "):
                                use_texts.append(e["newText"])
        log_result("the 'use' fix inserts a real line break",
                   bool(use_texts) and all(t.endswith("\n") and chr(92) not in t for t in use_texts),
                   f"newText: {use_texts!r}")

        # With no workspace folder the build file goes beside the document. It
        # was 'file:////build.json' -- the root of the file system -- because a
        # null rootUri configured a folder at '', and the path was lowercased.
        creates = []
        if undef is not None:
            for f in result_of(c.request("textDocument/codeAction", {
                    "textDocument": {"uri": uri}, "range": undef["range"],
                    "context": {"diagnostics": [undef]}})) or []:
                for change in (f.get("edit", {}).get("documentChanges", []) if isinstance(f, dict) else []):
                    if isinstance(change, dict) and change.get("kind") == "create":
                        creates.append(change.get("uri"))
        want = path_to_uri(TESTS_DIR) + "/build.json"
        log_result("a quick fix outside any folder creates build.json beside the file",
                   bool(creates) and all(u == want for u in creates), f"{set(creates)} vs {want}")

        # --- the same, for an inferred-type local (#1057) --------------------
        # `:=` is the dominant style in this codebase -- the examples, the
        # libraries and the regression suite are written almost entirely with
        # it -- so a quick fix that only worked for an explicit declaration was
        # effectively unavailable.
        inf_titles, inf_why = fix_titles("lsp_codeaction.obs")
        log_result("an inferred-type local reports its diagnostic",
                   inf_titles is not None, f"diagnostics: {inf_why}")
        if inf_titles is not None:
            log_result("an inferred-type local is offered the 'use' fix",
                       any("use Collection;" in t for t in inf_titles),
                       f"titles: {inf_titles}")
            log_result("and is offered the qualification too",
                       any("Collection.Vector" in t for t in inf_titles),
                       f"titles: {inf_titles}")

        # The assertion that matters: the qualifier must be inserted
        # immediately before the CLASS token, or applying the fix produces code
        # that still does not compile -- which is what #1052 was. The inferred
        # form's position comes from the diagnostic's own range, and only half
        # of these diagnostics are anchored on the class across other shapes,
        # so this pins the anchoring rather than trusting it.
        for fixture in ("lsp_codeaction.obs", "lsp_codeaction_declared.obs"):
            spot = qualify_edit(fixture)
            if spot is None:
                log_result(f"{fixture}: a qualification edit is offered", False, "none found")
                continue
            ln, char, new_text, src = spot
            after = src[char:] if char is not None else ""
            log_result(f"{fixture}: the qualifier lands on the class token",
                       after.startswith("Vector"),
                       f"line {ln} char {char} inserts {new_text!r} before {after[:24]!r}")
            applied = src[:char] + new_text + src[char:]
            log_result(f"{fixture}: applying it qualifies the class",
                       "Collection.Vector" in applied, f"would read: {applied.strip()!r}")

        # --- every shape, including the ones that must be DECLINED (#1057) ---
        # The gate that stops the inferred-type fallback firing where the
        # diagnostic is not on the class token is the part a later change drops
        # silently, so it is asserted directly. Two of this fixture's ten
        # diagnostics sit on a method name and on a `return` line; offering a
        # qualifier there would insert "Collection." in front of them and leave
        # the program still not compiling.
        def all_qualify_edits(obs_name):
            obs = os.path.join(TESTS_DIR, obs_name)
            with open(obs, encoding="utf-8") as fh:
                text = fh.read()
            lines = text.split("\n")
            uri = path_to_uri(obs)
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri, "languageId": "objeck", "version": 1, "text": text}})
            diags = c.diagnostics_for(uri, timeout=60) or []
            undefs = [d for d in diags
                      if str(d.get("message", "")).startswith("Undefined class")]
            out = []
            for d in undefs:
                got = result_of(c.request("textDocument/codeAction", {
                    "textDocument": {"uri": uri},
                    "range": d["range"],
                    "context": {"diagnostics": [d]},
                })) or []
                spot = None
                for f in got:
                    if not isinstance(f, dict) or not str(f.get("title", "")).startswith("Fully qualify"):
                        continue
                    for change in f.get("edit", {}).get("documentChanges", []):
                        if not isinstance(change, dict):
                            continue
                        for e in change.get("edits", []) or []:
                            rng = e.get("range", {}).get("start", {})
                            new_text = e.get("newText", "")
                            if "line" not in rng or "\n" in new_text or not new_text.endswith("."):
                                continue
                            spot = (rng["line"], rng.get("character"), new_text)
                out.append((d["range"]["start"], spot, lines))
            return out

        shapes = all_qualify_edits("lsp_codeaction_shapes.obs")
        log_result("every shape reports its undefined class",
                   len(shapes) >= 8, f"{len(shapes)} diagnostics")

        misplaced = []
        declined = 0
        for start, spot, lines in shapes:
            if spot is None:
                declined += 1
                continue
            ln, char, new_text = spot
            src = lines[ln] if ln < len(lines) else ""
            if not src[char:].startswith("Vector"):
                misplaced.append((ln, char, src.strip()))
        log_result("no qualifier is offered anywhere but on the class token",
                   not misplaced, f"misplaced: {misplaced}")
        log_result("the shapes that cannot be served offer no qualification",
                   declined >= 2, f"{declined} declined of {len(shapes)}")

        # --- a name defined in several bundles (#1052) -----------------------
        # Offering one of them is the old behaviour, and it looked correct.
        amb_titles, amb_why = fix_titles("lsp_codeaction_ambiguous.obs")
        log_result("an ambiguous undefined class reports its diagnostic",
                   amb_titles is not None, f"diagnostics: {amb_why}")
        if amb_titles:
            log_result("a name defined in two bundles offers a fix for each",
                       any("API.Inference" in t for t in amb_titles)
                       and any("Data.JSON.RPC" in t for t in amb_titles),
                       f"titles: {amb_titles}")
            log_result("and those fixes are distinguishable",
                       len(amb_titles) == len(set(amb_titles)) and len(amb_titles) > 1,
                       f"titles: {amb_titles}")

        log_result("textDocument/semanticTokens/full", non_empty(c.request(
            "textDocument/semanticTokens/full", {"textDocument": {"uri": probe_uri}})))

        # --- hierarchies -----------------------------------------------------
        # Ask on Describe's declaration, which is the SECOND method of its
        # class on purpose: method ranges used to overrun onto the next
        # declaration, so any position past the first method resolved to the
        # first one. Asserting the name, not just non-empty, is what catches it.
        item = result_of(c.request("textDocument/prepareCallHierarchy",
                                   position_in(probe_text, probe_uri,
                                               "function : Describe", 1, 12)))
        ch_item = (item[0] if isinstance(item, list) else item) if item else None
        log_result("prepareCallHierarchy resolves the method under the cursor",
                   bool(ch_item) and ch_item.get("name") == "Describe",
                   f"got: {ch_item.get('name') if ch_item else None}")

        if ch_item:
            inc = result_of(c.request("callHierarchy/incomingCalls",
                                      {"item": ch_item}))
            callers = [i.get("from", {}).get("name") for i in inc] if inc else []
            log_result("callHierarchy/incomingCalls finds the caller",
                       "Main" in callers, f"got: {callers}")

            out = result_of(c.request("callHierarchy/outgoingCalls",
                                      {"item": ch_item}))
            callees = [o.get("to", {}).get("name") for o in out] if out else []
            log_result("callHierarchy/outgoingCalls finds the callees",
                       {"GetName", "GetArea", "Draw"} <= set(callees),
                       f"got: {callees}")

        # --- rename ----------------------------------------------------------
        ren = result_of(c.request("textDocument/rename",
                                  dict(at("circle := Circle"), newName="disc")))
        ren_edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
        log_result("textDocument/rename edits every occurrence",
                   len(ren_edits) >= 2, f"got {len(ren_edits)} edits")

        # --- nil-safe operators ('?->' / '??') --------------------------------
        # They desugar to synthesized Try()/Otherwise() calls whose method-name
        # position aliases the receiver variable; LocateExpression used to
        # resolve the receiver to the phantom method, so rename / declaration /
        # references at the use site all returned null.
        ns_obs = os.path.join(TESTS_DIR, "test_nil_safe.obs")
        with open(ns_obs, encoding="utf-8") as f:
            ns_text = f.read()
        ns_uri = path_to_uri(ns_obs)
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": ns_uri, "languageId": "objeck", "version": 1,
            "text": ns_text}})
        c.diagnostics_for(ns_uri, timeout=60)

        ns_use = position_in(ns_text, ns_uri, "b?->", 1, 0)
        ren = result_of(c.request("textDocument/rename",
                                  dict(ns_use, newName="dog")))
        ren_edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
        log_result("rename at a '?->' use edits declaration and uses",
                   len(ren_edits) == 3, f"got: {ren}")

        decl = result_of(c.request("textDocument/declaration", ns_use))
        decl_line = (decl or {}).get("range", {}).get("start", {}).get("line", -1)
        b_decl_line, _ = find_pos(ns_text, "b := ")
        log_result("declaration at a '?->' use jumps to the declaration",
                   decl_line == b_decl_line, f"got: {decl}")

        log_result("references at a '?->' use finds all three",
                   len(result_of(c.request("textDocument/references", dict(
                       ns_use, context={"includeDeclaration": True}))) or []) == 3)

        # bare '??' (no '?->') takes a different parser branch: the receiver
        # variable itself becomes the synthesized Otherwise() call's receiver
        bare_use = position_in(ns_text, ns_uri, "b ?? ", 1, 0)
        ren = result_of(c.request("textDocument/rename",
                                  dict(bare_use, newName="dog")))
        ren_edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
        log_result("rename at a bare '??' use edits all occurrences",
                   len(ren_edits) >= 2, f"got: {ren}")
        decl = result_of(c.request("textDocument/declaration", bare_use))
        decl_line = (decl or {}).get("range", {}).get("start", {}).get("line", -1)
        log_result("declaration at a bare '??' use jumps to the declaration",
                   decl_line == b_decl_line, f"got: {decl}")

        # rename a receiver used by method-call STATEMENTS on a generic
        # collection. Reported against programs/tests/prgm99.obs: renaming the
        # declaration updated the declaration and the trailing Each() call but
        # left the three Insert() statements on the old name, so the rename
        # produced source that no longer compiles.
        #
        # Both classes in the fixture are identical apart from boxing: the
        # IntRef-keyed map boxes its int literal arguments, the String-keyed one
        # does not. Asserting them separately says WHICH layer is wrong rather
        # than just that something is.
        gm_obs = os.path.join(TESTS_DIR, "test_generic_map.obs")
        with open(gm_obs, encoding="utf-8") as f:
            gm_text = f.read()
        gm_uri = path_to_uri(gm_obs)
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": gm_uri, "languageId": "objeck", "version": 1,
            "text": gm_text}})
        c.diagnostics_for(gm_uri, timeout=60)

        # 5 occurrences each: declaration + 3 Insert receivers + 1 Each receiver
        for var, needle, note in (("boxed", "boxed := Map", "boxed (IntRef keys)"),
                                  ("plain", "plain := Map", "plain (String keys)")):
            decl_pos = position_in(gm_text, gm_uri, needle)
            ren = result_of(c.request("textDocument/rename",
                                      dict(decl_pos, newName="renamed")))
            edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
            lines = sorted({e["range"]["start"]["line"] for e in edits})
            log_result(f"rename edits every receiver — {note}",
                       len(edits) == 5,
                       f"got {len(edits)} edits on lines {lines}; "
                       f"missing Insert receivers leaves uncompilable source")

        # renaming from a USE (an Insert receiver) must reach the declaration
        # and the siblings too, not just the line under the cursor
        use_pos = position_in(gm_text, gm_uri, "boxed->Insert(3")
        ren = result_of(c.request("textDocument/rename",
                                  dict(use_pos, newName="renamed")))
        edits = (ren or {}).get("documentChanges", [{}])[0].get("edits", [])
        log_result("rename from an Insert receiver edits all 5 occurrences",
                   len(edits) == 5, f"got {len(edits)} edits")

        # references must agree with rename — they share GetExpressionsCalls(),
        # so a miss in one is a miss in the other
        refs = result_of(c.request("textDocument/references", dict(
            position_in(gm_text, gm_uri, "boxed := Map"),
            context={"includeDeclaration": True}))) or []
        log_result("references finds the same 5 occurrences rename does",
                   len(refs) == 5, f"got {len(refs)}")

        # chained user-defined call: LocateExpression's chain descent must
        # resolve the SECOND call's method name (plain chains, not just nil-safe)
        chain_pos = position_in(ns_text, ns_uri, "Get();", 1, 1)
        decl = result_of(c.request("textDocument/declaration", chain_pos))
        get_line, _ = find_pos(ns_text, "method : public : Get()")
        decl_line = (decl or {}).get("range", {}).get("start", {}).get("line", -1)
        log_result("declaration on a chained call resolves the chained method",
                   decl_line == get_line, f"got: {decl}")

        check_completion_docs(c, caps, probe_text, probe_uri)
        check_enum_docs(c, apis_json)
        check_rename_and_organize(c, probe_text, probe_uri)
        check_editor_features(c, caps)
        check_document_symbol_tree(c, probe_text, probe_uri)
        check_tokens_lens_links(c, caps, probe_text, probe_uri)
        check_large_real_file(c)
        check_text_encoding(c, caps)
        check_clamped_positions(c)
        check_batching(c)
    finally:
        c.close()

    check_jsonrpc_conformance(obr, server_obe, apis_json, bin_dir)
    check_hardening(obr, server_obe, apis_json, bin_dir)
    check_multi_root(obr, server_obe, apis_json, bin_dir)
    check_will_rename(obr, server_obe, apis_json, bin_dir)
    check_probabilistic(obr, server_obe, apis_json, bin_dir)
    check_program_reuse(obr, server_obe, apis_json, bin_dir)
    check_other_folder_kept(obr, server_obe, apis_json, bin_dir)
    check_library_cache_invalidation(obr, server_obe, apis_json, bin_dir)
    check_fatal_library(obr, server_obe, apis_json, bin_dir)
    check_unlinked_bundle_hint(obr, server_obe, apis_json, bin_dir)
    check_stdio_sessions(obr, server_obe, apis_json, bin_dir)
    check_progress_and_log(obr, server_obe, apis_json, bin_dir)
    check_pull_diagnostics(obr, server_obe, apis_json, bin_dir)
    check_inline_completion(obr, server_obe, apis_json, bin_dir)
    check_utf16_only_client(obr, server_obe, apis_json, bin_dir)
    check_analyzer_enum_items(obr, server_obe, apis_json, bin_dir)

    # --- rootUri-only session (Kate/ecode-style clients) -----------------------
    # No workspaceFolders at all: the rootUri fallback must configure the
    # workspace and the watched-files handler must stay alive.
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        # ...and a client that renders only plain text (#1228)
        resp = c.request("initialize", {
            "processId": os.getpid(), "rootUri": path_to_uri(TESTS_DIR),
            "capabilities": {"textDocument": {"hover": {"contentFormat": ["plaintext"]},
                                              "rename": {"prepareSupport": True}}},
        }, timeout=90)
        rename_cap = ((result_of(resp) or {}).get("capabilities") or {}).get("renameProvider")
        log_result("a client with prepareSupport is offered prepareRename",
                   rename_cap == {"prepareProvider": True}, f"got: {rename_cap!r}")
        log_result("initialize with rootUri only (no workspaceFolders)",
                   bool((result_of(resp) or {}).get("capabilities")))
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": probe_uri, "languageId": "objeck", "version": 1,
            "text": probe_text}})
        c.diagnostics_for(probe_uri, timeout=60)
        c.notify("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": path_to_uri(TESTS_DIR) + "/build.json", "type": 2}]})
        hover = c.request("textDocument/hover",
                          position_in(probe_text, probe_uri, "circle := Circle", 1, 1))
        log_result("rootUri-only session survives didChangeWatchedFiles",
                   non_empty(hover) and c.proc.poll() is None)
        flat = result_of(c.request("textDocument/documentSymbol",
                                   {"textDocument": {"uri": probe_uri}})) or []
        log_result("a client without hierarchical support gets SymbolInformation[]",
                   bool(flat) and all("location" in s and "children" not in s for s in flat),
                   f"got: {json.dumps(flat)[:160]}")
        contents = (result_of(hover) or {}).get("contents")
        log_result("a plain-text client gets plain-text hover",
                   isinstance(contents, dict) and contents.get("kind") == "plaintext",
                   f"got: {contents!r}"[:200])
    finally:
        c.close()

    # --- no-workspace session ---------------------------------------------------
    # rootUri null and no folders: nothing configures build.json, so the
    # watched-files handler must hit the Nil guard instead of dying on
    # String->Append(Nil) while logging the (unset) config path.
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        resp = c.request("initialize", {
            "processId": os.getpid(), "rootUri": None, "capabilities": {},
        }, timeout=90)
        log_result("initialize with no workspace at all",
                   bool((result_of(resp) or {}).get("capabilities")))
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": probe_uri, "languageId": "objeck", "version": 1,
            "text": probe_text}})
        c.diagnostics_for(probe_uri, timeout=60)
        c.notify("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": path_to_uri(TESTS_DIR) + "/build.json", "type": 1}]})
        alive = non_empty(c.request("textDocument/hover",
                                    position_in(probe_text, probe_uri,
                                                "circle := Circle", 1, 1)))
        log_result("no-workspace session survives didChangeWatchedFiles (Nil guard)",
                   alive and c.proc.poll() is None)
    finally:
        c.close()

    # --- Sublime-style session -------------------------------------------------
    # Sublime passes workspaceFolders WITHOUT the workspace.configuration
    # capability and later fires workspace/didChangeWatchedFiles (e.g. after an
    # external compile). The server used to skip ProcessConfiguration for such
    # clients, leaving the build.json path Nil, and the watched-files handler
    # then died interpolating it (String->Append(Nil)).
    sublime_ws = path_to_uri(TESTS_DIR)
    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        resp = c.request("initialize", {
            "processId": os.getpid(), "rootUri": sublime_ws,
            "capabilities": {},   # no workspace.configuration, like Sublime
            "workspaceFolders": [{"uri": sublime_ws, "name": "tests"}],
        }, timeout=90)
        log_result("initialize without workspace.configuration capability",
                   bool((result_of(resp) or {}).get("capabilities")))
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": probe_uri, "languageId": "objeck", "version": 1,
            "text": probe_text}})
        c.diagnostics_for(probe_uri, timeout=60)
        # the notification that used to kill the server
        c.notify("workspace/didChangeWatchedFiles", {"changes": [
            {"uri": sublime_ws + "/whatever.obe", "type": 1}]})
        alive = non_empty(c.request("textDocument/hover",
                                    position_in(probe_text, probe_uri,
                                                "circle := Circle", 1, 1)))
        log_result("server survives didChangeWatchedFiles (Sublime scenario)",
                   alive and c.proc.poll() is None)
    finally:
        c.close()

    # --- workspace mode ------------------------------------------------------
    # Separate session: build.json handling is independent of the handlers above.
    ws_uri = path_to_uri(WS_DIR)
    main_obs = os.path.join(WS_DIR, "main.obs")
    with open(main_obs, encoding="utf-8") as f:
        main_text = f.read()
    main_uri = path_to_uri(main_obs)

    c = LspClient(obr, server_obe, apis_json, bin_dir)
    try:
        # ProcessConfiguration (which loads build.json) runs whenever the
        # client passes workspace folders (or a rootUri); the old
        # workspace.configuration gate broke Sublime and is gone.
        resp = c.request("initialize", {
            "processId": os.getpid(), "rootUri": ws_uri,
            "capabilities": {"workspace": {"configuration": True}},
            "workspaceFolders": [{"uri": ws_uri, "name": "ws_lsp_features"}],
            # the VS Code client names its run command (#1235)
            "initializationOptions": {"runCommand": "objeck.runProgram"},
        }, timeout=90)
        log_result("workspace mode initializes",
                   bool((result_of(resp) or {}).get("capabilities")))
        c.notify("initialized", {})
        c.notify("textDocument/didOpen", {"textDocument": {
            "uri": main_uri, "languageId": "objeck", "version": 1,
            "text": main_text}})
        diags = c.diagnostics_for(main_uri, timeout=90)
        log_result("multi-file workspace resolves cross-file types",
                   diags is not None and not [d for d in diags
                                              if d.get("severity") == 1],
                   f"{diags}")

        # the Run lens builds the folder's program, with the client's command
        lenses = result_of(c.request("textDocument/codeLens", {"textDocument": {"uri": main_uri}})) or []
        command = (lenses[0] if lenses else {}).get("command") or {}
        run = (command.get("arguments") or [{}])[0]
        log_result("the Run lens invokes the client's command",
                   command.get("command") == "objeck.runProgram" and command.get("title") == "Run",
                   f"got: {command}")
        log_result("with the folder's build.json files, libraries and directory",
                   run.get("obc") == ["-src", "shapes.obs,animals.obs,main.obs", "-lib", "gen_collect",
                                      "-dest", "main.obe"]
                   and run.get("obr") == ["main.obe"]
                   and os.path.normcase(os.path.abspath(run.get("cwd", ""))) == os.path.normcase(WS_DIR),
                   f"got: {run}")
    finally:
        c.close()

    summary = f"\n  Results: {PASS} passed, {FAIL} failed"
    if KNOWN:
        summary += f", {KNOWN} known-broken"
    print(summary)
    return 1 if FAIL else 0


if __name__ == "__main__":
    sys.exit(main())
