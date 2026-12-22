#!/usr/bin/env python3
"""
Console->ReadBuffer returns what it read, 0 at the end of the input and -1 when the read failed.

Usage: check_console_read_failure.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read from the
sibling lib/ directory, as check_console_read_offset.py does.

The Byte[] read returned 0 for a failed read as well as for the end, and the Char[] read -1 for
both. The Byte[] read also returned 1 for a whole read of any size, and dropped the bytes of a
read that the end cut short, returning 0 for it. The regression runner cannot control a test's
stdin, so this feeds it in: a file opened for writing only is a standard input that every read
is refused on, on every system.

ReadLine returns Nil for both; Console->IsOK() and GetLastError() tell. They are checked after a
refused read, a closed standard input, and one that fails part way through: a locked region of a
file on Windows, and on Linux this process's memory, read past the end of the stack. The read
for the rest of a character that the count cut can fail too: the first byte of one is then the
last that can be read.

On Windows each case runs with standard input as text (the default) and as OBJECK_STDIO=binary;
text arrives as UTF-16, two bytes a character, so byte counts are doubled there.
"""

import ctypes
import mmap
import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 120

PROGRAM = """class ConsoleReadFailure {
  function : Main(args : String[]) ~ Nil {
    out := "";
    for(i := 0; i < 3; i += 1;) {
      got := 0;
      if(args[0]->Equals("bytes")) {
        buffer := Byte->New[8];
        got := System.IO.Console->ReadBuffer(0, 8, buffer);
        first := buffer[0]->As(Int);
        out += "{$got}/{$first} ";
      }
      else if(args[0]->Equals("cut")) {
        # 4096 bytes, the last of them the first of a character
        buffer := Char->New[4096];
        got := System.IO.Console->ReadBuffer(0, 4096, buffer);
        last := got > 0 ? buffer[got - 1]->As(Int) : 0;
        ok := System.IO.Console->IsOK();
        out += "{$got}/{$last}/{$ok} ";
      }
      else if(args[0]->Equals("lines")) {
        line := System.IO.Console->ReadLine();
        while(line <> Nil) {
          got += 1;
          line := System.IO.Console->ReadLine();
        };
        ok := System.IO.Console->IsOK();
        zero := System.IO.Console->GetLastError() = 0;
        System.IO.Console->ClearError();
        cleared := System.IO.Console->IsOK();
        "reads={$got}/{$ok}/{$zero}/{$cleared}"->PrintLine();
        return;
      }
      else {
        buffer := Char->New[8];
        got := System.IO.Console->ReadBuffer(0, 8, buffer);
        first := buffer[0]->As(Int);
        out += "{$got}/{$first} ";
      };
    };
    ok := System.IO.Console->IsOK();
    "reads={$out}{$ok}"->PrintLine();
  }
}
"""


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    for exe in (obc, obr):
        if not os.path.isfile(exe):
            print("FAIL: missing " + exe)
            return 1

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib") + os.sep
    env.pop("OBJECK_STDIO", None)
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "console_read_failure.obs")
        obe = os.path.join(tmp, "console_read_failure.obe")
        with open(src, "w", newline="\n") as f:
            f.write(PROGRAM)
        p = subprocess.run([obc, "-src", src, "-dest", obe], cwd=bin_dir, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        if p.returncode != 0 or not os.path.isfile(obe):
            print("FAIL: the fixture did not compile\n" + p.stdout.decode("utf-8", "replace"))
            return 1

        def reads(kind, text, mode, use=None):
            """The three reads of the program; 'text' None is an input that cannot be read, 'use' one that is open."""
            run_env = dict(env)
            if mode == "binary":
                run_env["OBJECK_STDIO"] = "binary"
            path = os.path.join(tmp, "stdin.txt")
            with open(path, "wb") as f:
                f.write(text or b"")
            with use or open(path, "ab" if text is None else "rb") as stdin:
                p = subprocess.run([obr, obe, kind], cwd=tmp, env=run_env, stdin=stdin,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            out = p.stdout.decode("utf-8", "replace")
            got = [l for l in out.splitlines() if l.startswith("reads=")]
            return got[0][6:].strip() if p.returncode == 0 and got else "exit %d: %s" % (p.returncode, out)

        def partial():
            """A standard input of which a part can be read, and what to call when done with it."""
            if os.name == "nt":
                import msvcrt
                path = os.path.join(tmp, "part.txt")
                with open(path, "wb") as f:
                    f.write((b" " * 98 + b"\r\n") * 1000)
                locked = open(path, "r+b")
                locked.seek(65536)
                msvcrt.locking(locked.fileno(), msvcrt.LK_NBLCK, 1)

                def unlock():
                    locked.seek(65536)
                    msvcrt.locking(locked.fileno(), msvcrt.LK_UNLCK, 1)
                    locked.close()
                return open(path, "rb"), unlock
            with open("/proc/self/maps") as maps:
                end = [int(l.split()[0].split("-")[1], 16) for l in maps if "[stack]" in l][0]
            memory = open("/proc/self/mem", "rb", buffering=0)
            memory.seek(end - 6000)
            return memory, lambda: None

        def cut():
            """A standard input of 4096 bytes that ends inside a character with a failure."""
            content = b"a" * 4095 + b"\xe2"
            if os.name == "nt":
                import msvcrt
                path = os.path.join(tmp, "cut.txt")
                with open(path, "wb") as f:
                    f.write(content + b"\x82\xac")
                locked = open(path, "r+b")
                locked.seek(4096)
                msvcrt.locking(locked.fileno(), msvcrt.LK_NBLCK, 1)

                def unlock():
                    locked.seek(4096)
                    msvcrt.locking(locked.fileno(), msvcrt.LK_UNLCK, 1)
                    locked.close()
                return open(path, "rb", buffering=0), unlock
            # the end of a page of this process's memory, with nothing mapped after it
            libc = ctypes.CDLL(None)
            libc.mmap.restype = ctypes.c_void_p
            libc.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_long]
            libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            size = mmap.PAGESIZE
            at = libc.mmap(None, 2 * size, mmap.PROT_READ | mmap.PROT_WRITE, mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS, -1, 0)
            libc.munmap(at + size, size)
            ctypes.memmove(at + size - 4096, content, 4096)
            memory = open("/proc/self/mem", "rb", buffering=0)
            memory.seek(at + size - 4096)
            return memory, lambda: None

        def expect(what, got, want):
            if got != want:
                print("FAIL: %s: expected %r, got %r" % (what, want, got))
                return 1
            return 0

        for mode in (("text", "binary") if os.name == "nt" else ("binary",)):
            wide = 2 if mode == "text" else 1
            for name, kind, text, want in (
                    ("a refused read of bytes", "bytes", None, "-1/0 -1/0 -1/0 false"),
                    ("a refused read of characters", "chars", None, "-1/0 -1/0 -1/0 false"),
                    ("an empty input, bytes", "bytes", b"", "0/0 0/0 0/0 true"),
                    ("an empty input, characters", "chars", b"", "0/0 0/0 0/0 true"),
                    ("bytes and then the end", "bytes", b"abc", "%d/97 0/0 0/0 true" % (3 * wide)),
                    ("characters and then the end", "chars", b"abc", "3/97 0/0 0/0 true"),
                    ("a whole read of bytes", "bytes", b"abcdefgh"[:8 // wide], "8/97 0/0 0/0 true"),
                    ("a whole read of characters", "chars", b"abcdefgh", "8/97 0/0 0/0 true"),
                    ("a refused read of a line", "lines", None, "0/false/false/true"),
                    ("no lines", "lines", b"", "0/true/true/true"),
                    ("lines, the last one not ended", "lines", b"one\n\nthree", "3/true/true/true")):
                got = reads(kind, text, mode)
                if got != want:
                    failures += 1
                    print("FAIL: %s (%s): expected %r, got %r" % (name, mode, want, got))

            if os.name == "nt" or sys.platform.startswith("linux"):
                stdin, done = partial()
                try:
                    count, _, rest = reads("lines", b"", mode, stdin).partition("/")
                finally:
                    done()
                failures += expect("lines of an input that fails part way (%s)" % mode, rest, "false/false/true")
                if os.name == "nt":
                    failures += expect("which are some of them (%s)" % mode, 0 < int(count or 0) < 1000, True)

        if os.name == "nt" or sys.platform.startswith("linux"):
            stdin, done = cut()
            try:
                got = reads("cut", b"", "binary", stdin)
            finally:
                done()
            failures += expect("a character that a failure cuts", got, "4095/97/false -1/0/false -1/0/false false")

        if os.name != "nt":
            # no standard input at all; the descriptor is not left for a file the VM opens to take
            p = subprocess.run(["/bin/sh", "-c", 'exec "$0" "$1" lines <&-', obr, obe], cwd=tmp, env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            got = [l for l in p.stdout.decode("utf-8", "replace").splitlines() if l.startswith("reads=")]
            failures += expect("a closed standard input", got, ["reads=0/false/false/true"])

    if failures:
        print("FAIL: %d" % failures)
        return 1
    print("PASS: Console->ReadBuffer tells a failed read from the end of the input")
    return 0


if __name__ == "__main__":
    sys.exit(main())
