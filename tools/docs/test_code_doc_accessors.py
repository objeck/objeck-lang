#!/usr/bin/env python3
"""code_doc lists the accessors the compiler writes for `@x : get set : T` fields, with the field's doc comment.

    OBJECK_BIN=<deploy bin dir> python tools/docs/test_code_doc_accessors.py

Builds code_doc from core/lib/code_doc, runs it on a fixture, and checks the generated page. Skipped when
OBJECK_BIN is not set (the toolchain is not part of a plain checkout). The names follow
Parser::GenerateFieldAccessors: Get + PascalCase(field), Is + name for a Bool, a leading is_/has_ is the
prefix, Set + the name without it.
"""
import glob
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BIN = os.environ.get("OBJECK_BIN")
EXE = ".exe" if os.name == "nt" else ""

FIXTURE = """bundle Demo {
	#~
	A counter with accessors.
	~#
	class Usage {
		#~
		Tokens read so far.
		~#
		@input_tokens : get : Int;

		#~
		The model name.
		~#
		@model : get set : String;

		#~
		True when the last call failed.
		~#
		@is_error : get set : Bool;

		#~
		Two names, one comment.
		~#
		@a, @b : get : Int;

		#~
		Documented constructor.
		~#
		New() { }
	}
}
"""


@unittest.skipUnless(BIN, "set OBJECK_BIN to a deploy bin directory")
class CodeDocAccessors(unittest.TestCase):
    def test_accessors_listed(self):
        lib = os.path.join(os.path.dirname(BIN), "lib")
        env = dict(os.environ, OBJECK_LIB_PATH=lib)
        env["PATH"] = os.path.join(lib, "native") + os.pathsep + env.get("PATH", "")
        doc_dir = os.path.join(ROOT, "core", "lib", "code_doc")
        with tempfile.TemporaryDirectory() as tmp:
            work = os.path.join(tmp, "bin")
            os.makedirs(work)
            os.makedirs(os.path.join(tmp, "html"))
            src = os.path.join(tmp, "acc.obs")
            open(src, "w", encoding="utf-8").write(FIXTURE)
            obe = os.path.join(tmp, "code_doc.obe")
            built = subprocess.run([os.path.join(BIN, "obc" + EXE), "-src", "doc_html.obs,doc_parser.obs", "-lib",
                                    "cipher,json,xml,misc,net", "-dest", obe],
                                   cwd=doc_dir, env=env, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            run = subprocess.run([os.path.join(BIN, "obr" + EXE), obe, os.path.join(doc_dir, "templates"), "0.0",
                                  "../acc.obs"], cwd=work, env=env, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertNotIn("ERROR:", run.stdout)
            pages = glob.glob(os.path.join(tmp, "html", "*sage*.html"))
            self.assertTrue(pages, os.listdir(os.path.join(tmp, "html")))
            page = open(pages[0], encoding="utf-8").read()
            for name in ("GetInputTokens", "GetModel", "SetModel", "IsError", "SetError", "GetA", "GetB"):
                self.assertIn(name, page)
            for text in ("Tokens read so far", "The model name", "Two names, one comment"):
                self.assertIn(text, page)


if __name__ == "__main__":
    sys.exit(unittest.main())
