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

Where the failure falls matters as well. A read that has what it was asked for reads on: for the rest
of a character whose first byte came last, and one byte after a line, to know whether the file has
ended. A failure there was not told. So the readable part is also made to end at a chosen byte: before
a locked region, or on Linux at the end of a page of this process's memory, which the program opens
as /proc/<pid>/mem and after which nothing is mapped. A TCP socket's line that ends in a carriage return
is followed by such a look too (for a line feed), and there a reset was dropped: tried on Linux, where
the system still gives what arrived before the reset.
"""

import ctypes
import mmap

import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 120
LOCK_AT = 65536
PAGE = 4096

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

  # reads of the 4096 bytes at 'start', which nothing can be read after
  function : Edge(name : String, start : Int, what : String) ~ Nil {
    reader := FileReader->New(name);
    if(start > 0) {
      reader->Seek(start);
      reader->ClearError();
    }
    else {
      # the line before them (after a seek the C library of Windows reads other sizes than its buffer's)
      reader->ReadLine();
    };
    out := "";
    if(what->Equals("lines")) {
      for(i := 0; i < 3; i += 1;) {
        line := reader->ReadLine();
        size := line = Nil ? -1 : line->Size();
        ok := reader->IsOK();
        out += "{$size}/{$ok} ";
      };
    }
    else {
      # 4096 bytes in one read, or in two of which the second is the last byte
      sizes := what->Equals("whole") ? [4096, 1] : [4095, 1];
      each(size in sizes) {
        chars := Char->New[4096];
        got := reader->ReadBuffer(0, size, chars);
        last := got > 0 ? chars[got - 1]->As(Int) : 0;
        ok := reader->IsOK();
        out += "{$got}/{$last}/{$ok} ";
      };
    };
    reader->Close();
    "result={$out}"->PrintLine();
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
    if(mode->Equals("reset")) {
      client := System.IO.Net.TCPSocket->New("127.0.0.1", args[1]->ToInt());
      # by now the line and the reset are both here
      System.Concurrency.Thread->Sleep(1500);
      line := client->ReadLine();
      told := System.IO.Net.TCPSocket->GetLastError() <> Nil;
      client->Close();
      "result={$line}/{$told}"->PrintLine();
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
    if(mode->Equals("utf8")) {
      # each argument's UTF-8 bytes, in hex
      out := "";
      for(i := 1; i < args->Size(); i += 1;) {
        out += (i > 1 ? " " : "");
        out += args[i]->ToByteArray()->ToHexString()->ToLower();
      };
      "result={$out}"->PrintLine();
      return;
    };
    if(mode->Equals("show")) {
      # each argument's size and characters
      out := "";
      for(i := 1; i < args->Size(); i += 1;) {
        text := args[i];
        size := text->Size();
        out += (i > 1 ? " " : "");
        out += "{$size}:";
        each(j : size) {
          code := text->Get(j)->As(Int);
          out += (j > 0 ? "," : "");
          out += code;
        };
      };
      "result={$out}"->PrintLine();
      return;
    };
    if(mode->Equals("edge")) {
      Edge(args[1], args[2]->ToInt(), args[3]);
      return;
    };
    reader := FileReader->New(args[1]);
    if(mode->Equals("open")) {
      open := reader->IsOpen();
      ok := reader->IsOK();
      "result={$open}/{$ok}"->PrintLine();
      return;
    };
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


def page_before_nothing(content):
    """Linux: 'content', one page, in the memory of this process, with nothing mapped after it."""
    libc = ctypes.CDLL(None, use_errno=True)
    libc.mmap.restype = ctypes.c_void_p
    libc.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_long]
    libc.munmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    # where a program that this one starts may not read its memory without being let (Yama)
    PR_SET_PTRACER, ANY = 0x59616d61, ctypes.c_ulong(-1)
    libc.prctl(PR_SET_PTRACER, ANY, 0, 0, 0)
    size = mmap.PAGESIZE
    at = libc.mmap(None, 2 * size, mmap.PROT_READ | mmap.PROT_WRITE, mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS, -1, 0)
    if at in (None, ctypes.c_void_p(-1).value) or libc.munmap(at + size, size) != 0:
        raise OSError(ctypes.get_errno(), "no page")
    ctypes.memmove(at + size - len(content), content, len(content))
    return at + size - len(content)


# What the last 4096 bytes before the failure hold, how they are read, and the answers wanted: for
# characters the number read, the last of them and IsOK(); for lines the size (-1 for Nil) and IsOK()
EDGES = (
    ("a character cut after its first byte", b"a" * (PAGE - 1) + b"\xe2", "whole", "4095/97/false -1/0/false"),
    ("a character cut after its second byte", b"a" * (PAGE - 2) + b"\xe2\x82", "whole", "4094/97/false -1/0/false"),
    ("only the first byte of a character", b"a" * (PAGE - 1) + b"\xe2", "last", "4095/97/true -1/0/false"),
    ("a whole character last", b"a" * (PAGE - 3) + b"\xe2\x82\xac", "whole", "4094/8364/true -1/0/false"),
    ("a whole line last", b"a" * (PAGE - 6) + b"\nline\n", "lines", "4090/true 4/false -1/false"),
    ("a part of a line last", b"a" * (PAGE - 5) + b"\nline", "lines", "4091/true -1/false -1/false"),
)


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
        # its lines end in LF or CR LF on every system; every other byte is an argument's
        for what, content, want in (
                ("LF", b"show\na\nb\n", "1:97 1:98"),
                ("CR LF", b"show\r\na\r\nb\r\n", "1:97 1:98"),
                ("a last line that is not ended", b"show\r\na\r\nb", "1:97 1:98"),
                ("a CR at the end of the file", b"show\na\nb\r", "1:97 2:98,13"),
                ("a CR inside a line, and two before the LF", b"show\na\rb\nc\r\r\n", "3:97,13,98 2:99,13"),
                ("a 0x1A inside a line", b"show\r\na\x1ab\r\nc\r\n", "3:97,26,98 1:99"),
                ("a 0x1A at the end", b"show\na\n\x1a", "1:97 1:26"),
                ("empty lines", b"show\n\n\r\nb\n\n", "0: 0: 1:98 0:"),
                ("a character of two bytes", b"show\r\n\xc3\xa9\r\n", "1:233")):
            with open(os.path.join(tmp, "lines.txt"), "wb") as f:
                f.write(content)
            check("a file of arguments, " + what, result(run([obr, obe, "@lines.txt"], tmp)[1]), want)
        # UTF-8 on every system: characters of every size arrive as written. The mark an editor puts at
        # the start is no part of the text; anywhere else it is a character like others
        for what, content, want in (
                ("one byte", b"utf8\nA\x7f\n", "417f"),
                ("two bytes", b"utf8\n\xc2\x80\xdf\xbf\n", "c280dfbf"),
                ("three bytes", b"utf8\n\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xe2\x82\xac\n", "e0a080ed9fbfee8080e282ac"),
                ("four bytes", b"utf8\n\xf0\x90\x80\x80\xf0\x9f\x98\x80\xf4\x8f\xbf\xbf\n", "f0908080f09f9880f48fbfbf"),
                ("a byte order mark at the start", b"\xef\xbb\xbfutf8\r\nA\r\n", "41"),
                ("a byte order mark later", b"utf8\n\xef\xbb\xbfA\n", "efbbbf41")):
            with open(os.path.join(tmp, "lines.txt"), "wb") as f:
                f.write(content)
            check("a file of arguments in UTF-8, " + what, result(run([obr, obe, "@lines.txt"], tmp)[1]), want)
        # what is not UTF-8 is refused, with the place (counted from 1) of the first such byte
        for what, line in (
                ("a byte that starts nothing", b"\xff\x42"), ("a continuation byte alone", b"\x80\x42"),
                ("two bytes cut short by the file's end", b"\xc3"), ("three bytes cut short by the file's end", b"\xe2\x82"),
                ("four bytes cut short by the file's end", b"\xf0\x9f\x98"), ("three bytes cut short by a line's end", b"\xe2\x82\nB"),
                ("an overlong NUL", b"\xc0\x80"), ("an overlong slash of three bytes", b"\xe0\x80\xaf"),
                ("an overlong character of four bytes", b"\xf0\x8f\xbf\xbf"), ("the first surrogate", b"\xed\xa0\x80"),
                ("the last surrogate", b"\xed\xbf\xbf"), ("a pair of surrogates", b"\xed\xa0\xbd\xed\xb8\x80"),
                ("a code point above U+10FFFF", b"\xf4\x90\x80\x80"), ("a character of five bytes", b"\xf8\x88\x80\x80\x80")):
            for start in (b"utf8\nA", b"\xef\xbb\xbfutf8\nA"):
                with open(os.path.join(tmp, "lines.txt"), "wb") as f:
                    f.write(start + line + (b"" if "file's end" in what else b"\nlast\n"))
                code, out = run([obr, obe, "@lines.txt"], tmp)
                place = "Unable to read the argument file: invalid UTF-8 at byte %d:" % (len(start) + 1)
                check("a file of arguments with " + what, (code, place in out), (1, True))
        with open(os.path.join(tmp, "lines.txt"), "wb") as f:
            f.write(b"show\na\0b\n")
        code, out = run([obr, obe, "@lines.txt"], tmp)
        check("a file of arguments with a NUL", (code != 0, "holds a NUL byte" in out), (True, True))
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

            edge = os.path.join(tmp, "edge.txt")
            for what, content, how, want in EDGES:
                with open(edge, "wb") as f:
                    f.write(b" " * (LOCK_AT - PAGE - 1) + b"\n" + content + b"\xac" * PAGE)
                f = lock(edge, True)
                got = result(run([obr, obe, "edge", edge, "0" if how == "lines" else str(LOCK_AT - PAGE), how], tmp)[1])
                unlock(f, True)
                check(what, got, want)
            for on in (False, True):
                f = lock(edge, on, 0)
                check("opening a file whose first byte is %s" % ("locked" if on else "not"),
                      ask(obe, "open", edge, tmp), "true/false" if on else "true/true")
                unlock(f, on, 0)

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
            for what, content, how, want in EDGES:
                at = page_before_nothing(content)
                check(what, result(run([obr, obe, "edge", "/proc/%d/mem" % os.getpid(), str(at), how], tmp)[1]), want)
            with socket.create_server(("127.0.0.1", 0)) as server:
                server.settimeout(TIMEOUT)

                def peer():
                    s = server.accept()[0]
                    s.sendall(b"ab\r")
                    time.sleep(0.3)
                    # a close with no time to linger is a reset
                    s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                    s.close()
                threading.Thread(target=peer, daemon=True).start()
                check("a line of a socket and then a reset",
                      ask(obe, "reset", str(server.getsockname()[1]), tmp), "ab/true")
            # a folder opens, and no byte of it can be read
            check("opening a folder", ask(obe, "open", "/", tmp), "true/false")
            check("opening a file", ask(obe, "open", big, tmp), "true/true")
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
