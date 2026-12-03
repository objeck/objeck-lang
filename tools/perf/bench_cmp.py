#!/usr/bin/env python3
# Compare two Objeck deploy trees on the same sources: interleaved runs, pinned core, median.
import os, subprocess, sys, time, statistics, glob

OLD = os.path.expanduser("~/bench_old/core/release/deploy")
NEW = os.path.expanduser("~/verify_master/core/release/deploy")
SRC = os.path.expanduser("~/verify_master/programs/tests")
WORK = os.path.expanduser("~/bench_work"); os.makedirs(WORK, exist_ok=True)
RUNS = int(sys.argv[1]) if len(sys.argv) > 1 else 5
CORE = "2"

BENCH = [("clbg/binarytrees", ["16"]), ("clbg/nbody", ["5000000"]), ("clbg/fannkuchredux", ["10"]),
         ("clbg/spectralnorm", ["1500"]), ("clbg/mandelbrot", ["2000"]), ("clbg/fasta", ["2500000"])]
for f in sorted(glob.glob(SRC + "/perf/bench_*.obs")):
    BENCH.append(("perf/" + os.path.basename(f)[:-4], []))

def env(tree):
    e = dict(os.environ); e["OBJECK_LIB_PATH"] = tree + "/lib"
    nat = tree + "/lib/native"
    e["LD_LIBRARY_PATH"] = nat + ":" + e.get("LD_LIBRARY_PATH", "")
    return e

def compile_(tree, name):
    out = f"{WORK}/{os.path.basename(tree.rstrip('/').split('/core')[0])}_{name.replace('/', '_')}.obe"
    r = subprocess.run([tree + "/bin/obc", "-src", f"{SRC}/{name}.obs", "-dest", out, "-opt", "s3"],
                       env=env(tree), capture_output=True, text=True)
    return out if r.returncode == 0 else None

def run(tree, obe, args):
    t = time.perf_counter()
    r = subprocess.run(["taskset", "-c", CORE, tree + "/bin/obr", obe] + args, env=env(tree),
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return (time.perf_counter() - t) if r.returncode == 0 else None

print("bench,old_s,new_s,new/old,change")
for name, args in BENCH:
    o, n = compile_(OLD, name), compile_(NEW, name)
    if not o or not n:
        print(f"{name},compile-failed"); continue
    to, tn = [], []
    run(OLD, o, args); run(NEW, n, args)  # warm the file cache
    for i in range(RUNS):
        a, b = (run(OLD, o, args), run(NEW, n, args)) if i % 2 == 0 else (None, None)
        if i % 2 == 1:
            b = run(NEW, n, args); a = run(OLD, o, args)
        if a: to.append(a)
        if b: tn.append(b)
    if not to or not tn:
        print(f"{name},run-failed"); continue
    mo, mn = statistics.median(to), statistics.median(tn)
    print(f"{name},{mo:.3f},{mn:.3f},{mn / mo:.3f},{(mn / mo - 1) * 100:+.1f}%", flush=True)
