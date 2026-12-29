#!/usr/bin/env python3
"""
A statement that starts with an enum or consts item prints what the same
chain gives as a value.

Usage: check_enum_item_statement.py <bin_dir>

<bin_dir> must contain obc and obr (with .exe on Windows); the libraries are
read from the sibling lib/ directory.

'Tone->HIGH->As(Float)->Pow(3.0)->PrintLine();' printed 1.4822e-323 and its
value form gave 0: the item's conversion was looked for on the call after it
(enum_item_cast_call.obs has the value forms, which it can compare). A
statement has no value to compare inside the program, so its output is
compared here, at -opt s0 and s3 in three execution modes.
"""
import os, subprocess, sys, tempfile

EXE = ".exe" if os.name == "nt" else ""
SOURCE = """enum Tone := 1 { LOW, MID, HIGH }
enum Big := 300 { A, B }
consts Limit { SMALL := 2, LARGE := 5 }

class EnumItemStatement {
\tfunction : Main(args : String[]) ~ Nil {
\t\tTone->HIGH->As(Float)->Pow(3.0)->PrintLine();
\t\tTone->HIGH->As(Float)->PrintLine();
\t\tTone->HIGH->Pow(2)->As(Float)->PrintLine();
\t\tTone->HIGH->Pow(3)->PrintLine();
\t\tTone->MID->As(Float)->Pow(2.0)->Sqrt()->PrintLine();
\t\tBig->B->As(Byte)->PrintLine();
\t\tLimit->LARGE->As(Float)->Pow(2.0)->PrintLine();
\t}
}
"""
EXPECTED = ["27", "3", "9", "27", "2", "45", "25"]

def run(cmd, env, cwd):
    p = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=120)
    return p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace")

def main():
    if len(sys.argv) != 2:
        print(__doc__); return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib")
    failures = []
    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + detail))
        if not cond: failures.append(name)
    with tempfile.TemporaryDirectory(prefix="enum-item-statement-") as work:
        src = os.path.join(work, "probe.obs")
        with open(src, "w") as h: h.write(SOURCE)
        for opt in ("s0", "s3"):
            dest = os.path.join(work, opt + ".obe")
            code, out = run([obc, "-src", src, "-opt", opt, "-dest", dest], env, work)
            check("-opt %s: compiles" % opt, code == 0 and os.path.isfile(dest), out)
            if not os.path.isfile(dest):
                continue
            for mode in ([], ["--jit=1"], ["--jit=off"]):
                code, out = run([obr] + mode + [dest], env, work)
                lines = [line.strip() for line in out.splitlines() if line.strip()]
                check("-opt %s %s: the statements print %s" % (opt, mode[0] if mode else "default", " ".join(EXPECTED)),
                      code == 0 and lines == EXPECTED, "exit=%d got %r" % (code, lines))
    print("\n%d failure(s)" % len(failures))
    return 1 if failures else 0

if __name__ == "__main__":
    sys.exit(main())
