#!/usr/bin/env python3
"""Unit tests for run_differential.py and tools/cicd/check_diff_markers.py.

No Objeck build is needed: obc and obr are replaced by a small Python script
behind a .cmd (Windows) or sh (POSIX) shim. The fake obc writes a JSON ".obe"
naming the test and -opt level; the fake obr reads it and prints whatever the
test's spec says for that configuration. Each case proves the runner catches
one kind of failure, or honors one marker, by making the fakes misbehave.

Run:  python3 programs/regression/test_run_differential.py
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
RUNNER = os.path.join(HERE, "run_differential.py")
LINT = os.path.join(HERE, "..", "..", "tools", "cicd", "check_diff_markers.py")

FAKE = r'''
import json, os, sys, time
tool = sys.argv[1]
args = sys.argv[2:]
spec = json.load(open(os.environ["FAKE_SPEC"]))
with open(spec["log"], "a") as log:
    log.write(json.dumps([tool] + args) + "\n")
if tool == "obc":
    src = args[args.index("-src") + 1]
    opt = args[args.index("-opt") + 1]
    dest = args[args.index("-dest") + 1]
    test = os.path.basename(src)[:-4]
    mode = spec.get("compile", {}).get(test + "/" + opt)
    if mode == "fail":
        print("error: something")
        sys.exit(1)
    if mode != "nodest":
        json.dump({"test": test, "opt": opt}, open(dest, "w"))
    sys.exit(0)
flags = [a for a in args if a.startswith("--")]
obe = json.load(open(args[-1]))
mode = {"--jit=off": "off", "--jit=1": "jit1"}.get(flags[0] if flags else "", "default")
config = obe["opt"] + "/" + mode
entry = spec.get("run", {}).get(obe["test"], {})
got = entry.get(config, entry.get("*", {}))
time.sleep(got.get("sleep", 0))
sys.stdout.write(got.get("out", "same output\n"))
sys.stderr.write("timing %s\n" % config)
sys.exit(got.get("rc", 0))
'''


class Harness(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="difftest_")
        self.bin = os.path.join(self.tmp, "bin")
        self.reg = os.path.join(self.tmp, "reg")
        os.makedirs(self.bin)
        os.makedirs(self.reg)
        fake = os.path.join(self.tmp, "fake.py")
        with open(fake, "w") as fh:
            fh.write(FAKE)
        for tool in ("obc", "obr"):
            if os.name == "nt":
                with open(os.path.join(self.bin, tool + ".cmd"), "w") as fh:
                    fh.write('@"%s" "%s" %s %%*\n' % (sys.executable, fake, tool))
            else:
                path = os.path.join(self.bin, tool)
                with open(path, "w") as fh:
                    fh.write('#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, fake, tool))
                os.chmod(path, 0o755)
        self.log = os.path.join(self.tmp, "calls.log")
        self.spec = {"log": self.log, "compile": {}, "run": {}}

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def add_test(self, name, header=""):
        body = textwrap.dedent(header).lstrip("\n")
        with open(os.path.join(self.reg, name + ".obs"), "w") as fh:
            fh.write(body + "class T { function : Main(args : String[]) ~ Nil { } }\n")

    # The limit a case runs under. Most cases are about something other than time, and
    # each fake obc/obr is a .cmd/sh shim starting Python, which on a loaded machine
    # (local_ci.py's eight parallel checks beside a regression run) takes a large part
    # of a second: those cases get a limit nothing legitimate comes near. The cases
    # about timeouts pass TIMEOUT and sleep well clear of it on the side that must
    # not time out.
    TIMEOUT = 3
    SAFE_TIMEOUT = 60

    def run_diff(self, *extra, timeout=SAFE_TIMEOUT):
        spec_path = os.path.join(self.tmp, "spec.json")
        with open(spec_path, "w") as fh:
            json.dump(self.spec, fh)
        out_json = os.path.join(self.tmp, "result.json")
        env = dict(os.environ, FAKE_SPEC=spec_path)
        p = subprocess.run([sys.executable, RUNNER, self.bin, "--regression-dir", self.reg,
                            "--work", os.path.join(self.tmp, "work"), "--json", out_json,
                            "-j", "2", "--timeout", str(timeout)] + list(extra),
                           env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.output = p.stdout.decode("utf-8", "replace")
        with open(out_json) as fh:
            results = {r["test"]: r for r in json.load(fh)["results"]}
        return p.returncode, results

    def calls(self, tool):
        if not os.path.exists(self.log):
            return []
        with open(self.log) as fh:
            return [json.loads(l)[1:] for l in fh if json.loads(l)[0] == tool]

    def run_configs(self):
        out = []
        for args in self.calls("obr"):
            opt = "s0" if args[-1].endswith("_s0.obe") else "s3"
            flag = [a for a in args if a.startswith("--")]
            out.append(opt + "/" + {"--jit=off": "off", "--jit=1": "jit1"}.get(flag[0] if flag else "", "default"))
        return sorted(out)


class RunnerTests(Harness):
    def test_agreeing_runs_pass(self):
        self.add_test("good")
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(res["good"]["status"], "ok")
        self.assertEqual(self.run_configs(), ["s0/off", "s3/default", "s3/jit1", "s3/off"])

    def test_stdout_divergence_is_caught(self):
        self.add_test("miscompiled")
        self.spec["run"]["miscompiled"] = {"s3/jit1": {"out": "same output\nwrong 42\n"}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertEqual(res["miscompiled"]["status"], "diff")
        self.assertIn("s3/jit1", " ".join(res["miscompiled"]["details"]))
        self.assertIn("DIFF miscompiled", self.output)

    def test_exit_status_divergence_is_caught(self):
        self.add_test("crashes")
        self.spec["run"]["crashes"] = {"s3/off": {"rc": 3}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertEqual(res["crashes"]["status"], "diff")
        self.assertIn("exit status", res["crashes"]["details"][0])

    def test_only_zero_nonzero_is_compared(self):
        self.add_test("vmerr", "# EXPECT_RUNTIME_ERROR\n")
        self.spec["run"]["vmerr"] = {"*": {"rc": 1}, "s3/default": {"rc": 255}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(res["vmerr"]["status"], "ok")

    def test_consistent_failure_is_not_a_pass(self):
        self.add_test("broken")
        self.spec["run"]["broken"] = {"*": {"rc": 1}}
        self.add_test("noerror", "# EXPECT_RUNTIME_ERROR\n")
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertEqual(res["broken"]["status"], "fail")
        self.assertEqual(res["noerror"]["status"], "fail")

    def test_missing_obe_after_exit_zero_fails(self):
        self.add_test("nodest")
        self.spec["compile"]["nodest/s0"] = "nodest"
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertEqual(res["nodest"]["status"], "fail")
        self.assertIn("wrote no .obe", res["nodest"]["details"][0])
        self.assertEqual(self.calls("obr"), [])

    def test_compile_failure_fails(self):
        self.add_test("nocompile")
        self.spec["compile"]["nocompile/s3"] = "fail"
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertIn("exited 1", res["nocompile"]["details"][0])

    def test_timeout_fails(self):
        self.add_test("hangs")
        self.spec["run"]["hangs"] = {"s3/jit1": {"sleep": 6}}
        rc, res = self.run_diff(timeout=self.TIMEOUT)
        self.assertEqual(rc, 1)
        self.assertIn("timed out", res["hangs"]["details"][0])

    def test_failing_config_output_is_reported(self):
        # #1443: the first differing line was all a nightly kept; the counts that
        # said what went wrong were on the lines after it
        self.add_test("counts")
        lines = ["  FAIL: every query read one whole version (3 did not)",
                 "    3 queries failed, 0 read part of a version",
                 "    round 4: no response from the server",
                 "FAIL: URL cache (1 checks)"]
        self.spec["run"]["counts"] = {"s3/jit1": {"out": "\n".join(lines) + "\n", "rc": 1}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        rec = res["counts"]
        self.assertEqual(list(rec["output"]), ["s3/jit1"])
        self.assertEqual(rec["output"]["s3/jit1"]["stdout"], lines)
        self.assertEqual(rec["output"]["s3/jit1"]["stderr"], ["timing s3/jit1"])
        # the details name the failure for the triage signature; output stays out
        self.assertNotIn("queries failed", " ".join(rec["details"]))
        self.assertIn("       | " + lines[1], self.output)

        # the triage parser sees one failure, not one per "FAIL:" the test printed,
        # and carries the output into the issue's detail
        sys.path.insert(0, os.path.dirname(LINT))
        try:
            import nightly_triage
        finally:
            sys.path.pop(0)
        failures = nightly_triage.parse_generic_log(self.output)
        self.assertEqual([f["test"] for f in failures], ["counts", "counts"])
        self.assertIn("queries failed", failures[0]["detail"])

    def test_long_output_keeps_its_last_lines(self):
        self.add_test("chatty")
        out = "".join("line %d %s\n" % (i, "x" * 300) for i in range(50))
        self.spec["run"]["chatty"] = {"s3/off": {"out": out}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        kept = res["chatty"]["output"]["s3/off"]
        self.assertEqual(kept["stdout"][0], "... 38 earlier line(s)")
        self.assertTrue(kept["stdout"][-1].startswith("line 49 "))
        self.assertTrue(all(len(l) <= 200 for l in kept["stdout"]))
        self.assertNotIn("stderr", kept)  # exited 0: its stderr is timings

    def test_consistent_failure_reports_the_reference_output(self):
        self.add_test("broken")
        self.spec["run"]["broken"] = {"*": {"rc": 1, "out": "FAIL: why\n"}}
        rc, res = self.run_diff()
        self.assertEqual(res["broken"]["status"], "fail")
        self.assertEqual(res["broken"]["output"]["s0/off"]["stdout"], ["FAIL: why"])

    def test_timed_out_config_output_is_reported(self):
        self.add_test("stalls")
        self.spec["run"]["stalls"] = {"s3/jit1": {"sleep": 6, "out": "started\n"}}
        rc, res = self.run_diff(timeout=self.TIMEOUT)
        self.assertEqual(rc, 1)
        self.assertIn("s3/jit1", res["stalls"]["output"])

    def test_diff_timeout_lengthens_one_tests_limit(self):
        # --timeout is 3 s here; a run of 5 s passes only under the marker
        self.add_test("slow", "# DIFF_TIMEOUT: 20\n# reason: 5 s here\n")
        self.add_test("unmarked")
        self.spec["run"]["slow"] = {"*": {"sleep": 5}}
        self.spec["run"]["unmarked"] = {"*": {"sleep": 5}}
        rc, res = self.run_diff(timeout=self.TIMEOUT)
        self.assertEqual(res["slow"]["status"], "ok", self.output)
        self.assertEqual(res["unmarked"]["status"], "fail")
        self.assertIn("timed out after 3s", res["unmarked"]["details"][0])

    def test_diff_timeout_still_ends_a_hang(self):
        self.add_test("hangs", "# DIFF_TIMEOUT: 4\n# reason: 3 s here\n")
        self.spec["run"]["hangs"] = {"s3/jit1": {"sleep": 30}}
        rc, res = self.run_diff(timeout=self.TIMEOUT)
        self.assertEqual(rc, 1)
        self.assertIn("timed out after 4s", res["hangs"]["details"][0])

    def test_diff_timeout_never_shortens_the_limit(self):
        self.add_test("short", "# DIFF_TIMEOUT: 1\n# reason: 1 s here\n")
        self.spec["run"]["short"] = {"*": {"sleep": 2}}
        # the limit stayed at --timeout, not the marker's 1 s; 3 s there left the shim
        # only 1 s to start, which a loaded machine can take
        rc, res = self.run_diff(timeout=10)
        self.assertEqual(res["short"]["status"], "ok", self.output)

    def test_bad_diff_timeout_fails(self):
        for i, value in enumerate(("soon", "0", "901", "")):
            self.add_test("bad%d" % i, "# DIFF_TIMEOUT: %s\n# reason: 5 s\n" % value)
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        for i in range(4):
            self.assertIn("bad DIFF_TIMEOUT", res["bad%d" % i]["details"][0])

    def test_diff_configs_limits_the_comparison(self):
        self.add_test("tco", "# DIFF_CONFIGS: s3\n# reason: needs TCO\n")
        self.spec["run"]["tco"] = {"s0/off": {"out": "stack overflow\n", "rc": 1}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(self.run_configs(), ["s3/default", "s3/jit1", "s3/off"])
        self.assertFalse(any("s0" in c[c.index("-opt") + 1] for c in self.calls("obc")))

    def test_diff_configs_by_name(self):
        self.add_test("pair", "# DIFF_CONFIGS: s3/off, s3/jit1\n# reason: x\n")
        self.spec["run"]["pair"] = {"s3/default": {"out": "other\n"}}
        rc, _ = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(self.run_configs(), ["s3/jit1", "s3/off"])

    def test_bad_diff_configs_fails(self):
        self.add_test("typo", "# DIFF_CONFIGS: s2\n# reason: x\n")
        rc, res = self.run_diff()
        self.assertEqual(rc, 1)
        self.assertIn("bad DIFF_CONFIGS", res["typo"]["details"][0])

    def test_requires_jit_skips_interpreter_configs(self):
        self.add_test("speed", "# DIFF_REQUIRES_JIT\n# reason: timing bound\n")
        self.spec["run"]["speed"] = {"s0/off": {"rc": 1}, "s3/off": {"rc": 1}}
        rc, _ = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(self.run_configs(), ["s3/default", "s3/jit1"])

    def test_nondeterministic_output_compares_status_only(self):
        self.add_test("clock", "# NONDETERMINISTIC_OUTPUT\n# reason: prints the time\n")
        self.spec["run"]["clock"] = {"s3/jit1": {"out": "12:00\n"}}
        self.add_test("clock_crash", "# NONDETERMINISTIC_OUTPUT\n# reason: prints the time\n")
        self.spec["run"]["clock_crash"] = {"s3/jit1": {"out": "12:00\n", "rc": 1}}
        rc, res = self.run_diff()
        self.assertEqual(res["clock"]["status"], "ok")
        self.assertEqual(res["clock_crash"]["status"], "diff")
        self.assertEqual(rc, 1)

    def test_markers_are_line_anchored(self):
        # prose mentioning a marker must not act as one
        self.add_test("prose", "#~ never add # DIFF_REQUIRES_JIT here ~#\n")
        self.spec["run"]["prose"] = {"s0/off": {"rc": 1}}
        rc, res = self.run_diff()
        self.assertEqual(res["prose"]["status"], "diff")

    def test_serial_marker_and_detection(self):
        self.add_test("alone", "# DIFF_SERIAL\n")
        self.add_test("threads", "use System.Concurrency;\n")
        self.add_test("plain")
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertTrue(res["alone"]["serial"])
        self.assertTrue(res["threads"]["serial"])
        self.assertFalse(res["plain"]["serial"])
        # serial tests run after the parallel pool
        order = [os.path.basename(c[c.index("-src") + 1]) for c in self.calls("obc")]
        self.assertEqual(order[-4:-2] + order[-2:], sorted(order[-4:], key=order.index))
        self.assertTrue(all(n != "plain.obs" for n in order[2:]))

    def test_compile_error_tests_are_skipped(self):
        self.add_test("bad", "# EXPECT_COMPILE_ERROR: undefined\n")
        self.add_test("good")
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(res["bad"]["status"], "skip")
        self.assertNotIn("bad.obs", [os.path.basename(c[c.index("-src") + 1]) for c in self.calls("obc")])

    def test_only_compile_error_tests_is_zero_comparisons_and_fails(self):
        self.add_test("bad", "# EXPECT_COMPILE_ERROR: undefined\n")
        rc, res = self.run_diff()
        self.assertEqual(rc, 1, self.output)
        self.assertIn("ZERO comparisons", self.output)
        self.assertEqual(self.calls("obc"), [])

    def test_empty_suite_exits_non_zero_without_a_result_file(self):
        spec_path = os.path.join(self.tmp, "spec.json")
        with open(spec_path, "w") as fh:
            json.dump(self.spec, fh)
        p = subprocess.run([sys.executable, RUNNER, self.bin, "--regression-dir", self.reg,
                            "--work", os.path.join(self.tmp, "work")],
                           env=dict(os.environ, FAKE_SPEC=spec_path), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(p.returncode, 2, p.stdout)
        self.assertIn("empty suite", p.stdout.decode())

    def test_tests_that_print_skip_are_not_comparisons(self):
        self.add_test("skipper")
        self.spec["run"]["skipper"] = {"*": {"out": "SKIP: no gpu\n"}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 1, self.output)  # the only test agreed with itself about nothing
        self.assertIn("0 compared, 1 reported SKIP", self.output)
        self.assertIn("ZERO comparisons", self.output)

    def test_a_skipper_beside_a_real_comparison_is_counted_apart(self):
        self.add_test("skipper")
        self.add_test("good")
        self.spec["run"]["skipper"] = {"*": {"out": "SKIP: no gpu\n"}}
        rc, res = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertIn("1 compared, 1 reported SKIP", self.output)

    def test_jit_optout_runs_interpreter_only(self):
        self.add_test("optout", "# JIT_DISABLE\n# reason: arm64 bug\n")
        self.spec["run"]["optout"] = {"s3/jit1": {"rc": 1}}
        rc, _ = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        self.assertEqual(self.run_configs(), ["s0/off", "s3/off"])

    def test_rotate_adds_s0_jit1(self):
        self.add_test("rot")
        self.spec["run"]["rot"] = {"s0/jit1": {"out": "nope\n"}}
        rc, _ = self.run_diff()
        self.assertEqual(rc, 0, self.output)
        rc, res = self.run_diff("--rotate")
        self.assertEqual(rc, 1)
        self.assertIn("s0/jit1", " ".join(res["rot"]["details"]))

    def test_extra_libs_reach_the_compiler(self):
        self.add_test("libs", "# EXTRA_LIBS: regex\n")
        self.run_diff()
        for args in self.calls("obc"):
            self.assertEqual(args[args.index("-lib") + 1], "cipher,collect,xml,json,regex")


class LintTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="difflint_")
        for i in range(20):
            self.write("t%02d" % i, "")

    def tearDown(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    def write(self, name, header):
        with open(os.path.join(self.dir, name + ".obs"), "w") as fh:
            fh.write(header + "class T {}\n")

    def lint(self):
        p = subprocess.run([sys.executable, LINT, "--dir", self.dir],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        return p.returncode, p.stdout.decode()

    def test_clean_tree_passes(self):
        self.write("t00", "# NONDETERMINISTIC_OUTPUT\n# reason: prints a pointer\n")
        self.write("t01", "# DIFF_CONFIGS: s3\n# reason: needs TCO\n# DIFF_SERIAL\n")
        rc, out = self.lint()
        self.assertEqual(rc, 0, out)

    def test_diff_timeout_with_a_measured_reason_passes(self):
        self.write("t00", "# DIFF_TIMEOUT: 600\n# reason: 105 s with --jit=off on an idle desktop\n")
        rc, out = self.lint()
        self.assertEqual(rc, 0, out)

    def test_diff_timeout_needs_a_reason_with_a_measurement(self):
        self.write("t00", "# DIFF_TIMEOUT: 600\nuse System;\n")
        self.write("t01", "# DIFF_TIMEOUT: 600\n# reason: it is slow\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("t00.obs:1", out)
        self.assertIn("without a '# reason", out)
        self.assertIn("t01.obs:1", out)
        self.assertIn("no measured time", out)

    def test_diff_timeout_value_and_whitespace_are_checked(self):
        for name, line in (("t00", "# DIFF_TIMEOUT: soon"), ("t01", "# DIFF_TIMEOUT: 901"),
                           ("t02", "# DIFF_TIMEOUT: 0"), ("t03", "# DIFF_TIMEOUT: 60 ")):
            self.write(name, line + "\n# reason: 5 s\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        for name in ("t00", "t01", "t02", "t03"):
            self.assertIn(name + ".obs:1", out)

    def test_nondeterministic_without_reason_fails(self):
        self.write("t00", "# NONDETERMINISTIC_OUTPUT\nuse System;\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("t00.obs:1", out)

    def test_empty_reason_fails(self):
        self.write("t00", "# DIFF_REQUIRES_JIT\n# reason:   \n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)

    def test_cap_is_enforced(self):
        # 20 tests: 5% allows exactly one
        self.write("t00", "# NONDETERMINISTIC_OUTPUT\n# reason: a\n")
        self.assertEqual(self.lint()[0], 0)
        self.write("t01", "# NONDETERMINISTIC_OUTPUT\n# reason: b\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("over the cap", out)

    def test_bad_config_stray_mention_and_whitespace_fail(self):
        for header, needle in (("# DIFF_CONFIGS: s9\n# reason: x\n", "no valid configuration"),
                               ("#~ do not add # DIFF_SERIAL ~#\n", "literal text"),
                               ("# DIFF_SERIAL \n", "trailing whitespace"),
                               ("# DIFF_REQUIRES_JIT\n# reason: x\n# JIT_DISABLE\n# reason: y\n",
                                "nothing to compare")):
            self.write("t05", header)
            rc, out = self.lint()
            self.assertEqual(rc, 1, header)
            self.assertIn(needle, out)

    def test_verify_skip_needs_a_reason(self):
        self.write("t00", "# VERIFY_SKIP\n# reason: hung under the verifier in run 35027973357\n")
        self.assertEqual(self.lint()[0], 0)
        self.write("t00", "# VERIFY_SKIP\nuse System;\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("t00.obs:1: # VERIFY_SKIP without a '# reason: ...' line", out)

    def test_gc_stress_skip_needs_a_reason(self):
        self.write("t00", "# GC_STRESS_SKIP\n# reason: 600 s at 64k in run 35027973357\n")
        self.assertEqual(self.lint()[0], 0)
        self.write("t00", "# GC_STRESS_SKIP\nuse System;\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("t00.obs:1: # GC_STRESS_SKIP without a '# reason: ...' line", out)

    def test_verifier_optout_reason_must_name_a_run(self):
        # The first attempt at these markers excluded thirteen tests on a
        # mechanism ("loopback peers time out under the verifier") that the run
        # it cited disproved -- all thirteen had passed that step. A reason now
        # has to name the run whose log shows the failure.
        for marker in ("# VERIFY_SKIP", "# GC_STRESS_SKIP"):
            self.write("t00", marker + "\n# reason: loopback peers time out under the verifier\n")
            rc, out = self.lint()
            self.assertEqual(rc, 1, marker)
            self.assertIn("whose reason names no run", out)
            self.write("t00", marker + "\n# reason: timed out on every leg of run 35027973357\n")
            self.assertEqual(self.lint()[0], 0, marker)
            # a run number too short to be a workflow run id is not evidence
            self.write("t00", marker + "\n# reason: timed out on run 42\n")
            self.assertEqual(self.lint()[0], 1, marker)

    def test_verifier_optout_cap(self):
        for i in range(5):
            self.write("t%02d" % i, "# GC_STRESS_SKIP\n# reason: 600 s in run 35027973357\n")
        self.assertEqual(self.lint()[0], 0)
        self.write("t05", "# VERIFY_SKIP\n# reason: hung in run 35027973357\n")
        rc, out = self.lint()
        self.assertEqual(rc, 1)
        self.assertIn("opt out of a verifier step, over the cap of 5", out)

    def test_a_socket_test_needs_no_marker(self):
        # Opening a socket is not by itself a reason to leave the verifier
        # steps: in run 35027973357 all thirteen socket tests passed the
        # verifier step on all five legs in 0-3 s.
        code = "class T { function : Main(a : String[]) ~ Nil { s := TCPSocket->New(\"127.0.0.1\", 1); } }\n"
        with open(os.path.join(self.dir, "t00.obs"), "w") as fh:
            fh.write(code)
        rc, out = self.lint()
        self.assertEqual(rc, 0, out)

    def test_repository_tree_conforms(self):
        p = subprocess.run([sys.executable, LINT], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(p.returncode, 0, p.stdout.decode())


if __name__ == "__main__":
    unittest.main()
