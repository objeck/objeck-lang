#!/usr/bin/env python3
"""tools/lsp/scripts/update_lsp.sh must not write over the programs and native
libraries of an installed language server: a server that is running holds them, and
macOS kills a process whose code is written over. A hard link to each old file
stands for the server's hold on it: it has to keep the old bytes.

Two updates may run at once: neither may rename into place what the other is still
copying. A "cp" of the test's own, first on PATH, runs a whole second update in the
middle of the first one's copy of obr.

POSIX only; Windows updates with update_lsp.cmd.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HELD = ["bin/obr", "bin/obd", "lib/native/libobjk_diags.so", "lib/native/libobjk_diags.dylib",
        "lib/lang.obl", "lib/cacert.pem", "lib/config.ini", "objeck_lsp.obe", "objk_apis.json"]

# the server's own files are taken from the server folder, the rest from the installation
SERVER_FILES = ["objeck_lsp.obe", "objk_apis.json"]

# in the first update's copy of obr: part of it is written, a second update runs from start to
# end, and the copy goes on into the file it has open
SLOW_CP = """#!/bin/bash
if [ -n "$OVERLAP" ] && [ "$1" = "$OVERLAP" ]; then
    exec 3> "$2"
    printf 'part of ' >&3
    OVERLAP= bash "$SCRIPT" "$INSTALL" "$SERVER" > /dev/null 2>&1 || exit 1
    printf 'a copy that is not finished' >&3
    cat "$LSP_OBR" > "$SEEN"
    exec 3>&-
fi
exec "$REAL_CP" "$@"
"""


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as out:
        out.write(text)


def read(path):
    with open(path) as src:
        return src.read()


def main():
    if os.name == "nt":
        print("SKIP: update_lsp.sh is for Linux and macOS")
        return 0

    here = os.path.dirname(os.path.abspath(__file__))
    script = os.path.join(here, "..", "..", "tools", "lsp", "scripts", "update_lsp.sh")
    root = tempfile.mkdtemp(prefix="lsp_update_")
    try:
        home = os.path.join(root, "home")
        lsp = os.path.join(home, ".objeck-lsp")
        install = os.path.join(root, "objeck")
        server = os.path.join(root, "server")
        for name in HELD:
            write(os.path.join(server if name in SERVER_FILES else install, name), "new " + name)
            write(os.path.join(lsp, name), "old " + name)
            os.link(os.path.join(lsp, name), os.path.join(root, os.path.basename(name) + ".held"))

        env = dict(os.environ, HOME=home)
        done = subprocess.run(["bash", script, install, server], env=env, capture_output=True, text=True)

        failures = []
        if done.returncode != 0:
            failures.append("the script failed: " + done.stdout + done.stderr)
        for name in HELD:
            if read(os.path.join(lsp, name)) != "new " + name:
                failures.append(name + " was not updated")
            if read(os.path.join(root, os.path.basename(name) + ".held")) != "old " + name:
                failures.append(name + " was written over, under a running server")
        for name in ["bin/obr", "bin/obd"]:
            if not os.access(os.path.join(lsp, name), os.X_OK):
                failures.append(name + " is not executable")
        # the same again, with a second update in the middle of it
        slow = os.path.join(root, "slow", "cp")
        write(slow, SLOW_CP)
        os.chmod(slow, 0o755)
        seen = os.path.join(root, "seen")
        env.update(PATH=os.path.dirname(slow) + os.pathsep + env["PATH"], REAL_CP=shutil.which("cp"),
                   OVERLAP=os.path.join(install, "bin", "obr"), SCRIPT=script, INSTALL=install,
                   SERVER=server, LSP_OBR=os.path.join(lsp, "bin", "obr"), SEEN=seen)
        done = subprocess.run(["bash", script, install, server], env=env, capture_output=True, text=True)
        if done.returncode != 0:
            failures.append("an update beside another failed: " + done.stdout + done.stderr)
        if not os.path.exists(seen) or read(seen) != "new bin/obr":
            failures.append("an update installed what another was still copying")
        if read(os.path.join(lsp, "bin", "obr")) != "new bin/obr" or not os.access(os.path.join(lsp, "bin", "obr"), os.X_OK):
            failures.append("bin/obr is not whole and executable after two updates at once")

        left = [f for _, folders, files in os.walk(lsp) for f in folders + files
                if f.endswith(".new") or f.startswith(".update.")]
        if left:
            failures.append("left behind: " + ", ".join(left))

        for failure in failures:
            print("FAIL: " + failure)
        if not failures:
            print("PASS: update_lsp.sh replaces the runtime's files and writes over none")
        return 1 if failures else 0
    finally:
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
