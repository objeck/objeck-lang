#!/usr/bin/env python3
"""tools/lsp/scripts/update_lsp.sh must not write over the programs and native
libraries of an installed language server: a server that is running holds them, and
macOS kills a process whose code is written over. A hard link to each old file
stands for the server's hold on it: it has to keep the old bytes.

POSIX only; Windows updates with update_lsp.cmd.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HELD = ["bin/obr", "bin/obd", "lib/native/libobjk_diags.so", "lib/native/libobjk_diags.dylib"]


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
            write(os.path.join(install, name), "new " + name)
            write(os.path.join(lsp, name), "old " + name)
            os.link(os.path.join(lsp, name), os.path.join(root, os.path.basename(name) + ".held"))
        write(os.path.join(install, "lib", "lang.obl"), "new library")
        write(os.path.join(server, "objeck_lsp.obe"), "new server")
        write(os.path.join(server, "objk_apis.json"), "{}")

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
        left = [f for _, _, files in os.walk(lsp) for f in files if f.endswith(".new")]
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
