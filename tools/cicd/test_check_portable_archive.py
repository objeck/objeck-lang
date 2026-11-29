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


def usable_bash(candidate, isfile=os.path.isfile):
    """A candidate bash that exists and is not WSL's launcher (System32 or the WindowsApps alias): the
    SAME test for every candidate, GIT_BASH included, so an environment variable cannot select the
    launcher this function exists to exclude."""
    if not candidate or not isfile(candidate):
        return False
    low = candidate.lower().replace("/", chr(92))
    return not any(part in low for part in (chr(92) + "system32" + chr(92), chr(92) + "windowsapps" + chr(92)))


def find_bash(environ=None, nt=None, which=shutil.which, isfile=os.path.isfile):
    """A bash that can run the script by its Windows path. On Windows, System32 bash.exe (and
    the WindowsApps alias) is WSL's launcher: it gets a Windows path with the backslashes eaten,
    finds no such script, and every test here fails (failures=7, errors=1). PowerShell's PATH puts
    System32 before Git's usr bin, so local_ci.py run from PowerShell picked it and run from Git
    Bash did not, which looked like a flake. Prefer Git Bash; never take the WSL launcher."""
    environ = os.environ if environ is None else environ
    if not (os.name == "nt" if nt is None else nt):
        return which("bash")
    git = which("git")
    candidates = [environ.get("GIT_BASH")]
    if git:
        # <Git>/cmd/git.exe or <Git>/bin/git.exe or <Git>/mingw64/bin/git.exe
        two_up = os.path.dirname(os.path.dirname(git))
        for root in (two_up, os.path.dirname(two_up)):
            candidates += [os.path.join(root, "bin", "bash.exe"), os.path.join(root, "usr", "bin", "bash.exe")]
    candidates += [r"C:\Program Files\Git\bin\bash.exe", r"C:\Program Files (x86)\Git\bin\bash.exe"]
    for candidate in candidates:
        if usable_bash(candidate, isfile):
            return candidate
    found = which("bash")
    return found if usable_bash(found, isfile) else None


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



class FindBash(unittest.TestCase):
    """GIT_BASH used to be accepted before the WSL-launcher rejection that only the PATH fallback applied (FINAL-9)."""
    SYS32 = r"C:\Windows\System32\bash.exe"
    APPS = r"C:\Users\x\AppData\Local\Microsoft\WindowsApps\bash.exe"
    GIT = r"C:\Program Files\Git\bin\bash.exe"

    def pick(self, git_bash, existing, path_bash=None):
        return find_bash(environ={"GIT_BASH": git_bash} if git_bash else {}, nt=True,
                         which=lambda name: {"git": None, "bash": path_bash}.get(name),
                         isfile=lambda p: p in existing)

    def test_the_wsl_launcher_is_refused_even_through_git_bash(self):
        self.assertIsNone(self.pick(self.SYS32, {self.SYS32}))
        self.assertIsNone(self.pick(self.APPS, {self.APPS}))
        self.assertIsNone(self.pick(self.SYS32.lower().replace(chr(92), "/"), {self.SYS32.lower().replace(chr(92), "/")}))

    def test_a_real_git_bash_in_the_variable_is_taken(self):
        self.assertEqual(self.pick(self.GIT, {self.GIT, self.SYS32}), self.GIT)

    def test_the_launcher_in_the_variable_does_not_hide_a_good_candidate(self):
        # GIT_BASH names the launcher; the standard Git for Windows location is used instead
        self.assertEqual(self.pick(self.SYS32, {self.SYS32, self.GIT}), self.GIT)

    def test_the_path_fallback_refuses_the_launcher_too(self):
        self.assertIsNone(self.pick(None, {self.SYS32}, path_bash=self.SYS32))
        self.assertEqual(self.pick(None, {"D:/tools/bash.exe"}, path_bash="D:/tools/bash.exe"), "D:/tools/bash.exe")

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


def elf_dyn(machine=62, e_type=3, flags_1=None, phdr=True, dynamic=True, terminated=True, load=True):
    """A SYNTHETIC ELF64 file: header, a PT_LOAD covering the whole file (when load), a PT_DYNAMIC and
    a dynamic section ending in DT_NULL (with DT_FLAGS_1 when flags_1 is given). It is what the
    structural checks read, not something the loader could run: use it for negative shapes and for
    unit-level positives on a host with no compiler; archives are proven with gcc-built files."""
    import struct
    entries = b""
    if flags_1 is not None:
        entries += struct.pack("<qQ", 0x6ffffffb, flags_1)
    if terminated:
        entries += struct.pack("<qQ", 0, 0)
    entries = entries or bytes(16)
    count = (2 if load else 1) if phdr else 0
    base = 64 + 56 * count
    total = base + len(entries)
    head = bytearray(elf_header(machine=machine, e_type=e_type))
    head[0x20:0x28] = struct.pack("<Q", 64 if phdr else 0)
    head[0x36:0x3a] = struct.pack("<HH", 56, count)
    ph = b""
    if phdr and load:
        ph += struct.pack("<IIQQQQQQ", 1, 5, 0, 0, 0, total, total, 4096)
    if phdr:
        ph += struct.pack("<IIQQQQQQ", 2 if dynamic else 1 if not load else 4, 6, base, base, base, len(entries), len(entries), 8)
    return bytes(head) + ph + (entries if phdr else b"")


def patch_dynamic_vaddr(data, delta):
    """A copy of an ELF64 file with PT_DYNAMIC.p_vaddr moved by delta and nothing else changed."""
    import struct
    out = bytearray(data)
    phoff, = struct.unpack_from("<Q", out, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", out, 0x36)
    for i in range(phnum):
        at = phoff + i * phentsize
        if struct.unpack_from("<I", out, at)[0] == 2:
            vaddr, = struct.unpack_from("<Q", out, at + 16)
            struct.pack_into("<Q", out, at + 16, vaddr + delta)
            return bytes(out)
    raise AssertionError("no PT_DYNAMIC to patch")


def patch_load_vaddr(data, delta, which="first_non_dynamic"):
    """A copy of an ELF64 file with p_vaddr of one PT_LOAD moved by delta, nothing else changed: the first
    PT_LOAD that does NOT hold the dynamic table (so the table checks still pass), or the one that does."""
    import struct
    out = bytearray(data)
    phoff, = struct.unpack_from("<Q", out, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", out, 0x36)
    heads = [phoff + i * phentsize for i in range(phnum)]
    dyn_off = next(struct.unpack_from("<Q", out, h + 8)[0] for h in heads if struct.unpack_from("<I", out, h)[0] == 2)
    for h in heads:
        if struct.unpack_from("<I", out, h)[0] != 1:
            continue
        off, = struct.unpack_from("<Q", out, h + 8)
        fsz, = struct.unpack_from("<Q", out, h + 32)
        holds = off <= dyn_off < off + fsz
        if holds == (which == "dynamic"):
            va, = struct.unpack_from("<Q", out, h + 16)
            struct.pack_into("<Q", out, h + 16, va + delta)
            return bytes(out)
    raise AssertionError("no matching PT_LOAD to patch")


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
        # a PT_DYNAMIC header and a DT_NULL entry with nothing for the loader to map (the finding of
        # the second look at PR #1913): accepted by the first version of the check
        self.assertIn("no PT_LOAD", p(self.put("noload.so", elf_dyn(load=False)), "x64"))
        import struct
        lying = bytearray(elf_dyn())
        lying[64 + 32:64 + 40] = struct.pack("<Q", 1)   # the PT_LOAD claims one byte of file
        self.assertIn("not inside any PT_LOAD", p(self.put("lying.so", bytes(lying)), "x64"))
        past = bytearray(elf_dyn())
        past[64 + 32:64 + 40] = struct.pack("<Q", 10 ** 6)
        self.assertIn("extends past the end", p(self.put("past.so", bytes(past)), "x64"))
        self.assertIn("virtual address", p(self.put("vaddr.so", patch_dynamic_vaddr(elf_dyn(), 0x10000000)), "x64"))
        self.assertIn("not congruent", p(self.put("incong.so", patch_load_vaddr(elf_dyn(), 1, "dynamic")), "x64"))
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
        # the dynamic table is inside a PT_LOAD IN THE FILE, but its virtual address is not: the loader
        # reads it at the virtual address (second look, round 5). Only PT_DYNAMIC.p_vaddr is changed.
        for label, delta in (("far outside every segment", 0x10000000), ("inside the segment but at another offset", 8)):
            bent = self.put("bent.so", patch_dynamic_vaddr(data, delta))
            self.assertIn("virtual address", p(bent, arch), label)
        self.assertIsNone(p(self.put("same.so", patch_dynamic_vaddr(data, 0)), arch))   # the patcher itself is neutral
        # FINAL-4: a load segment that does NOT hold the dynamic table, its virtual address off by ONE byte:
        # the table checks pass, the loader refuses it (p_vaddr and p_offset incongruent modulo the page size)
        one = self.put("onebyte.so", patch_load_vaddr(data, 1))
        self.assertIn("not congruent", p(one, arch))
        self.assertIsNone(p(self.put("neutral.so", patch_load_vaddr(data, 0)), arch))
        self.assertIsNone(p(self.put("pageshift.so", patch_load_vaddr(data, 0x1000)), arch))   # page-congruent: loadable
        # a 64 KiB-page library (aarch64 builds) is accepted; a shift of less than its page is not
        big = gcc_build(self.tmp.name, "libbig.so", "int f(void){return 1;}"+chr(10), "-shared", "-fPIC", "-Wl,-z,max-page-size=65536")
        if big:
            with open(big, "rb") as f:
                bigdata = f.read()
            self.assertIsNone(p(big, arch))
            self.assertIn("not congruent", p(self.put("big1.so", patch_load_vaddr(bigdata, 0x1000)), arch))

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

    def real_tree(self):
        """Real gcc-built files for a one-binary, one-library release tree, and a manifest that names
        them: the archive passes the FULL gate (ELF checks, symbol floors, linked sonames, PIE,
        RELRO, BIND_NOW, no executable stack). None when this host cannot build them."""
        if not sys.platform.startswith("linux"):
            self.skipTest("needs a Linux host with gcc")
        arch = {"x86_64": "x64", "amd64": "x64", "aarch64": "arm64", "arm64": "arm64"}.get(os.uname().machine)
        hard = ("-Wl,-z,relro,-z,now", "-Wl,-z,noexecstack")
        exe = gcc_build(self.tmp.name, "obc", "int main(void){return 0;}\n", "-pie", "-fPIE", *hard)
        lib = gcc_build(self.tmp.name, "libreal.so", "int f(void){return 1;}\n", "-shared", "-fPIC", *hard)
        pie = gcc_build(self.tmp.name, "realpie", "int main(void){return 0;}\n", "-pie", "-fPIE", *hard)
        if not (arch and exe and lib and pie):
            self.skipTest("needs a Linux host with gcc")
        import json
        with open(os.path.join(HERE, "..", "..", "core", "release", "runtime_deps.json"), encoding="utf-8") as f:
            manifest = json.load(f)
        rel = manifest["linux"]["release"]
        rel.update({"core_binaries": ["obc"], "core_sonames": [], "self_contained_natives": ["libobjk_diags.so"],
                    "max_symbol_versions": {"GLIBC": "99.0"}, "sonames": {"x64": [], "arm64": []}})
        mpath = os.path.join(self.tmp.name, "runtime_deps_test.json")
        with open(mpath, "w") as f:
            json.dump(manifest, f)
        data = {}
        for name, path in (("exe", exe), ("lib", lib), ("pie", pie)):
            with open(path, "rb") as f:
                data[name] = f.read()
        return arch, mpath, data

    def scratch_repo(self, mpath, broken=False):
        """A throwaway repo holding the production wrapper, the production checker and a manifest that
        names the tiny fixture tree. The production entry point reads only the manifest next to its own
        checker, so the fixture needs a scratch repo: there is no override to point it elsewhere."""
        root = os.path.join(self.tmp.name, "scratch" + ("_broken" if broken else ""))
        for d in ("tools/packaging", "tools/cicd", "core/release"):
            os.makedirs(os.path.join(root, d), exist_ok=True)
        shutil.copy(os.path.join(HERE, "check_docs_deps.py"), os.path.join(root, "tools", "cicd"))
        shutil.copy(mpath, os.path.join(root, "core", "release", "runtime_deps.json"))
        with open(SCRIPT, encoding="utf-8") as f:
            text = f.read()
        if broken:
            marker = 'echo "archive=$(basename "$TGZ")"'
            self.assertIn(marker, text)
            text = text.replace(marker, marker + chr(10) + 'die "simulated failure after the hash"', 1)
        script = os.path.join(root, "tools", "packaging", "check_portable_archive.sh")
        with open(script, "w", encoding="utf-8", newline=chr(10)) as f:
            f.write(text)
        return script

    def archive_run(self, arch, script, native_bytes, exe_bytes, env_extra=None):
        tgz = os.path.join(self.tmp.name, "objeck-linux-%s_2099.1.0.tgz" % arch)
        make_archive(tgz, {"bin/obc": exe_bytes, "lib/native/libobjk_diags.so": native_bytes})
        env = dict(os.environ, PYTHON=sys.executable)
        env.update(env_extra or {})
        r = subprocess.run([BASH, script, tgz, arch], capture_output=True, text=True, env=env)
        return r.returncode, r.stdout + r.stderr, tgz

    def assert_full_pass(self, rc, out, tgz):
        """A positive case must exit 0 AND print the final PASS line carrying the archive hash."""
        self.assertEqual(rc, 0, out)
        self.assertIn("PASS portable check", out)
        self.assertIn("sha256 " + sha(tgz), out)

    @unittest.skipIf(BASH is None, "needs bash")
    def test_archive_with_real_files_passes_the_full_gate_and_each_bad_native_fails_specifically(self):
        arch, mpath, d = self.real_tree()
        script = self.scratch_repo(mpath)
        rc, out, tgz = self.archive_run(arch, script, d["lib"], d["exe"])
        self.assert_full_pass(rc, out, tgz)
        bad = {
            "PIE under the .so name": (d["pie"], "lib/native/libobjk_diags.so is a position-independent executable"),
            "truncated real library": (d["lib"][:200], "lib/native/libobjk_diags.so is a malformed ELF file"),
            "header and PT_DYNAMIC, no PT_LOAD": (elf_dyn(load=False), "lib/native/libobjk_diags.so is a malformed ELF file (no PT_LOAD"),
            "text file": (b"not a library, a text file" + bytes([10]), "lib/native/libobjk_diags.so is not an ELF file"),
        }
        for label, (data, message) in bad.items():
            rc, out, tgz = self.archive_run(arch, script, data, d["exe"])
            self.assertNotEqual(rc, 0, label + chr(10) + out)
            self.assertIn(message, out, label + chr(10) + out)
            self.assertNotIn("PASS portable check", out, label)

    @unittest.skipIf(BASH is None, "needs bash")
    def test_the_positive_case_catches_a_wrapper_that_fails_right_after_the_hash(self):
        """The wrapper prints archive_sha256= before it unpacks or checks anything, so a positive test
        that looked only for the hash would pass a wrapper that died next. Run the positive archive
        through a copy of the wrapper broken that way: the positive assertions must fail."""
        arch, mpath, d = self.real_tree()
        broken = self.scratch_repo(mpath, broken=True)
        rc, out, tgz = self.archive_run(arch, broken, d["lib"], d["exe"])
        self.assertIn("archive_sha256=", out)          # what the old positive case looked for: present
        self.assertNotEqual(rc, 0)
        with self.assertRaises(AssertionError):
            self.assert_full_pass(rc, out, tgz)


    @unittest.skipIf(BASH is None, "needs bash")
    def test_an_inherited_override_variable_cannot_weaken_the_release_verdict(self):
        """The weak fixture archive (one tool, one library) passes under its own scratch manifest. Run it
        through the PRODUCTION entry point with OBJECK_TEST_RUNTIME_DEPS pointing at that manifest, as a
        developer or CI environment might leave it: the checker must ignore the variable, hold the archive
        to the checked-in manifest (six tools, four natives, the release floors) and fail."""
        arch, mpath, d = self.real_tree()
        rc, out, tgz = self.archive_run(arch, SCRIPT, d["lib"], d["exe"],
                                        env_extra={"OBJECK_TEST_RUNTIME_DEPS": mpath})
        self.assertNotEqual(rc, 0, out)
        self.assertNotIn("PASS portable check", out)
        self.assertNotIn("test manifest", out)
        self.assertIn("bin/obd is missing", out)   # a tool only the production manifest requires
        # and with the scratch manifest in place of the production one the same archive does pass
        rc, out, tgz = self.archive_run(arch, self.scratch_repo(mpath), d["lib"], d["exe"])
        self.assert_full_pass(rc, out, tgz)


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
