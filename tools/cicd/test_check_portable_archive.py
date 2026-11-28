#!/usr/bin/env python3
"""tools/packaging/check_portable_archive.sh must tie the portable gate to the archive that ships:
it unpacks the .tgz into a fresh tree, runs check_docs_deps.py --portable on THAT, prints the
archive's sha256, and fails otherwise. Negative controls only: a passing archive needs a real
release build (the ELF files, sonames and symbol floors), which is the gate's own job.
Also checks that test_portable_linux.sh runs it first and records the same hash."""
import hashlib
import importlib.util
import io
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "packaging", "check_portable_archive.sh")
SMOKE = os.path.join(HERE, "..", "packaging", "test_portable_linux.sh")
CORE = ("obc", "obr", "obd", "obi", "obu", "obb")


def find_bash():
    """A bash that can run the script by its Windows path. On Windows, System32\\bash.exe (and
    the WindowsApps alias) is WSL's launcher: it gets "C:\\Users\\..." with the backslashes eaten,
    finds no such script, and every test here fails (failures=7, errors=1). PowerShell's PATH puts
    System32 before Git's usr\\bin, so local_ci.py run from PowerShell picked it and run from Git
    Bash did not, which looked like a flake. Prefer Git Bash; never take the WSL launcher."""
    if os.name != "nt":
        return shutil.which("bash")
    git = shutil.which("git")
    candidates = [os.environ.get("GIT_BASH")]
    if git:
        # <Git>\cmd\git.exe or <Git>\bin\git.exe or <Git>\mingw64\bin\git.exe
        two_up = os.path.dirname(os.path.dirname(git))
        for root in (two_up, os.path.dirname(two_up)):
            candidates += [os.path.join(root, "bin", "bash.exe"), os.path.join(root, "usr", "bin", "bash.exe")]
    candidates += [r"C:\Program Files\Git\bin\bash.exe", r"C:\Program Files (x86)\Git\bin\bash.exe"]
    for candidate in candidates:
        if candidate and os.path.isfile(candidate):
            return candidate
    found = shutil.which("bash")
    if found and not any(part in found.lower() for part in ("\\system32\\", "\\windowsapps\\")):
        return found
    return None


BASH = find_bash()


def make_archive(path, files, top="objeck-lang"):
    with tarfile.open(path, "w:gz") as t:
        for name, data in files.items():
            info = tarfile.TarInfo("%s/%s" % (top, name) if top else name)
            info.size = len(data)
            info.mode = 0o755
            t.addfile(info, io.BytesIO(data))


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def run(*args):
    env = dict(os.environ, PYTHON=sys.executable)
    r = subprocess.run([BASH, SCRIPT] + list(args), capture_output=True, text=True, env=env)
    return r.returncode, r.stdout + r.stderr


@unittest.skipIf(BASH is None, "needs bash")
class CheckPortableArchive(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def archive(self, files, name="objeck-linux-x64_2099.1.0.tgz", top="objeck-lang"):
        p = os.path.join(self.tmp.name, name)
        make_archive(p, files, top)
        return p

    def test_text_placeholder_archive_fails_and_prints_its_hash(self):
        tgz = self.archive({"bin/" + n: b"#!/bin/sh\necho placeholder\n" for n in CORE})
        rc, out = run(tgz, "x64")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("archive_sha256=" + sha(tgz), out)
        self.assertIn("bin/obi is not an ELF file", out)  # found in the UNPACKED archive, not in a build tree
        self.assertNotIn("PASS portable check", out)

    def test_hash_goes_to_the_file_asked_for(self):
        tgz = self.archive({"bin/obc": b"x"})
        sha_file = os.path.join(self.tmp.name, "archive.sha256")
        run("--sha256-out", sha_file, tgz, "x64")
        with open(sha_file) as f:
            self.assertEqual(f.read().strip(), sha(tgz))

    def test_missing_archive_fails(self):
        rc, out = run(os.path.join(self.tmp.name, "nope.tgz"), "x64")
        self.assertNotEqual(rc, 0)
        self.assertIn("no such archive", out)

    def test_empty_archive_fails(self):
        p = os.path.join(self.tmp.name, "empty.tgz")
        open(p, "w").close()
        rc, out = run(p, "x64")
        self.assertNotEqual(rc, 0)
        self.assertIn("is empty", out)

    def test_not_a_tarball_fails(self):
        p = os.path.join(self.tmp.name, "junk.tgz")
        with open(p, "wb") as f:
            f.write(b"this is not gzip data")
        rc, out = run(p, "x64")
        self.assertNotEqual(rc, 0)
        self.assertIn("not a readable .tgz", out)

    def test_archive_without_the_top_directory_fails(self):
        tgz = self.archive({"bin/obc": b"x"}, top="somewhere-else")
        rc, out = run(tgz, "x64")
        self.assertNotEqual(rc, 0)
        self.assertIn("no top-level objeck-lang/ directory", out)

    def test_unknown_architecture_fails(self):
        tgz = self.archive({"bin/obc": b"x"})
        rc, out = run(tgz, "sparc")
        self.assertNotEqual(rc, 0)
        self.assertIn("unknown architecture", out)


def elf_header(machine=62, e_type=3, klass=2, data=1):
    """The first 64 bytes of an ELF file: enough for the header checks, not a loadable library."""
    head = bytearray(64)
    head[0:4] = b"\x7fELF"
    head[4], head[5], head[6] = klass, data, 1
    head[16:18] = e_type.to_bytes(2, "little")
    head[18:20] = machine.to_bytes(2, "little")
    return bytes(head)


def elf_dyn(machine=62, e_type=3, flags_1=None, phdr=True, dynamic=True, terminated=True):
    """A minimal ELF64 file that is structurally what the loader reads: header, one PT_DYNAMIC
    program header, a dynamic section ending in DT_NULL (with DT_FLAGS_1 when flags_1 is given)."""
    import struct
    entries = b""
    if flags_1 is not None:
        entries += struct.pack("<qQ", 0x6ffffffb, flags_1)
    if terminated:
        entries += struct.pack("<qQ", 0, 0)
    entries = entries or bytes(16)
    head = bytearray(elf_header(machine=machine, e_type=e_type))
    head[0x20:0x28] = struct.pack("<Q", 64 if phdr else 0)
    head[0x36:0x3a] = struct.pack("<HH", 56, 1 if phdr else 0)
    ph = struct.pack("<IIQQQQQQ", 2 if dynamic else 1, 6, 120, 0, 0, len(entries), len(entries), 8)
    return bytes(head) + (ph if phdr else b"") + (entries if phdr else b"")


def gcc_build(tmp, name, source, *flags):
    """A real artifact from the host compiler, or None when there is none."""
    gcc = shutil.which("gcc") or shutil.which("cc")
    if not gcc or not sys.platform.startswith("linux"):
        return None
    src = os.path.join(tmp, name + ".c")
    with open(src, "w") as f:
        f.write(source)
    out = os.path.join(tmp, name)
    r = subprocess.run([gcc, *flags, src, "-o", out], capture_output=True, text=True)
    return out if r.returncode == 0 else None


def load_gate():
    spec = importlib.util.spec_from_file_location("check_docs_deps", os.path.join(HERE, "check_docs_deps.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class NativeLibraryControl(unittest.TestCase):
    """A listed native library that is a text file must fail the archive gate, as a core tool does."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.gate = load_gate()

    def put(self, name, data):
        p = os.path.join(self.tmp.name, name)
        with open(p, "wb") as f:
            f.write(data)
        return p

    def test_native_library_problem(self):
        p = self.gate.native_library_problem
        self.assertIsNone(p(self.put("good.so", elf_dyn()), "x64"))
        self.assertIsNone(p(self.put("good_flags.so", elf_dyn(flags_1=0x1)), "x64"))   # DF_1_NOW, as real libraries have
        self.assertIsNone(p(self.put("good_arm.so", elf_dyn(machine=183)), "arm64"))
        self.assertIn("is not an ELF file", p(self.put("text.so", b"this is not a library\n"), "x64"))
        self.assertIn("is not an ELF file", p(self.put("empty.so", b""), "x64"))
        self.assertIn("not a 64-bit", p(self.put("elf32.so", elf_header(klass=1)), "x64"))
        self.assertIn("not a shared object", p(self.put("exec.so", elf_dyn(e_type=2)), "x64"))
        self.assertIn("machine 183", p(self.put("arm.so", elf_dyn(machine=183)), "x64"))
        self.assertIn("is missing", p(os.path.join(self.tmp.name, "nope.so"), "x64"))

    def test_native_library_must_have_a_loadable_dynamic_section(self):
        p = self.gate.native_library_problem
        # the fabricated header the old fixtures used: right type and machine, no program headers
        self.assertIn("no program headers", p(self.put("hdr.so", elf_header()), "x64"))
        self.assertIn("no PT_DYNAMIC", p(self.put("nodyn.so", elf_dyn(dynamic=False)), "x64"))
        self.assertIn("no DT_NULL", p(self.put("unterminated.so", elf_dyn(terminated=False, flags_1=1)), "x64"))
        self.assertIn("position-independent executable", p(self.put("pie.so", elf_dyn(flags_1=0x08000001)), "x64"))
        whole = elf_dyn()
        self.assertIn("malformed", p(self.put("cut.so", whole[:130]), "x64"))
        self.assertIn("truncated", p(self.put("tiny.so", whole[:40]), "x64"))

    def test_real_shared_library_and_real_pie(self):
        lib = gcc_build(self.tmp.name, "libreal.so", "int f(void){return 1;}\n", "-shared", "-fPIC")
        pie = gcc_build(self.tmp.name, "realpie", "int main(void){return 0;}\n", "-pie", "-fPIE")
        spie = gcc_build(self.tmp.name, "realspie", "int main(void){return 0;}\n", "-static-pie", "-fPIE")
        if not (lib and pie):
            self.skipTest("needs a Linux host with gcc")
        p = self.gate.native_library_problem
        arch = "arm64" if os.uname().machine in ("aarch64", "arm64") else "x64"
        self.assertIsNone(p(lib, arch))
        self.assertIn("position-independent executable", p(pie, arch))   # ET_DYN, right machine, not a library
        if spie:
            self.assertIn("position-independent executable", p(spie, arch))
        with open(lib, "rb") as f:
            data = f.read()
        cut = self.put("cut.so", data[:200])
        self.assertIn("malformed", p(cut, arch))

    @unittest.skipIf(BASH is None, "needs bash")
    def test_archive_with_a_text_native_fails_naming_it(self):
        files = {"bin/" + n: elf_header(e_type=3) for n in CORE}
        natives = ["libobjk_crypto.so", "libobjk_diags.so", "libobjk_ml.so", "libobjk_onnx.so"]
        for n in natives:
            files["lib/native/" + n] = elf_header()
        files["lib/native/libobjk_diags.so"] = b"not a library, a text file\n"
        tgz = os.path.join(self.tmp.name, "objeck-linux-x64_2099.1.0.tgz")
        make_archive(tgz, files)
        rc, out = run(tgz, "x64")
        self.assertNotEqual(rc, 0, out)
        self.assertIn("lib/native/libobjk_diags.so is not an ELF file", out)
        for n in natives:
            if n != "libobjk_diags.so":
                self.assertNotIn("lib/native/%s is not" % n, out)
        self.assertNotIn("PASS portable check", out)

    @unittest.skipIf(BASH is None, "needs bash")
    def test_archive_native_controls(self):
        """The same archive with the diags library as a real .so, a PIE under the .so name, and a
        malformed ELF: only the first is accepted by the native check."""
        lib = gcc_build(self.tmp.name, "libreal.so", "int f(void){return 1;}\n", "-shared", "-fPIC")
        pie = gcc_build(self.tmp.name, "realpie", "int main(void){return 0;}\n", "-pie", "-fPIE")
        if not (lib and pie) or os.uname().machine not in ("x86_64", "amd64"):
            self.skipTest("needs an x86-64 Linux host with gcc")
        with open(lib, "rb") as f:
            lib_bytes = f.read()
        with open(pie, "rb") as f:
            pie_bytes = f.read()
        want = {"real .so": (lib_bytes, None),
                "PIE under the .so name": (pie_bytes, "lib/native/libobjk_diags.so is a position-independent executable"),
                "malformed ELF": (lib_bytes[:200], "lib/native/libobjk_diags.so is a malformed ELF file")}
        for label, (data, message) in want.items():
            files = {"bin/" + n: elf_dyn() for n in CORE}
            files["lib/native/libobjk_diags.so"] = data
            tgz = os.path.join(self.tmp.name, "objeck-linux-x64_2099.1.0.tgz")
            make_archive(tgz, files)
            rc, out = run(tgz, "x64")
            if message:
                self.assertIn(message, out, label + "\n" + out)
            else:
                # the gate ran to its end (it prints the archive hash) and found nothing wrong with the library
                self.assertIn("archive_sha256=", out, label + "\n" + out)
                self.assertNotIn("lib/native/libobjk_diags.so is ", out, label + "\n" + out)


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which("ldd") and shutil.which("sh"), "needs Linux ldd")
class SmokeNativeStep(unittest.TestCase):
    def test_a_text_native_library_is_not_self_contained(self):
        """Step 5 of smoke.sh grepped ldd's output for 'not found' and ignored its status, so a text
        file in place of a library ('not a dynamic executable') passed."""
        with open(os.path.join(HERE, "..", "packaging", "portable-linux", "smoke.sh"), encoding="utf-8") as f:
            text = f.read()
        a = text.index('step "5. native libraries"')
        b = text.index('step "6.')
        with tempfile.TemporaryDirectory() as tmp:
            native = os.path.join(tmp, "lib", "native")
            os.makedirs(native)
            for n in ("crypto", "diags", "ml", "onnx", "odbc", "lame", "sdl", "opencv"):
                with open(os.path.join(native, "libobjk_%s.so" % n), "w") as f:
                    f.write("not a library, a text file\n")
            script = ('fails=0\nok() { echo "  ok: $*"; }\nbad() { echo "  FAIL: $*"; fails=$((fails + 1)); }\n'
                      'step() { :; }\nOBJECK=%s\ncd %s\n' % (tmp, tmp)) + text[a:b] + '\necho "fails=$fails"\n'
            r = subprocess.run(["sh", "-c", script], capture_output=True, text=True)
        out = r.stdout + r.stderr
        self.assertIn("libobjk_diags.so could not be inspected by ldd", out)
        self.assertNotIn("ok: libobjk_diags.so is self-contained", out)
        self.assertIn("fails=8", out)


class SmokeIsBound(unittest.TestCase):
    def test_the_distro_smoke_runs_the_gate_first_and_records_the_hash(self):
        with open(SMOKE, encoding="utf-8") as f:
            text = f.read()
        gate = text.index("check_portable_archive.sh\" --sha256-out")
        unpack = text.index('tar -xzf "$TGZ" -C "$WORK/pkg"')
        self.assertLess(gate, unpack, "the gate must run before the archive is unpacked for the smoke")
        self.assertIn("ARCHIVE_SHA256", text)
        final = [l for l in text.splitlines() if l.startswith('echo "PASS ($MODE)')]
        self.assertEqual(len(final), 1)
        self.assertIn("$ARCHIVE_SHA256", final[0], "the final PASS line must carry the archive hash")


if __name__ == "__main__":
    unittest.main()
