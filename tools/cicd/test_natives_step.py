#!/usr/bin/env python3
"""
test_natives_step.py -- negative control for step 2 of tools/packaging/portable-linux/natives.sh
(the --natives distro pass), the twin of the smoke.sh step 5 control (R4-S4-3).

Step 2 filtered ldd -r's text for "not found" and "undefined symbol" and never read its status,
so a library ldd could not inspect ("not a dynamic executable") printed `ok`. The step is cut out
of the checked-in script and run against a tree whose libraries are text files, and against a real
shared library built with gcc.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
NATIVES = os.path.join(HERE, "..", "packaging", "portable-linux", "natives.sh")
PRELUDE = ('fails=0\nok() { echo "  ok: $*"; }\nbad() { echo "  FAIL: $*"; fails=$((fails + 1)); }\n'
           'step() { :; }\nPRETTY_NAME=test\n')


def step2(tree):
    with open(NATIVES, encoding="utf-8") as f:
        text = f.read()
    a = text.index('step "2. every native library resolves')
    b = text.index('step "3.')
    script = PRELUDE + "OBJECK='%s'\ncd '%s'\n" % (tree, tree) + text[a:b] + '\necho "fails=$fails"\n'
    r = subprocess.run(["bash", "-c", script], capture_output=True, text=True)
    return r.stdout + r.stderr


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which("ldd") and shutil.which("bash"),
                     "needs Linux ldd")
class NativesStep(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.native = os.path.join(self.tmp.name, "lib", "native")
        os.makedirs(self.native)

    def test_a_text_native_library_fails_step_2(self):
        for n in ("diags", "ml"):
            with open(os.path.join(self.native, "libobjk_%s.so" % n), "w") as f:
                f.write("not a library, a text file\n")
        out = step2(self.tmp.name)
        self.assertIn("libobjk_diags.so could not be inspected by ldd -r", out)
        self.assertNotIn("ok: libobjk_diags.so", out)
        self.assertIn("fails=2", out)

    @unittest.skipUnless(shutil.which("gcc"), "needs gcc")
    def test_a_real_library_still_passes_step_2(self):
        src = os.path.join(self.tmp.name, "l.c")
        with open(src, "w") as f:
            f.write("int f(void){return 1;}\n")
        lib = os.path.join(self.native, "libobjk_diags.so")
        subprocess.run(["gcc", "-shared", "-fPIC", src, "-o", lib], check=True)
        out = step2(self.tmp.name)
        self.assertIn("ok: libobjk_diags.so", out)
        self.assertIn("fails=0", out)


if __name__ == "__main__":
    unittest.main()
