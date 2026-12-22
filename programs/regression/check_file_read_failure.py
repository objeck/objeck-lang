#!/usr/bin/env python3
"""
A file read that fails part way is an error, and not the end of the file.

Usage: check_file_read_failure.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read from the
sibling lib/ directory, as check_console_read_failure.py does.

ReadBuffer returned 0 for a failure as for the end, ReadLine returned the part of a line before
the failure as a line, and ReadFile and ReadBinaryFile returned zeros for the rest of the file.
file_read_failure.obs has files that no byte can be read of; these need another process:

- Windows: a file with a locked region. Reads before it work, one that touches it is refused.
  obc and obr read their own input the same way, so a source and a program are tried too.
- Linux: a terminal whose other side goes away, which answers EIO after what was sent.
- elsewhere the terminal ends without an error, and there is nothing to test.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 120
LOCK_AT = 65536

PROGRAM = """use System.IO, System.IO.Filesystem, Data.JSON.Stream;
class FileReadPart {
  function : Main(args : String[]) ~ Nil {
    mode := args[0];
    if(mode->Equals("text")) {
      ok := FileReader->ReadFile(args[1]) <> Nil;
      "result={$ok}"->PrintLine();
      return;
    };
    if(mode->Equals("binary")) {
      ok := FileReader->ReadBinaryFile(args[1]) <> Nil;
      "result={$ok}"->PrintLine();
      return;
    };
    if(mode->Equals("command")) {
      ok := Runtime->CommandOutput("echo hi")->GetStatus() = 0;
      "result={$ok}"->PrintLine();
      return;
    };
    reader := FileReader->New(args[1]);
    "ready"->PrintLine();
    Console->Flush();
    Console->ReadLine();
    some := false;
    if(mode->Equals("bytes")) {
      buffer := Byte->New[4096];
      got := reader->ReadBuffer(0, 4096, buffer);
      while(got > 0) {
        some := true;
        got := reader->ReadBuffer(0, 4096, buffer);
      };
      ok := reader->IsOK();
      "result={$some}/{$got}/{$ok}"->PrintLine();
    }
    else if(mode->Equals("chars")) {
      buffer := Char->New[4096];
      got := reader->ReadBuffer(0, 4096, buffer);
      while(got > 0) {
        some := true;
        got := reader->ReadBuffer(0, 4096, buffer);
      };
      ok := reader->IsOK();
      "result={$some}/{$got}/{$ok}"->PrintLine();
    }
    else if(mode->Equals("lines")) {
      count := 0;
      line := reader->ReadLine();
      while(line <> Nil) {
        count += 1;
        line := reader->ReadLine();
      };
      ok := reader->IsOK();
      "result={$count}/{$ok}"->PrintLine();
    }
    else {
      stream := StreamParser->New(reader);
      while(stream->Next()) {};
      ok := <>stream->HasError();
      "result={$ok}"->PrintLine();
    };
    reader->Close();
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
    if os.name != "nt" and not sys.platform.startswith("linux"):
        print("PASS: not tested on this system: a file read that fails part way")
        return 0

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib") + os.sep
    env.pop("OBJECK_STDIO", None)
    failures = []

    def run(args, cwd):
        p = subprocess.run(args, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        return p.returncode, p.stdout.decode("utf-8", "replace")

    def result(out):
        got = [l for l in out.splitlines() if l.startswith("result=")]
        return got[0][7:].strip() if got else out

    def check(what, got, want):
        if got != want:
            failures.append(what)
            print("FAIL: %s: expected %r, got %r" % (what, want, got))

    def ask(obe, mode, path, cwd, meanwhile):
        """Runs the program, and 'meanwhile' once it has opened the file."""
        p = subprocess.Popen([obr, obe, mode, path], cwd=cwd, env=env, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            p.stdout.readline()
            meanwhile()
            out, _ = p.communicate(b"\n", timeout=TIMEOUT)
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()
        return result(out.decode("utf-8", "replace"))

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "part.obs")
        obe = os.path.join(tmp, "part.obe")
        with open(src, "w", newline="\n") as f:
            f.write(PROGRAM)
        code, out = run([obc, "-src", src, "-lib", "json,json_stream", "-dest", obe], bin_dir)
        if code != 0 or not os.path.isfile(obe):
            print("FAIL: the fixture did not compile\n" + out)
            return 1

        if os.name == "nt":
            import msvcrt

            def lock(path, on, at=LOCK_AT):
                f = open(path, "r+b")
                f.seek(at)
                if on:
                    msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
                return f

            def unlock(f, on, at=LOCK_AT):
                if on:
                    f.seek(at)
                    msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
                f.close()

            # 1000 lines of 100 bytes, white space with a JSON value on the first
            data = os.path.join(tmp, "data.txt")
            with open(data, "wb") as f:
                f.write(b"[1]" + b" " * 96 + b"\n" + (b" " * 99 + b"\n") * 999)

            for on in (False, True):
                f = lock(data, on)
                note = "a locked region, " if on else "the whole file, "
                try:
                    for mode in ("bytes", "chars"):
                        check(note + mode, ask(obe, mode, data, tmp, lambda: None),
                              "true/-1/false" if on else "true/0/true")
                    got = ask(obe, "lines", data, tmp, lambda: None)
                    count, _, ok = got.partition("/")
                    # the line the region cuts is not a line
                    check(note + "lines", (count.isdigit() and int(count) <= LOCK_AT // 100 and int(count) > 0, ok)
                          if on else got, (True, "false") if on else "1000/true")
                    check(note + "json", ask(obe, "json", data, tmp, lambda: None), "false" if on else "true")
                    for mode in ("text", "binary"):
                        check(note + mode, result(run([obr, obe, mode, data], tmp)[1]), "false" if on else "true")
                finally:
                    unlock(f, on)

            # a source and a program of which only a part can be read
            big = os.path.join(tmp, "big.obs")
            with open(big, "w", newline="\n") as f:
                f.write("class Big { function : Main(args : String[]) ~ Nil { \"whole\"->PrintLine(); } }\n")
                f.write(("# " + "x" * 97 + "\n") * 1000)
            big_obe = os.path.join(tmp, "big.obe")
            for on in (False, True):
                f = lock(big, on)
                code, out = run([obc, "-src", big, "-dest", big_obe], bin_dir)
                unlock(f, on)
                check("compiling a source %s" % ("with a locked region" if on else "that is whole"),
                      code == 0, not on)

            # nowhere to put a command's output: it does not run, and used to say that it had
            check("a command", result(run([obr, obe, "command"], tmp)[1]), "true")
            saved = {name: env.get(name) for name in ("TMP", "TEMP")}
            env.update(dict.fromkeys(saved, os.path.join(tmp, "missing")))
            check("a command with no temporary directory", result(run([obr, obe, "command"], tmp)[1]), "false")
            for name, value in saved.items():
                env.pop(name, None) if value is None else env.update({name: value})

            f = lock(obe, True, os.path.getsize(obe) - 1)
            code, out = run([obr, obe, "text", data], tmp)
            unlock(f, True, os.path.getsize(obe) - 1)
            check("running a program with a locked region", (code != 0, "Unable to read file" in out), (True, True))
        else:
            import pty
            import tty

            for mode, sent, want in (("bytes", b"one\ntw", "true/-1/false"),
                                     ("chars", b"one\ntw", "true/-1/false"),
                                     ("lines", b"one\ntw", "1/false"),
                                     ("json", b"[1]\n", "false")):
                master, slave = pty.openpty()
                tty.setraw(slave)
                path = os.ttyname(slave)

                def leave():
                    os.write(master, sent)
                    os.close(master)

                check("a terminal that went away, " + mode, ask(obe, mode, path, tmp, leave), want)
                os.close(slave)

    if failures:
        print("FAIL: %d" % len(failures))
        return 1
    print("PASS: a file read that fails part way is not the end of the file")
    return 0


if __name__ == "__main__":
    sys.exit(main())
