#!/usr/bin/env python3
"""
Console output and input on a Windows terminal, which every other test replaces with a pipe.

Usage: check_console_terminal.py <bin_dir>

<bin_dir> must contain obc.exe and obr.exe; the libraries are read from the sibling lib/
directory, as check_console_eof.py does. Anywhere but Windows this prints SKIP.

On a terminal the VM writes with WriteConsoleW, not through the C runtime's stream, and reads
the keys as text: neither path is taken when a test captures output through a pipe or feeds
input from one. The program here runs under a pseudoconsole (ConPTY). It prints text with
characters of two and three bytes and one past U+FFFF, as a String, a Char, a Char[] slice and
on standard error, and reads back a line that is typed at the terminal.
"""

import os
import re
import subprocess
import sys
import tempfile
import threading
import time

TIMEOUT = 120

PROGRAM = """class ConsoleTerminal {
  function : Main(args : String[]) ~ Nil {
    text := "caf\\u00e9 \\u20ac ";
    bytes := Byte->New[4];
    bytes[0] := 0xF0; bytes[1] := 0x9F; bytes[2] := 0x98; bytes[3] := 0x80;
    face := bytes->ToString();
    "string=[{$text}{$face}]"->PrintLine();
    chars := "--{$text}{$face}--"->ToCharArray();
    "buffer=["->Print();
    System.IO.Console->WriteBuffer(2, chars->Size() - 4, chars);
    "]"->PrintLine();
    "error=[{$text}{$face}]"->ErrorLine();

    "ready"->PrintLine();
    line := System.IO.Console->ReadLine();
    codes := "";
    each(i : line) {
      codes += line->Get(i)->As(Int);
      codes += ',';
    };
    "line=[{$line}] codes={$codes}"->PrintLine();
    "done"->PrintLine();
  }
}
"""

TEXT = "caf\u00e9 \u20ac \U0001F600"


def fail(msg, detail=""):
    print("FAIL: " + msg)
    if detail:
        print("    | " + ascii(detail[-1500:]))
    sys.exit(1)


def run_in_terminal(command, cwd, typed):
    """Runs 'command' under a pseudoconsole, types 'typed' once it says it is ready, and returns
    what the terminal was sent and the exit code."""
    import ctypes
    from ctypes import wintypes

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    HPCON = ctypes.c_void_p

    class COORD(ctypes.Structure):
        _fields_ = [("X", ctypes.c_short), ("Y", ctypes.c_short)]

    class STARTUPINFOW(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("lpReserved", wintypes.LPWSTR), ("lpDesktop", wintypes.LPWSTR),
                    ("lpTitle", wintypes.LPWSTR), ("dwX", wintypes.DWORD), ("dwY", wintypes.DWORD),
                    ("dwXSize", wintypes.DWORD), ("dwYSize", wintypes.DWORD), ("dwXCountChars", wintypes.DWORD),
                    ("dwYCountChars", wintypes.DWORD), ("dwFillAttribute", wintypes.DWORD), ("dwFlags", wintypes.DWORD),
                    ("wShowWindow", wintypes.WORD), ("cbReserved2", wintypes.WORD), ("lpReserved2", ctypes.c_void_p),
                    ("hStdInput", wintypes.HANDLE), ("hStdOutput", wintypes.HANDLE), ("hStdError", wintypes.HANDLE)]

    class STARTUPINFOEXW(ctypes.Structure):
        _fields_ = [("StartupInfo", STARTUPINFOW), ("lpAttributeList", ctypes.c_void_p)]

    class PROCESS_INFORMATION(ctypes.Structure):
        _fields_ = [("hProcess", wintypes.HANDLE), ("hThread", wintypes.HANDLE),
                    ("dwProcessId", wintypes.DWORD), ("dwThreadId", wintypes.DWORD)]

    def check(ok, what):
        if not ok:
            raise ctypes.WinError(ctypes.get_last_error(), what)

    kernel.CreatePipe.argtypes = [ctypes.POINTER(wintypes.HANDLE), ctypes.POINTER(wintypes.HANDLE), ctypes.c_void_p, wintypes.DWORD]
    kernel.CreatePseudoConsole.argtypes = [COORD, wintypes.HANDLE, wintypes.HANDLE, wintypes.DWORD, ctypes.POINTER(HPCON)]
    kernel.CreatePseudoConsole.restype = ctypes.c_long
    kernel.ClosePseudoConsole.argtypes = [HPCON]
    kernel.InitializeProcThreadAttributeList.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(ctypes.c_size_t)]
    kernel.UpdateProcThreadAttribute.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p]
    kernel.CreateProcessW.argtypes = [wintypes.LPCWSTR, wintypes.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wintypes.BOOL,
                                      wintypes.DWORD, ctypes.c_void_p, wintypes.LPCWSTR, ctypes.c_void_p, ctypes.c_void_p]
    kernel.ReadFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    kernel.WriteFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]

    in_read, in_write, out_read, out_write = (wintypes.HANDLE() for _ in range(4))
    check(kernel.CreatePipe(ctypes.byref(in_read), ctypes.byref(in_write), None, 0), "CreatePipe")
    check(kernel.CreatePipe(ctypes.byref(out_read), ctypes.byref(out_write), None, 0), "CreatePipe")

    console = HPCON()
    if kernel.CreatePseudoConsole(COORD(200, 50), in_read, out_write, 0, ctypes.byref(console)) != 0:
        raise OSError("CreatePseudoConsole failed")

    size = ctypes.c_size_t()
    kernel.InitializeProcThreadAttributeList(None, 1, 0, ctypes.byref(size))
    attributes = ctypes.create_string_buffer(size.value)
    check(kernel.InitializeProcThreadAttributeList(attributes, 1, 0, ctypes.byref(size)), "InitializeProcThreadAttributeList")
    # PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
    check(kernel.UpdateProcThreadAttribute(attributes, 0, 0x00020016, console, ctypes.sizeof(HPCON), None, None), "UpdateProcThreadAttribute")

    startup = STARTUPINFOEXW()
    startup.StartupInfo.cb = ctypes.sizeof(STARTUPINFOEXW)
    # no handles of this process's: where this script's output is captured the child would
    # otherwise write to that capture and not to its terminal
    startup.StartupInfo.dwFlags = 0x100   # STARTF_USESTDHANDLES
    startup.lpAttributeList = ctypes.cast(attributes, ctypes.c_void_p)

    process = PROCESS_INFORMATION()
    line = ctypes.create_unicode_buffer(subprocess.list2cmdline(command))
    # EXTENDED_STARTUPINFO_PRESENT
    check(kernel.CreateProcessW(None, line, None, None, False, 0x00080000, None, cwd,
                                ctypes.byref(startup), ctypes.byref(process)), "CreateProcessW")

    output = bytearray()

    def drain():
        buffer = ctypes.create_string_buffer(4096)
        read = wintypes.DWORD()
        while kernel.ReadFile(out_read, buffer, len(buffer), ctypes.byref(read), None) and read.value:
            output.extend(buffer.raw[:read.value])

    reader = threading.Thread(target=drain, daemon=True)
    reader.start()

    deadline = time.monotonic() + TIMEOUT
    while b"ready" not in output and time.monotonic() < deadline and kernel.WaitForSingleObject(process.hProcess, 50) != 0:
        pass
    written = wintypes.DWORD()
    keys = typed.encode("utf-8")
    kernel.WriteFile(in_write, keys, len(keys), ctypes.byref(written), None)

    code = wintypes.DWORD()
    if kernel.WaitForSingleObject(process.hProcess, int(max(1.0, deadline - time.monotonic()) * 1000)) != 0:
        kernel.TerminateProcess(process.hProcess, 1)
        kernel.WaitForSingleObject(process.hProcess, 5000)
        code.value = -1 & 0xFFFFFFFF
    else:
        kernel.GetExitCodeProcess(process.hProcess, ctypes.byref(code))

    # closing the pseudoconsole flushes what it still holds and ends the output
    kernel.ClosePseudoConsole(console)
    kernel.CloseHandle(out_write)
    reader.join(10)
    for handle in (in_read, in_write, out_read, process.hProcess, process.hThread):
        kernel.CloseHandle(handle)

    return output.decode("utf-8", "replace"), code.value


def main():
    if os.name != "nt":
        print("SKIP: a Windows terminal is needed")
        return 0
    if len(sys.argv) < 2:
        print(__doc__)
        return 2

    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc.exe")
    obr = os.path.join(bin_dir, "obr.exe")
    for exe in (obc, obr):
        if not os.path.isfile(exe):
            fail("missing " + exe)

    os.environ["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib") + os.sep
    os.environ.pop("OBJECK_STDIO", None)

    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "console_terminal.obs")
        obe = os.path.join(tmp, "console_terminal.obe")
        with open(src, "w", newline="\n", encoding="utf-8") as f:
            f.write(PROGRAM)
        p = subprocess.run([obc, "-src", src, "-dest", obe], cwd=bin_dir,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT)
        if p.returncode != 0 or not os.path.isfile(obe):
            fail("the fixture did not compile", p.stdout.decode("utf-8", "replace"))

        raw, code = run_in_terminal([obr, obe], tmp, TEXT + "\r")

    # the terminal is sent cursor moves and colors between the text
    screen = re.sub(r"\x1b\][^\x07\x1b]*(\x07|\x1b\\)|\x1b\[[0-9;?]*[ -/]*[@-~]|\x1b[@-Z\\-_]", "", raw)
    if code != 0:
        fail("exit %d" % code, screen)

    units = TEXT.encode("utf-16-le")
    codes = "".join("%d," % int.from_bytes(units[i:i + 2], "little") for i in range(0, len(units), 2))
    for want in ("string=[%s]" % TEXT, "buffer=[%s]" % TEXT, "error=[%s]" % TEXT,
                 "line=[%s] codes=%s" % (TEXT, codes), "done"):
        if want not in screen:
            fail("the terminal was not sent %s" % ascii(want), screen)
        print("  ok: " + ascii(want))

    print("PASS: console output and input on a Windows terminal")
    return 0


if __name__ == "__main__":
    sys.exit(main())
