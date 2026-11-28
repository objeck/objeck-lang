#!/usr/bin/env python3
"""
test_verify_wrappers.py -- run the REAL judge call path of verify_platform.sh and
verify_platform.cmd, not their source text (R4-S4-1).

The regression step of each wrapper is cut out of the checked-in script (verify_platform.sh's
regression() function, verify_platform.cmd's :regression_result and :record subroutines) and
run in a scratch tree against fixture logs, with and without a baseline manifest, with a
passing log, an all-skipped log, and a log missing a test the baseline names. The scratch
tree lives under a directory whose name contains spaces and parentheses (a Windows checkout path).

verify_platform.sh runs under `set -u` and, with no baseline checked in (the state of this
pin), builds an empty argument array; on macOS's bash 3.2 expanding that is an
"unbound variable" error. This test cannot make bash 3.2 appear on Linux; see
tools/cicd/test_bash32_arrays.sh, which also runs on the Mac.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
# the bash that runs the wrapper step: TEST_BASH (an absolute path; test_bash32_arrays.sh passes the one that
# runs it) or the first on PATH. REQUIRE_BASH_32=1 makes the test fail unless it is bash 3.x.
BASH_EXE = os.environ.get("TEST_BASH") or shutil.which("bash")
PASS_LOG = ("Running: alpha...\n  PASS\nRunning: beta...\n  PASS\n"
            "========================================\n"
            "  Results: 2 passed, 0 skipped, 0 failed\n"
            "========================================\n")
ALL_SKIP_LOG = ("Running: alpha...\n  SKIP\nRunning: beta...\n  SKIP\n"
                "========================================\n"
                "  Results: 0 passed, 2 skipped, 0 failed\n"
                "========================================\n")
MISSING_LOG = ("Running: alpha...\n  PASS\n"
               "========================================\n"
               "  Results: 1 passed, 0 skipped, 0 failed\n"
               "========================================\n")


def sh_format(log):
    return (log.replace("  PASS", "  [PASS] (1s)")
               .replace("  SKIP", "  [SKIP] SKIP: fixture"))


def extract(path, start, stop_re, inclusive=False):
    with open(path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    i = next(n for n, l in enumerate(lines) if l.startswith(start))
    j = next(n for n in range(i + 1, len(lines)) if re.match(stop_re, lines[n]))
    return "\n".join(lines[i:j + 1 if inclusive else j]) + "\n"


class Base:
    PLATFORM = None

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="verify wrappers ")
        self.root = os.path.join(self.tmp.name, "check out (x)")
        cicd = os.path.join(self.root, "tools", "cicd")
        os.makedirs(cicd)
        for n in ("gate_manifest.py", "skip_allowlist.json"):
            shutil.copy(os.path.join(HERE, n), cicd)
        self.out = os.path.join(self.tmp.name, "out dir")
        os.makedirs(self.out)
        self.baseline = os.path.join(cicd, "gate_baselines", self.PLATFORM + ".json")

    def tearDown(self):
        self.tmp.cleanup()

    def make_baseline(self):
        """A baseline is a manifest the judge wrote from a good run of the same platform and mode."""
        os.makedirs(os.path.dirname(self.baseline), exist_ok=True)
        p = os.path.join(self.out, "seed.log")
        with open(p, "w") as f:
            f.write(self.fmt(PASS_LOG))
        r = subprocess.run([sys.executable, os.path.join(self.root, "tools", "cicd", "gate_manifest.py"), "judge",
                            "--log", p, "--exit-code", "0", "--platform", self.PLATFORM, "--mode", "default",
                            "--out", self.baseline], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def check(self, log, baseline, want_pass, needle):
        """The wrapper must record the verdict AND the judge's own text (in the log it appends it to)
        must name why: an empty result or a harness that died proves nothing."""
        if baseline:
            self.make_baseline()
        res = self.run_wrapper(self.fmt(log))
        self.assertIn("regression=PASS" if want_pass else "regression=FAIL", res, res)
        with open(os.path.join(self.out, "log"), encoding="utf-8", errors="replace") as f:
            judged = f.read()
        self.assertIn(needle, judged + res, "judge text missing: " + judged + res)

    def test_pass_without_baseline(self):
        self.check(PASS_LOG, False, True, "PASS")

    def test_pass_with_baseline(self):
        self.check(PASS_LOG, True, True, "PASS")

    def test_all_skipped_fails_without_baseline(self):
        self.check(ALL_SKIP_LOG, False, False, "no case passed")

    def test_all_skipped_fails_with_baseline(self):
        self.check(ALL_SKIP_LOG, True, False, "FAIL")

    def test_missing_test_fails_with_baseline(self):
        self.check(MISSING_LOG, True, False, "beta is in the baseline and missing")


@unittest.skipUnless(BASH_EXE and shutil.which("python3") and sys.platform != "win32",
                     "the .sh wrapper test runs on POSIX hosts")
class ShWrapper(Base, unittest.TestCase):
    PLATFORM = "linux-x64"
    fmt = staticmethod(sh_format)

    def test_the_bash_is_the_one_asked_for(self):
        out = subprocess.run([BASH_EXE, "-c", "echo $BASH_VERSINFO"], capture_output=True, text=True).stdout.strip()
        if os.environ.get("REQUIRE_BASH_32") == "1":
            self.assertEqual(out, "3", "REQUIRE_BASH_32=1 but %s is bash %s" % (BASH_EXE, out))

    def run_wrapper(self, log):
        fn = extract(os.path.join(HERE, "verify_platform.sh"), "regression() {", r"^}", inclusive=True)
        work = os.path.join(self.out, "work")
        reg = os.path.join(work, "programs", "regression")
        os.makedirs(reg, exist_ok=True)
        fixture = os.path.join(self.out, "fixture.log")
        with open(fixture, "w") as f:
            f.write(log)
        script = os.path.join(reg, "run_regression.sh")
        with open(script, "w") as f:
            f.write('#!/bin/sh\ncat "%s"\n' % fixture)
        os.chmod(script, 0o755)
        body = os.path.join(self.out, "body")
        open(body, "w").close()
        harness = (
            'set -uo pipefail\n'
            'ROOT="%(root)s"; PLATFORM=%(plat)s; ARCH=x64\n'
            'LOG="%(out)s/log"; MANIFEST="%(out)s/m.json"; BODY="%(body)s"\n'
            'BASELINE="%(base)s"; REVIEWED="%(out)s/no_reviewed.txt"; SECONDS=0\n'
            ': > "$LOG"\n'
            'record() { echo "$1=$2" >> "$BODY"; }\n'
            'cd "%(work)s"\n%(fn)s\nregression regression "default"\n'
        ) % dict(root=self.root, plat=self.PLATFORM, out=self.out, body=body, base=self.baseline, work=work, fn=fn)
        self.assertIn("regression() {", fn)
        self.assertTrue(fn.rstrip().endswith("}"), "the extracted function lost its closing brace")
        hp = os.path.join(self.out, "harness.sh")
        with open(hp, "w", newline=chr(10)) as f:
            f.write(harness)
        syntax = subprocess.run([BASH_EXE, "-n", hp], capture_output=True, text=True)
        self.assertEqual(syntax.returncode, 0, "harness does not parse: " + syntax.stderr)
        r = subprocess.run([BASH_EXE, hp], capture_output=True, text=True)
        self.assertNotIn("unbound variable", r.stderr + r.stdout)
        with open(body) as f:
            return f.read() or ("(no result recorded) " + r.stdout + r.stderr)


@unittest.skipUnless(sys.platform == "win32", "the .cmd wrapper test runs on Windows")
class CmdWrapper(Base, unittest.TestCase):
    PLATFORM = "windows-x64"
    fmt = staticmethod(lambda log: log)

    def run_wrapper(self, log):
        sub = extract(os.path.join(HERE, "verify_platform.cmd"), ":regression_result", r"^REM ---- find_openssl")
        fixture = os.path.join(self.out, "fixture.log")
        with open(fixture, "w") as f:
            f.write(log)
        body = os.path.join(self.out, "body")
        open(body, "w").close()
        harness = "\n".join([
            '@echo off',
            'setlocal',
            'set "SYS32=%SystemRoot%\\System32"',
            'set "ROOT=' + self.root + '"',
            'set "VP_PLATFORM=' + self.PLATFORM + '"',
            'set "LOG=' + self.out + '\\log"',
            'set "BODY=' + body + '"',
            'set "MANIFEST=' + self.out + '\\m.json"',
            'set "STEP_OUT=' + self.out + '\\step"',
            'set "BASELINE=' + self.baseline + '"',
            'set "REVIEWED=' + self.out + '\\no_reviewed.txt"',
            'set PY="' + sys.executable + '"',
            'set "RC=0"',
            'type nul > "%LOG%"',
            'set "VERDICT=PASS"',
            'call :regression_result regression "' + fixture + '" default',
            'exit /b 0',
            '', sub])
        h = os.path.join(self.out, "harness.cmd")
        with open(h, "w", newline="") as f:
            f.write(harness.replace("\n", "\r\n"))
        subprocess.run(["cmd", "/c", h], capture_output=True, text=True)
        with open(body) as f:
            return f.read()


if __name__ == "__main__":
    unittest.main()
