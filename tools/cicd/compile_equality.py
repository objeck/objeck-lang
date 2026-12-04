#!/usr/bin/env python3
"""Compile every Objeck source with two compilers and compare the results.

A refactor of the compiler, the VM front end or a library must not change what the
compiler produces. This runs the OLD and the NEW `obc` over the same sources and reports
every source whose outcome differs: the exit status, the diagnostics text, or the bytes of
the produced `.obe`. A source that fails to compile counts too: it must fail the same way.

  python tools/cicd/compile_equality.py --old <obc> --new <obc> --lib-path <dir with the .obl files>
         [--roots programs/regression programs/examples ...] [--jobs N] [--opt s3]

The library list per source is the regression runner's (cipher,collect,xml,json plus the
`# EXTRA_LIBS:` line of the file). Sources that need other libraries fail in both compilers
the same way, which still compares equal. Exit 0 when nothing differs, 1 otherwise.
"""
import argparse
import concurrent.futures
import hashlib
import os
import re
import subprocess
import sys
import tempfile

BASE_LIBS = "cipher,collect,xml,json"
EXTRA = re.compile(rb"#\s*EXTRA_LIBS:\s*([A-Za-z0-9_,]+)")


def libs_for(path):
    with open(path, "rb") as f:
        head = f.read(4096)
    m = EXTRA.search(head)
    return BASE_LIBS + ("," + m.group(1).decode() if m else "")


def compile_one(obc, lib_path, src, libs, opt, work):
    out = os.path.join(work, "out.obe")
    if os.path.exists(out):
        os.remove(out)
    env = dict(os.environ, OBJECK_LIB_PATH=lib_path)
    cmd = [obc, "-src", src, "-lib", libs, "-dest", out]
    if opt:
        cmd += ["-opt", opt]
    try:
        p = subprocess.run(cmd, capture_output=True, env=env, timeout=300)
    except subprocess.TimeoutExpired:
        return ("timeout", "", "")
    digest = ""
    if os.path.exists(out):
        with open(out, "rb") as f:
            digest = hashlib.sha256(f.read()).hexdigest()
    # the destination path is in the output; drop it so two work dirs compare equal
    text = (p.stdout + p.stderr).decode("utf-8", "replace").replace(out, "<out>").replace("\\", "/")
    text = text.replace(work.replace("\\", "/"), "<work>")
    return (p.returncode, text, digest)


def check(args, src):
    libs = libs_for(src)
    with tempfile.TemporaryDirectory() as wa, tempfile.TemporaryDirectory() as wb:
        a = compile_one(args.old, args.lib_path, src, libs, args.opt, wa)
        b = compile_one(args.new, args.lib_path, src, libs, args.opt, wb)
    return src, a, b


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--old", required=True, help="the reference obc")
    ap.add_argument("--new", required=True, help="the obc under test")
    ap.add_argument("--lib-path", required=True, help="directory holding the .obl libraries (OBJECK_LIB_PATH)")
    ap.add_argument("--roots", nargs="+", default=["programs/regression"], help="directories searched for .obs files")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) // 2))
    ap.add_argument("--opt", default="", help="optimization level for -opt, e.g. s3")
    ap.add_argument("--limit", type=int, default=0, help="only the first N sources (a quick check)")
    args = ap.parse_args()

    sources = []
    for root in args.roots:
        for d, _, files in os.walk(root):
            sources += [os.path.join(d, f) for f in files if f.endswith(".obs")]
    sources.sort()
    if args.limit:
        sources = sources[: args.limit]
    print(f"{len(sources)} sources, {args.jobs} jobs, opt={args.opt or 'default'}")

    diffs = []
    same_fail = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for src, a, b in pool.map(lambda s: check(args, s), sources):
            if a != b:
                diffs.append((src, a, b))
            elif a[0] != 0:
                same_fail += 1
    ok = len(sources) - len(diffs)
    print(f"identical: {ok} ({same_fail} of them fail to compile, identically); different: {len(diffs)}")
    for src, a, b in diffs[:40]:
        what = []
        if a[0] != b[0]:
            what.append(f"exit {a[0]} vs {b[0]}")
        if a[1] != b[1]:
            what.append("diagnostics differ")
        if a[2] != b[2]:
            what.append("obe bytes differ")
        print(f"  DIFF {src}: {', '.join(what)}")
        if a[1] != b[1]:
            la, lb = a[1].splitlines(), b[1].splitlines()
            for x in lb:
                if x not in la:
                    print(f"      new only: {x[:160]}")
                    break
            for x in la:
                if x not in lb:
                    print(f"      old only: {x[:160]}")
                    break
    return 1 if diffs else 0


if __name__ == "__main__":
    sys.exit(main())
