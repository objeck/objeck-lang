#!/usr/bin/env python3
"""
Console->ReadBuffer into a Byte[] gives the bytes of a redirected input as they are.

Usage: check_console_read_bytes.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are read from the
sibling lib/ directory, as check_console_read_offset.py does.

On Windows, in the default standard I/O mode, standard input was read as text also by a Byte[]
read: a pipe or a file arrived as UTF-16 code units (two bytes for each byte of ASCII, and
bytes that are not UTF-8 changed), a 0x1A byte ended the input and a CR LF lost its CR. A Byte[]
read that comes before any read of text now reads the input as bytes from then on; ReadLine and
the Char[] read that follow decode it from UTF-8, and ReadLine still takes a CR LF as a line end.
A program that reads text first keeps the text mode (docs/LIMITS.md). The regression runner
cannot control a test's stdin, so this feeds it in, through a pipe and through a file.
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 120

PROGRAM = """class ConsoleReadBytes {
  function : Main(args : String[]) ~ Nil {
    if(args[0]->Equals("all")) {
      Rest(args[1]->ToInt());
    }
    else if(args[0]->Equals("lines-after")) {
      # a header line and a body of a given size, read as bytes first: as a protocol over stdio does
      head := "";
      one := Byte->New[1];
      while(System.IO.Console->ReadBuffer(0, 1, one) = 1 & one[0] <> 10) {
        value := one[0]->As(Int);
        head += value->As(Char);
      };
      "head={$head->Size()}"->PrintLine();
      line := System.IO.Console->ReadLine();
      Show("line", line);
      chars := Char->New[2];
      got := System.IO.Console->ReadBuffer(0, 2, chars);
      value := got = 2 ? chars[0]->As(Int) * 256 + chars[1]->As(Int) : -1;
      "chars={$got}/{$value}"->PrintLine();
      line := System.IO.Console->ReadLine();
      Show("line", line);
      line := System.IO.Console->ReadLine();
      Show("line", line);
      "end"->PrintLine();
    };
  }

  function : Show(what : String, line : String) ~ Nil {
    out := "{$what}=";
    if(line = Nil) {
      out += "Nil";
    }
    else {
      for(i := 0; i < line->Size(); i += 1;) {
        out += line->Get(i)->As(Int);
        out += ',';
      };
    };
    out->PrintLine();
  }

  # every byte of the input, 'step' at a time
  function : Rest(step : Int) ~ Nil {
    buffer := Byte->New[step];
    out := "";
    total := 0;
    got := System.IO.Console->ReadBuffer(0, step, buffer);
    while(got > 0) {
      for(i := 0; i < got; i += 1;) {
        value := buffer[i]->As(Int) and 0xff;
        out += value;
        out += ',';
      };
      total += got;
      got := System.IO.Console->ReadBuffer(0, step, buffer);
    };
    "got={$total}:{$out} ok={$(System.IO.Console->IsOK())}"->PrintLine();
  }
}
"""

# a zero, a 0x1A, a CR LF, a lone CR, bytes that are no UTF-8, a multi-byte character and a BOM
BINARY = b"ab\x00c\x1ad\r\ne\rf\xff\xfe\xc3\xa9g\xc3\xef\xbb\xbf\x80\x1a"


def fail(msg, detail=""):
    print("FAIL: " + msg)
    if detail:
        for line in detail.rstrip().splitlines()[-12:]:
            print("    | " + line)
    sys.exit(1)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    for exe in (obc, obr):
        if not os.path.isfile(exe):
            fail("missing " + exe)

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib") + os.sep
    env.pop("OBJECK_STDIO", None)
    failures = 0

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "console_read_bytes.obs")
        obe = os.path.join(tmp, "console_read_bytes.obe")
        with open(src, "w", newline="\n") as f:
            f.write(PROGRAM)
        p = subprocess.run([obc, "-src", src, "-dest", obe], cwd=bin_dir, env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        if p.returncode != 0 or not os.path.isfile(obe):
            fail("the fixture did not compile", p.stdout.decode("utf-8", "replace"))

        def run(args, data, source, mode=None):
            run_env = dict(env)
            if mode:
                run_env["OBJECK_STDIO"] = mode
            kwargs = dict(cwd=tmp, env=run_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
            if source == "file":
                path = os.path.join(tmp, "stdin.bin")
                with open(path, "wb") as f:
                    f.write(data)
                with open(path, "rb") as stdin:
                    p = subprocess.run([obr, obe] + args, stdin=stdin, **kwargs)
            else:
                p = subprocess.run([obr, obe] + args, input=data, **kwargs)
            out = p.stdout.decode("utf-8", "replace")
            if p.returncode != 0:
                fail("%r: exit %d" % (args, p.returncode), out)
            return [l.rstrip("\r") for l in out.splitlines() if l.strip()]

        def expect(what, got, want):
            if got != want:
                print("FAIL: %s: expected %r, got %r" % (what, want, got))
                return 1
            print("  ok: " + what)
            return 0

        def dump(data):
            return ["got=%d:%s ok=true" % (len(data), "".join("%d," % b for b in data))]

        large = bytes(range(256)) * 300
        for source in ("pipe", "file"):
            for mode in (None, "binary"):
                name = "%s, %s mode" % (source, mode or "default")
                # an odd count and a large one: a text mode stream takes neither as bytes
                for step in (1, 3, 4096):
                    failures += expect("%s: every byte, %d at a time" % (name, step),
                                       run(["all", str(step)], BINARY, source, mode), dump(BINARY))
                failures += expect("%s: 76,800 bytes" % name, run(["all", "5000"], large, source, mode), dump(large))
                failures += expect("%s: no bytes" % name, run(["all", "16"], b"", source, mode), ["got=0: ok=true"])

        # lines and characters after bytes: UTF-8, and a CR LF is still one line end
        data = b"Header: 1\nsecond \xc3\xa9\r\nxy\nlast\r\n"
        want = ["head=9", "line=115,101,99,111,110,100,32,233,", "chars=2/30841", "line=", "line=108,97,115,116,", "end"]
        for source in ("pipe", "file"):
            failures += expect("%s: lines and characters after a byte read" % source,
                               run(["lines-after"], data, source), want)

    if failures:
        print("FAIL: %d" % failures)
        return 1
    print("PASS: Console->ReadBuffer gives the bytes of a redirected input")
    return 0


if __name__ == "__main__":
    sys.exit(main())
