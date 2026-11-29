#!/usr/bin/env python3
"""Negative controls for docs/testing/summarize_ledger.py (FINAL-8): a page that lost one closing marker used to
be skipped by --check with exit 0. Each page now declares the blocks it must carry, and a missing, malformed,
unbalanced, duplicate or unknown marker fails. Runs the checker against copies of the real pages."""
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
LEDGER_DIR = os.path.join(HERE, "..", "..", "docs", "testing")
SCRIPT = os.path.join(LEDGER_DIR, "summarize_ledger.py")


def load():
    spec = importlib.util.spec_from_file_location("summarize_ledger", SCRIPT)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class Markers(unittest.TestCase):
    def setUp(self):
        self.m = load()
        with open(os.path.join(LEDGER_DIR, "REVIEW_LEDGER.md"), encoding="utf8", newline="") as f:
            self.ledger = f.read()
        with open(os.path.join(LEDGER_DIR, "..", "TESTING.md"), encoding="utf8", newline="") as f:
            self.testing = f.read()

    def errors(self, name, text):
        return self.m.block_errors(name, text)

    def test_the_real_pages_are_well_formed(self):
        self.assertEqual(self.errors("REVIEW_LEDGER.md", self.ledger), [])
        self.assertEqual(self.errors("TESTING.md", self.testing), [])

    def test_a_deleted_closing_marker_fails(self):
        text = self.ledger.replace("<!-- ledger-summary:kinds:end -->", "", 1)
        errs = self.errors("REVIEW_LEDGER.md", text)
        self.assertTrue(any("kinds block needs exactly one begin and one end" in e for e in errs), errs)

    def test_a_deleted_opening_marker_fails(self):
        text = self.testing.replace("<!-- ledger-summary:status:begin -->", "", 1)
        self.assertTrue(self.errors("TESTING.md", text))

    def test_a_block_that_vanished_entirely_fails(self):
        a = self.testing.index("<!-- ledger-summary:status:begin -->")
        b = self.testing.index("<!-- ledger-summary:status:end -->") + len("<!-- ledger-summary:status:end -->")
        errs = self.errors("TESTING.md", self.testing[:a] + self.testing[b:])
        self.assertTrue(any("found 0 begin, 0 end" in e for e in errs), errs)

    def test_a_duplicate_marker_fails(self):
        text = self.testing + chr(10) + "<!-- ledger-summary:status:begin -->" + chr(10)
        self.assertTrue(any("exactly one" in e for e in self.errors("TESTING.md", text)))

    def test_swapped_markers_fail(self):
        b, e = "<!-- ledger-summary:status:begin -->", "<!-- ledger-summary:status:end -->"
        text = self.testing.replace(b, "@@").replace(e, b).replace("@@", e)
        self.assertTrue(any("ends before it begins" in x for x in self.errors("TESTING.md", text)))

    def test_a_malformed_or_unknown_marker_fails(self):
        for bad in ("<!-- ledger-summary:status:begn -->", "<!-- ledger-summary:other:begin -->", "<!-- ledger-summary -->"):
            errs = self.errors("TESTING.md", self.testing + chr(10) + bad + chr(10))
            self.assertTrue(any("malformed or unknown" in e for e in errs), (bad, errs))

    def test_an_undeclared_block_fails(self):
        # TESTING.md declares only the status table
        text = self.testing + chr(10) + "<!-- ledger-summary:kinds:begin -->" + chr(10) + "x" + chr(10) + "<!-- ledger-summary:kinds:end -->"
        self.assertTrue(any("does not declare" in e for e in self.errors("TESTING.md", text)))

    def test_check_exits_nonzero_on_a_page_missing_a_closing_marker(self):
        """End to end: copy the docs, delete one closing marker, run --check there."""
        with tempfile.TemporaryDirectory() as tmp:
            for rel in ("docs/testing", ):
                shutil.copytree(os.path.join(LEDGER_DIR), os.path.join(tmp, rel))
            shutil.copy(os.path.join(LEDGER_DIR, "..", "TESTING.md"), os.path.join(tmp, "docs", "TESTING.md"))
            page = os.path.join(tmp, "docs", "testing", "REVIEW_LEDGER.md")
            with open(page, encoding="utf8", newline="") as f:
                text = f.read()
            with open(page, "w", encoding="utf8", newline="") as f:
                f.write(text.replace("<!-- ledger-summary:status:end -->", "", 1))
            r = subprocess.run([sys.executable, os.path.join(tmp, "docs", "testing", "summarize_ledger.py"), "--check"],
                               capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("FAIL", r.stdout)
            good = subprocess.run([sys.executable, SCRIPT, "--check"], capture_output=True, text=True)
            self.assertEqual(good.returncode, 0, good.stdout + good.stderr)


if __name__ == "__main__":
    unittest.main()
