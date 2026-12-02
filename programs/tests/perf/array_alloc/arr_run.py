#!/usr/bin/env python3
"""
arr_run.py <runs> <spec-file> <name>=<obr> [<name>=<obr> ...] [--only SUBSTR] [--cpus LIST] [--obr-arg ARG]

Interleaved A/B driver for the array-allocation benchmarks (Linux; docs/ARRAY_ALLOCATION.md).
A spec line is   label  elements  program.obe  arg...   ('#' comments). An argument ITER is the
repetition count: the row is run with ITER=0 ("fixed") and with the calibrated count, and the
difference is reported per element (elements * repetitions). A row without ITER is reported whole.
Every round runs each VM once, in an order that rotates by round, so drift in the machine hits
all of them alike. Reports per VM the median, min and max over the rounds (CPU = user+sys from
wait4, wall, peak RSS) and the ratio of medians against the first VM.
OBJECK_LIB_PATH must be set. Check the load first (uptime).
"""
import os, statistics, subprocess, sys, time

def run(cmd, cpus):
    if cpus:
        cmd = ["taskset", "-c", cpus] + cmd
    t0 = time.perf_counter()
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    out = p.stdout.read()
    _, status, ru = os.wait4(p.pid, 0)
    wall = time.perf_counter() - t0
    if os.waitstatus_to_exitcode(status) != 0:
        raise RuntimeError("failed: %s" % " ".join(cmd))
    return ru.ru_utime + ru.ru_stime, wall, ru.ru_maxrss * 1024, out

def main():
    argv = sys.argv[1:]
    def opt(name):
        if name in argv:
            i = argv.index(name); v = argv[i + 1]; del argv[i:i + 2]; return v
        return None
    only, cpus, obr_arg = opt("--only"), opt("--cpus"), opt("--obr-arg")
    runs, specf = int(argv[0]), argv[1]
    vms = [a.split("=", 1) for a in argv[2:]]
    work = os.path.dirname(os.path.abspath(specf))
    print("%-14s %-8s %12s %12s %12s %7s %7s %10s %8s" % ("label", "vm", "cpu_med", "cpu_min", "cpu_max", "spread", "ratio", "wall_med", "rss_MB"))
    for line in open(specf):
        f = line.split("#")[0].split()
        if len(f) < 3 or (only and only not in f[0]):
            continue
        label, elems, prog, args = f[0], int(f[1]), f[2], f[3:]
        has_iter = "ITER" in args
        def cmd(obr, reps):
            return [obr] + ([obr_arg] if obr_arg else []) + [os.path.join(work, prog)] + [str(reps) if a == "ITER" else a for a in args]
        reps = 1
        if has_iter:
            while True:
                d = run(cmd(vms[0][1], reps), cpus)[0] - run(cmd(vms[0][1], 0), cpus)[0]
                if d > 0.3 or reps > 1 << 24:
                    break
                reps = reps * 2 if d < 0.03 else max(reps + 1, int(reps * 0.4 / max(d, 1e-3)))
        res = dict((n, []) for n, _ in vms)
        outs = set()
        for r in range(runs):
            order = vms[r % len(vms):] + vms[:r % len(vms)]
            for name, obr in order:
                c, w, rss, out = run(cmd(obr, reps), cpus)
                outs.add(out)
                if has_iter:
                    c0, w0, _, _ = run(cmd(obr, 0), cpus)
                    c, w = c - c0, w - w0
                res[name].append((c, w, rss))
        scale = 1e9 / (elems * reps) if has_iter else 1e3
        unit = "ns" if has_iter else "ms"
        base = None
        for name, _ in vms:
            cs = [x[0] * scale for x in res[name]]
            m = statistics.median(cs)
            base = base or m
            print("%-14s %-8s %10.1f%s %10.1f%s %10.1f%s %6.0f%% %7.3f %8.1f%s %8.0f" % (label, name, m, unit, min(cs), unit, max(cs), unit,
                  (max(cs) - min(cs)) / m * 100, m / base, statistics.median(x[1] * scale for x in res[name]), unit,
                  statistics.median(x[2] for x in res[name]) / 1e6))
        if len(outs) != 1:
            print("%-14s OUTPUT DIFFERS between VMs or runs" % label)
        sys.stdout.flush()

main()
