#!/usr/bin/env python3
"""
A program bundled by obb runs from its bundle, started by the native launcher.

Usage: check_obb_bundle.py <bin_dir>

<bin_dir> must contain obc and obb (with .exe on Windows); the libraries are read
from the sibling lib/ directory, and the launcher (obn) from lib/native/misc.

obb copies the runtime, the program and its resources into one directory, and
puts the launcher there under the application's name. Nothing exercised either:
a release only checked that the files were there.

The bundle is built in a directory with a space in its name and then started
from somewhere else, with no Objeck variables set. It has to:

  run            find obr and the program from the launcher's own directory
  arguments      pass each argument on whole, spaces, quotes and non-ASCII included
  resources      read a resource by a path relative to the bundle's root
  exit status    give the program's exit status back
  environment    pass on variables whose names only start like PATH
  no PATH        start when PATH is not set at all
"""

import os
import subprocess
import sys
import tempfile

EXE = ".exe" if os.name == "nt" else ""

SOURCE = """use System.IO.Filesystem;

class Bundled {
  function : Main(args : String[]) ~ Nil {
    each(arg in args) {
      "arg=[{$arg}]"->PrintLine();
    };
    data := FileReader->ReadFile("app/resources/data.txt");
    if(data <> Nil) {
      "data=[{$data}]"->PrintLine();
    };
    kept := Runtime->GetEnvironmentVariable("PATH_KEPT");
    if(kept <> Nil) {
      "kept=[{$kept}]"->PrintLine();
    };
    Runtime->Exit(7);
  }
}
"""


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    root = os.path.dirname(bin_dir)
    obc = os.path.join(bin_dir, "obc" + EXE)
    obb = os.path.join(bin_dir, "obb" + EXE)
    obn = os.path.join(root, "lib", "native", "misc", "obn" + EXE)
    for needed in (obc, obb, obn):
        if not os.path.isfile(needed):
            print("missing: %s" % needed)
            return 2

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(root, "lib")

    failures = []

    # obb takes a directory for a toolchain only when it has these two. A tree of
    # just bin/ and lib/ (CI's test job) gets stand-ins, removed afterwards.
    stand_ins = [path for path in (os.path.join(root, name) for name in ("readme.html", "LICENSE"))
                 if not os.path.exists(path)]

    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + detail))
        if not cond:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="obb-bundle-") as work:
        source = os.path.join(work, "bundled.obs")
        with open(source, "w") as handle:
            handle.write(SOURCE)
        content = os.path.join(work, "content")
        os.mkdir(content)
        with open(os.path.join(content, "data.txt"), "w") as handle:
            handle.write("a resource")
        out = os.path.join(work, "out dir")
        os.mkdir(out)
        program = os.path.join(work, "bundled.obe")

        built = subprocess.run([obc, "-src", source, "-dest", program], env=env, capture_output=True, timeout=120)
        check("the program compiles", built.returncode == 0, built.stdout.decode(errors="replace")[-400:])
        if built.returncode != 0:
            return 1
        try:
            for path in stand_ins:
                with open(path, "w") as handle:
                    handle.write("stand-in written by check_obb_bundle.py\n")
            bundled = subprocess.run([obb, "-src_file", program, "-src_dir", content, "-to_dir", out,
                                      "-to_name", "my app", "-tool_dir", root],
                                     env=env, capture_output=True, timeout=300)
        finally:
            for path in stand_ins:
                if os.path.exists(path):
                    os.remove(path)
        launcher = os.path.join(out, "my app", "my app" + EXE)
        check("obb writes the bundle", bundled.returncode == 0 and os.path.isfile(launcher),
              (bundled.stdout + bundled.stderr).decode(errors="replace")[-400:])
        if not os.path.isfile(launcher):
            return 1

        # no Objeck variable reaches the bundle, and it is started from elsewhere
        clean = {key: value for key, value in os.environ.items() if not key.upper().startswith("OBJECK")}
        clean["PATH_KEPT"] = "yes"
        arguments = ["one", "two words", 'a "quoted" one', "na\u00efve"]

        def start(environment, args):
            done = subprocess.run([launcher] + args, cwd=work, env=environment, capture_output=True, timeout=120,
                                  stdin=subprocess.DEVNULL)
            return done.returncode, done.stdout.decode("utf-8", errors="replace").replace("\r\n", "\n"), \
                done.stderr.decode("utf-8", errors="replace")

        code, text, errors = start(clean, arguments)
        shown = "exit %s\n%s%s" % (code, text, errors)
        for argument in arguments:
            check("the argument %r arrives whole" % argument, "arg=[%s]\n" % argument in text, shown)
        check("a resource is read from the bundle", "data=[a resource]" in text, shown)
        check("the program's exit status comes back", code == 7, shown)
        check("a variable that only starts like PATH is passed on", "kept=[yes]" in text, shown)

        without = {key: value for key, value in clean.items() if key.upper() != "PATH"}
        code, text, errors = start(without, ["one"])
        check("the bundle starts with no PATH set", code == 7 and "arg=[one]\n" in text,
              "exit %s\n%s%s" % (code, text, errors))

    print("PASS: obb bundle" if not failures else "FAIL: obb bundle, %d wrong" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
