#!/usr/bin/env python3
"""
A file read that fails part way is an error, and not the end of the file.

Usage: check_file_read_failure.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read from the
sibling lib/ directory, as check_console_read_failure.py does.

ReadBuffer returned 0 for a failure as for the end, ReadLine returned the part of a line before
the failure as a line, and ReadFile and ReadBinaryFile returned zeros for the rest of the file.
file_read_failure.obs has files that no byte can be read of; these can be read in part:

- Windows: a file with a locked region. Reads before it work, one that touches it is refused.
  obc, obr and obd read their own input the same way, so a source, a program, obr's @file of
  arguments, a TLS server's certificate and key, and the source obd lists are tried too.
- Linux: the memory of the process as a file, from a place near the end of the stack: the stack is
  read, and what is after it is not there (EIO).
- elsewhere there is no such file, and nothing to test.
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
  # the end of the stack's line in the map: "7ffc0000-7ffd0000 rw-p ... [stack]"
  function : StackEnd() ~ Int {
    end := 0;
    maps := FileReader->New("/proc/self/maps");
    line := maps->ReadLine();
    while(line <> Nil) {
      if(line->Has("[stack]")) {
        for(i := line->Find('-') + 1; line->Get(i) <> ' '; i += 1;) {
          digit := line->Get(i)->As(Int);
          end := end * 16 + (digit > 57 ? digit - 87 : digit - 48);
        };
      };
      line := maps->ReadLine();
    };
    maps->Close();
    return end;
  }

  function : Main(args : String[]) ~ Nil {
    mode := args[0];
    if(mode->StartsWith("@")) {
      "result={$mode}"->PrintLine();
      return;
    };
    start := 0;
    if(args[1]->Equals("/proc/self/mem")) {
      start := StackEnd() - 6000;
    };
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
    if(mode->Equals("count")) {
      count := args->Size();
      last := args[count - 1];
      "result={$count}/{$last}"->PrintLine();
      return;
    };
    if(mode->Equals("tls")) {
      server := System.IO.Net.TCPSecureSocketServer->New(args[1], args[2], "", 0);
      ok := server->Listen();
      server->Close();
      "result={$ok}"->PrintLine();
      return;
    };
    if(mode->Equals("command")) {
      ok := Runtime->CommandOutput("echo hi")->GetStatus() = 0;
      "result={$ok}"->PrintLine();
      return;
    };
    reader := FileReader->New(args[1]);
    if(start > 0) {
      reader->Seek(start);
    };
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
    obd = os.path.join(bin_dir, "obd" + EXE)
    for exe in (obc, obr, obd):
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

    def listing(obe, folder):
        """What obd says when it is asked for the first lines of big.obs."""
        p = subprocess.run([obd, "-b", obe, "-src", folder], cwd=folder, env=env, input=b"l big.obs:1\nq\n",
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        return p.stdout.decode("utf-8", "replace")

    def ask(obe, mode, path, cwd):
        return result(run([obr, obe, mode, path], cwd)[1])

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "part.obs")
        obe = os.path.join(tmp, "part.obe")
        with open(src, "w", newline="\n") as f:
            f.write(PROGRAM)
        code, out = run([obc, "-src", src, "-lib", "json,json_stream", "-dest", obe], bin_dir)
        if code != 0 or not os.path.isfile(obe):
            print("FAIL: the fixture did not compile\n" + out)
            return 1

        # obr's @file: the arguments are its lines. One that is not there is an argument like others
        with open(os.path.join(tmp, "args.txt"), "wb") as f:
            f.write(b"count\nb c\nlast\n")
        check("a file of arguments", result(run([obr, obe, "@args.txt"], tmp)[1]), "3/last")
        check("no file of arguments", result(run([obr, obe, "@missing.txt"], tmp)[1]), "@missing.txt")
        os.mkdir(os.path.join(tmp, "folder"))
        code, out = run([obr, obe, "@folder"], tmp)
        check("a file of arguments that cannot be read", (code != 0, "Unable to read the argument file" in out), (True, True))

        big = os.path.join(tmp, "big.obs")
        with open(big, "w", newline="\n") as f:
            f.write("class Big { function : Main(args : String[]) ~ Nil { \"whole\"->PrintLine(); } }\n")
            f.write(("# " + "x" * 97 + "\n") * 1000)
        big_obe = os.path.join(tmp, "big.obe")
        check("compiling with debug information", run([obc, "-src", big, "-dest", big_obe, "-debug"], bin_dir)[0], 0)
        out = listing(big_obe, tmp)
        check("obd lists the source", ("class Big" in out, "unable to read source" in out), (True, False))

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
                        check(note + mode, ask(obe, mode, data, tmp),
                              "true/-1/false" if on else "true/0/true")
                    got = ask(obe, "lines", data, tmp)
                    count, _, ok = got.partition("/")
                    # the line the region cuts is not a line
                    check(note + "lines", (count.isdigit() and int(count) <= LOCK_AT // 100 and int(count) > 0, ok)
                          if on else got, (True, "false") if on else "1000/true")
                    check(note + "json", ask(obe, "json", data, tmp), "false" if on else "true")
                    for mode in ("text", "binary"):
                        check(note + mode, ask(obe, mode, data, tmp), "false" if on else "true")
                finally:
                    unlock(f, on)

            # a source and a program of which only a part can be read
            for on in (False, True):
                f = lock(big, on)
                code, out = run([obc, "-src", big, "-dest", os.path.join(tmp, "again.obe")], bin_dir)
                unlock(f, on)
                check("compiling a source %s" % ("with a locked region" if on else "that is whole"),
                      code == 0, not on)

            f = lock(big, True)
            out = listing(big_obe, tmp)
            unlock(f, True)
            check("obd and a source with a locked region",
                  ("class Big" in out, "unable to read source" in out), (False, True))

            args = os.path.join(tmp, "many.txt")
            with open(args, "wb") as f:
                f.write(b"count\r\n" + b"argument\r\n" * 20000)
            f = lock(args, True)
            code, out = run([obr, obe, "@many.txt"], tmp)
            unlock(f, True)
            check("a file of arguments with a locked region",
                  (code != 0, "Unable to read the argument file" in out), (True, True))
            check("the same, whole", result(run([obr, obe, "@many.txt"], tmp)[1]), "20001/argument")

            # the certificate and the key come first in their files, so the part before the region holds them
            cert, key = os.path.join(tmp, "cert.pem"), os.path.join(tmp, "key.pem")
            code, out = run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                             "-subj", "/CN=localhost", "-keyout", key, "-out", cert], tmp)
            check("openssl makes a certificate", code, 0)
            for name in (cert, key):
                with open(name, "ab") as f:
                    f.write(b"\n" * 2 * LOCK_AT)
            for what, name in (("whole", None), ("certificate", cert), ("key", key)):
                f = lock(name or cert, name is not None)
                got = result(run([obr, obe, "tls", cert, key], tmp)[1])
                unlock(f, name is not None)
                check("a TLS server, locked: " + what, got, "false" if name else "true")

            # nowhere to put a command's output: it does not run, and used to say that it had
            check("a command", ask(obe, "command", "-", tmp), "true")
            saved = {name: env.get(name) for name in ("TMP", "TEMP")}
            env.update(dict.fromkeys(saved, os.path.join(tmp, "missing")))
            check("a command with no temporary directory", ask(obe, "command", "-", tmp), "false")
            for name, value in saved.items():
                env.pop(name, None) if value is None else env.update({name: value})

            f = lock(obe, True, os.path.getsize(obe) - 1)
            code, out = run([obr, obe, "text", data], tmp)
            unlock(f, True, os.path.getsize(obe) - 1)
            check("running a program with a locked region", (code != 0, "Unable to read file" in out), (True, True))
        else:
            for mode in ("bytes", "chars"):
                check("the end of the stack, " + mode, ask(obe, mode, "/proc/self/mem", tmp), "true/-1/false")
            os.remove(big)
            os.symlink("/proc/self/mem", big)
            out = listing(big_obe, tmp)
            check("obd and a source that cannot be read",
                  "unable to read source" in out, True)
            # how many lines there are in it is anyone's guess
            check("the end of the stack, lines",
                  ask(obe, "lines", "/proc/self/mem", tmp).partition("/")[2], "false")

    if failures:
        print("FAIL: %d" % len(failures))
        return 1
    print("PASS: a file read that fails part way is not the end of the file")
    return 0


if __name__ == "__main__":
    sys.exit(main())
