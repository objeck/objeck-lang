#!/usr/bin/env python3
"""signing_lists.py must refuse an unlisted PE, a file on both lists, and an empty match; and the real
lists must cover the real packaged tree layout."""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "signing_lists.py")
sys.path.insert(0, HERE)
import signing_lists  # noqa: E402

TREE = [
    "bin/obc.exe", "bin/obr.exe", "bin/obd.exe", "bin/obi.exe", "bin/obb.exe", "bin/obu.exe",
    "app/ObLauncher.exe", "lib/native/misc/obn.exe",
    "lib/native/libobjk_crypto.dll", "lib/native/libobjk_sdl.dll",
    "bin/msvcp140.dll", "bin/vcruntime140_1.dll", "bin/onnxruntime.dll", "bin/opencv_world4120.dll",
    "bin/SDL2.dll", "bin/SDL2_image.dll", "bin/libogg-0.dll", "bin/nghttp2.dll",
    "lib/lang.obl", "doc/readme.txt",
]


def make(tmp, files):
    for rel in files:
        p = os.path.join(tmp, *rel.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(b"MZ")


def run(tree, *extra):
    return subprocess.run([sys.executable, "-I", SCRIPT, tree, *extra], capture_output=True, text=True)


class Lists(unittest.TestCase):
    def test_real_layout_is_covered(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE)
            r = run(tmp)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("10 to sign", r.stdout)

    def test_arm64_codecs_are_listed(self):
        """Every codec DLL the ARM64 deploy may copy, read from the script itself."""
        script = os.path.join(HERE, "..", "..", "core", "release", "deploy_windows.cmd")
        with open(script, encoding="utf-8", errors="replace") as f:
            lines = [ln for ln in f if "for %%c in (" in ln and ".dll" in ln]
        self.assertEqual(len(lines), 1, "the codec loop moved: update this test")
        names = lines[0].split("(", 1)[1].split(")", 1)[0].split()
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE + ["bin/" + n for n in names])
            done = run(tmp)
            self.assertEqual(done.returncode, 0, done.stdout)

    def test_print_lists_only_first_party(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE)
            r = run(tmp, "--print")
            self.assertEqual(r.returncode, 0)
            got = r.stdout.split()
            self.assertIn("bin/obr.exe", got)
            self.assertIn("lib/native/libobjk_sdl.dll", got)
            self.assertNotIn("bin/SDL2.dll", got)
            self.assertNotIn("bin/msvcp140.dll", got)
            self.assertNotIn("lib/lang.obl", got)

    def test_unlisted_pe_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE + ["lib/native/newlib.dll"])
            r = run(tmp)
            self.assertEqual(r.returncode, 1)
            self.assertIn("UNLISTED PE", r.stdout)
            self.assertIn("newlib.dll", r.stdout)

    def test_unlisted_blocks_print(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE + ["bin/mystery.exe"])
            r = run(tmp, "--print")
            self.assertEqual(r.returncode, 1)
            self.assertEqual(r.stdout.count("bin/obr.exe"), 0)

    def test_both_lists_fails(self):
        self.assertTrue(signing_lists.matches("bin/x.dll", ["x.dll"]))
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, ["bin/obr.exe"])
            to_sign, third, unlisted, both = signing_lists.classify(tmp, ["obr.exe"], ["bin/*.exe"])
            self.assertEqual(both, ["bin/obr.exe"])

    def test_empty_match_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, ["bin/msvcp140.dll"])
            r = run(tmp)
            self.assertEqual(r.returncode, 1)
            self.assertIn("wrong folder", r.stdout)

    def test_empty_match_fails_with_print(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, ["bin/msvcp140.dll"])
            r = run(tmp, "--print")
            self.assertEqual(r.returncode, 1)

    def test_wildcard_stays_in_one_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE + ["lib/native/libobjk_vendor/helper.dll"])
            r = run(tmp, "--print")
            self.assertEqual(r.returncode, 1)
            self.assertIn("UNLISTED PE", r.stdout)
            self.assertIn("helper.dll", r.stdout)

    def test_pe_header_counts_whatever_the_name(self):
        with tempfile.TemporaryDirectory() as tmp:
            make(tmp, TREE)
            image = bytearray(b"MZ" + bytes(126))
            image[60:64] = (64).to_bytes(4, "little")
            image[64:68] = b"PE\0\0"
            with open(os.path.join(tmp, "bin", "helper.bin"), "wb") as f:
                f.write(image)
            r = run(tmp)
            self.assertEqual(r.returncode, 1)
            self.assertIn("helper.bin", r.stdout)

    def test_name_pattern_matches_any_folder_and_case(self):
        self.assertTrue(signing_lists.matches("a/b/SDL2_ttf.dll", ["sdl2*.dll"]))
        self.assertFalse(signing_lists.matches("a/b/SDL2.dll.bak", ["SDL2*.dll"]))
        self.assertFalse(signing_lists.matches("lib/obr.exe", ["bin/obr.exe"]))

    def test_third_party_never_in_manifest(self):
        manifest = signing_lists.load(os.path.join(HERE, "signing_manifest.txt"))
        third = signing_lists.load(os.path.join(HERE, "signing_thirdparty.txt"))
        for rel in TREE:
            self.assertFalse(signing_lists.matches(rel, manifest) and signing_lists.matches(rel, third), rel)


if __name__ == "__main__":
    unittest.main()
