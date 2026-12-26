#!/usr/bin/env python3
"""
A NUL in a String reaches standard output and standard error, and a literal
with one survives a library.

Usage: check_string_nul_output.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory, as check_lib_generic_chain.py does.

Print, PrintLine, Error and ErrorLine of a String stopped at its first NUL. A
library's literal is read again by the linker, which on Windows ended it at
the NUL. Each runs the default, the JIT on every call and the interpreter.

WriteString and WriteBuffer over TLS, and on Linux and macOS over DTLS, are checked here too,
since it needs a certificate. The part is skipped without an openssl command.
"""

import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from run_vm_flag_tests import make_loopback_tls_cert

EXE = ".exe" if os.name == "nt" else ""
TIMEOUT = 180

LIBRARY = r'''bundle NulLib {
  class Text {
    function : Get() ~ String {
      return "l\0m";
    }

    function : Joined(tail : String) ~ String {
      return "n\0o{$tail}";
    }
  }
}
'''

USER = r'''use NulLib;

class NulUser {
  function : Main(args : String[]) ~ Nil {
    s := String->New("a");
    s->Append(0->As(Char));
    s->Append("b");

    s->Print();
    "|"->Print();
    s->PrintLine();
    "c\0d"->PrintLine();
    Text->Get()->PrintLine();
    Text->Joined("p")->PrintLine();
    size := Text->Get()->Size();
    "{$size}"->PrintLine();

    # a buffer taken over as it is holds characters past the string's end
    buffer := Char->New[6];
    buffer[0] := 'a'; buffer[1] := 'b'; buffer[3] := 'X'; buffer[4] := 'Y'; buffer[5] := 'Z';
    taken := String->New(buffer, false);
    taken->Append('c');
    taken->PrintLine();
    taken->ErrorLine();
    "é€"->PrintLine();

    # a pending width pads a String on Linux and macOS, and is not left for the newline
    System.IO.Console->SetFill('*');
    System.IO.Console->SetWidth(5);
    "ab"->PrintLine();
    System.IO.Console->SetWidth(5);
    "cd"->Print();
    "|"->PrintLine();
    # a raw buffer write is not padded, and leaves the width for what is printed next
    System.IO.Console->SetWidth(4);
    x := Char->New[1];
    x[0] := 'x';
    System.IO.Console->WriteBuffer(0, 1, x);
    'y'->Print();
    # a raw buffer write goes by its length, past a zero
    raw := Char->New[3];
    raw[0] := 'a';
    raw[2] := 'b';
    System.IO.Console->WriteBuffer(0, 3, raw);
    ""->PrintLine();

    # a String with a zero is padded like any other, and the width does not fall on what follows
    System.IO.Console->SetWidth(9);
    s->PrintLine();

    s->Error();
    "|"->Error();
    s->ErrorLine();
  }
}
'''

STDOUT = b"a\0b|a\0b\nc\0d\nl\0m\nn\0op\n3\nabc\n\xc3\xa9\xe2\x82\xac\n"
# Windows has never applied a width to a String
STDOUT += b"ab\ncd|\nxya\0b\n" if os.name == "nt" else b"***ab\n***cd|\nx***ya\0b\n"
STDOUT += b"a\0b\n" if os.name == "nt" else b"******a\0b\n"
STDERR = b"abc\na\0b|a\0b\n"

SECURE = r'''use System.Concurrency, System.IO.Net;

class TlsReader from Thread {
  @server : TCPSecureSocketServer;

  New(server : TCPSecureSocketServer) {
    Parent("tls-reader");
    @server := server;
  }

  method : public : Run(param : Base) ~ Nil {
    client := @server->Accept();
    bytes := Byte->New[64];
    count := 0;
    read := 1;
    while(client <> Nil & read > 0 & count < bytes->Size()) {
      read := client->ReadBuffer(count, bytes->Size() - count, bytes);
      if(read > 0) {
        count += read;
      };
    };
    NulSecure->Show("tls", bytes, count);
    if(client <> Nil) {
      client->Close();
    };
  }
}

class DtlsReader from Thread {
  @server : DTLSSocketServer;

  New(server : DTLSSocketServer) {
    Parent("dtls-reader");
    @server := server;
  }

  method : public : Run(param : Base) ~ Nil {
    client := @server->Accept();
    bytes := Byte->New[64];
    count := 0;
    if(client <> Nil) {
      count := client->ReadBuffer(0, bytes->Size(), bytes);
    };
    NulSecure->Show("dtls", bytes, count);
    if(client <> Nil) {
      # the second datagram
      count := client->ReadBuffer(0, bytes->Size(), bytes);
      NulSecure->Show("dtls", bytes, count);
    };
    if(client <> Nil) {
      client->Close();
    };
  }
}

class NulSecure {
  function : Text() ~ String {
    nul := 0->As(Char);
    text := String->New("ab");
    text->Append(nul);
    text->Append("cd");
    text->Append(nul);
    text->Append('é');
    return text;
  }

  function : Buffer() ~ Char[] {
    chars := Char->New[3];
    chars[0] := 'a';
    chars[2] := 'b';
    return chars;
  }

  function : Show(what : String, bytes : Byte[], count : Int) ~ Nil {
    what->Print();
    each(i : count) {
      value := bytes[i]->As(Int);
      " {$value}"->Print();
    };
    ""->PrintLine();
  }

  function : Main(args : String[]) ~ Nil {
    cert := args[0];
    key := args[1];

    server := TCPSecureSocketServer->New(cert, key, "", 0);
    if(<>server->Listen()) {
      "the TLS server does not listen"->PrintLine();
      Runtime->Exit(1);
    };
    reader := TlsReader->New(server);
    reader->Execute(Nil);
    client := TCPSecureSocket->New("localhost", server->GetPort(), cert);
    client->WriteString(Text());
    # a Char array is a C buffer: only what is before its zero goes out
    count := client->WriteBuffer(0, 3, Buffer());
    if(count <> 1) {
      "WriteBuffer over TLS returned {$count}, not 1"->PrintLine();
      Runtime->Exit(1);
    };
    client->Close();
    reader->Join();
    server->Close();

    if(args->Size() > 2) {
      datagrams := DTLSSocketServer->New(cert, key, "", "127.0.0.1", 0);
      if(<>datagrams->Listen()) {
        "the DTLS server does not listen"->PrintLine();
        Runtime->Exit(1);
      };
      receiver := DtlsReader->New(datagrams);
      receiver->Execute(Nil);
      sender := DTLSSocket->New("127.0.0.1", datagrams->GetPort(), cert, true);
      sender->WriteString(Text());
      count := sender->WriteBuffer(0, 3, Buffer());
      if(count <> 1) {
        "WriteBuffer over DTLS returned {$count}, not 1"->PrintLine();
        Runtime->Exit(1);
      };
      receiver->Join();
      sender->Close();
      datagrams->Close();
    };
  }
}
'''

BYTES = "97 98 0 99 100 0 195 169"

MODES = [("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])]


def fail(msg):
    print("FAIL: %s" % msg)
    sys.exit(1)


def run(argv, cwd, env, what):
    try:
        proc = subprocess.run(argv, cwd=cwd, env=env, timeout=TIMEOUT, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    except subprocess.TimeoutExpired:
        fail("%s timed out after %ds" % (what, TIMEOUT))
    if proc.returncode != 0:
        fail("%s exit %d\n%s" % (what, proc.returncode, (proc.stdout + proc.stderr).decode("utf-8", "replace")))
    return proc.stdout.replace(b"\r\n", b"\n"), proc.stderr.replace(b"\r\n", b"\n")


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip())
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for path in (obc, obr):
        if not os.path.isfile(path):
            fail("no %s" % path)

    with tempfile.TemporaryDirectory() as work:
        private_lib = os.path.join(work, "lib")
        os.mkdir(private_lib)
        for name in os.listdir(lib_dir):
            if name.endswith(".obl") or name == "configobjk.ini":
                with open(os.path.join(lib_dir, name), "rb") as src:
                    with open(os.path.join(private_lib, name), "wb") as dst:
                        dst.write(src.read())

        env = dict(os.environ)
        env["OBJECK_LIB_PATH"] = private_lib
        env.pop("OBJECK_JIT_THRESHOLD", None)
        env.pop("OBJECK_JIT_DISABLE", None)

        for name, text in (("nul_lib", LIBRARY), ("nul_user", USER)):
            with open(os.path.join(work, name + ".obs"), "w", encoding="utf-8", newline="\n") as handle:
                handle.write(text)
        run([obc, "-src", "nul_lib.obs", "-tar", "lib", "-dest", os.path.join(private_lib, "nul_lib.obl")],
            work, env, "library build")
        run([obc, "-src", "nul_user.obs", "-lib", "nul_lib", "-dest", "nul_user.obe"], work, env, "program build")

        for mode, flags in MODES:
            out, err = run([obr] + flags + ["nul_user.obe"], work, env, "program run (%s)" % mode)
            if out != STDOUT:
                fail("standard output (%s)\n  expected: %r\n  got:      %r" % (mode, STDOUT, out))
            if err != STDERR:
                fail("standard error (%s)\n  expected: %r\n  got:      %r" % (mode, STDERR, err))

        # strings saved by an earlier release print what was saved of them
        legacy = os.path.join(os.path.dirname(os.path.abspath(__file__)), "serialize_legacy_string.obs")
        run([obc, "-src", legacy, "-dest", os.path.join(work, "legacy.obe")], work, env, "legacy data build")
        expected = b"hi\na\nPASS: serialize_legacy_string\n"
        for mode, flags in MODES:
            out, _ = run([obr] + flags + ["legacy.obe"], work, env, "legacy data run (%s)" % mode)
            if out != expected:
                fail("legacy data (%s)\n  expected: %r\n  got:      %r" % (mode, expected, out))

        secure = "skipped, no openssl command"
        fixture = make_loopback_tls_cert(work)
        if not fixture and shutil.which("openssl"):
            fail("openssl is here but no certificate could be made with it")
        if fixture:
            with open(os.path.join(work, "nul_secure.obs"), "w", encoding="utf-8", newline="\n") as handle:
                handle.write(SECURE)
            run([obc, "-src", "nul_secure.obs", "-lib", "cipher,net", "-dest", "nul_secure.obe"], work, env,
                "secure program build")
            expected = [b"tls " + BYTES.encode() + b" 97"]
            extra = []
            if os.name != "nt":
                expected.extend([b"dtls " + BYTES.encode(), b"dtls 97"])
                extra = ["dtls"]
            out, _ = run([obr, "nul_secure.obe", fixture[0], fixture[1]] + extra, work, env, "secure program run")
            if out.splitlines() != expected:
                fail("WriteString over TLS\n  expected: %r\n  got:      %r" % (expected, out.splitlines()))
            secure = "TLS" + ("" if os.name == "nt" else " and DTLS")

    print("WriteString over TLS: %s" % secure)
    print("PASS: a NUL reaches standard output and error, and a library literal keeps it (three modes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
