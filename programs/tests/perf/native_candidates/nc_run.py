#!/usr/bin/env python3
"""
nc_run.py <bin_dir> <work_dir> <modes> <runs> <spec-file> [--only SUBSTR]

Median-of-N driver for the native-candidate benchmarks (Linux). <bin_dir> holds obc and obr with the
libraries in the sibling lib/. A spec line is   label  program  test  n   or   label @ program arg... ITER   (whitespace separated,
'#' comments), where program is a compiled .obe in <work_dir> that takes `<test> <n> <repetitions>`
(coll_bench.obe, nc_bench.obe). Per row and mode:
  1. calibrate the repetitions so (full - fixed) is about 0.4 s of CPU,
  2. run `fixed` (0 repetitions) and `full` alternately <runs> times (alternating modes too),
  3. report median ns per element of (full - fixed) with min and max over the paired runs,
     where an element is n * repetitions (so one-call-per-repetition tests read as ns per n).
CPU time is user+sys from wait4. Check the box load first (uptime); other jobs inflate the spread.
"""
import os, resource, statistics, subprocess, sys, time

def cpu(cmd, env):
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    _, status, ru = os.wait4(p.pid, 0)
    if os.waitstatus_to_exitcode(status) != 0:
        raise RuntimeError("failed: %s" % " ".join(cmd))
    return ru.ru_utime + ru.ru_stime

def main():
    bin_dir, work, modes, runs, specf = sys.argv[1:6]
    only = sys.argv[sys.argv.index("--only") + 1] if "--only" in sys.argv else None
    runs = int(runs)
    modes = modes.split(",")
    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(os.path.abspath(bin_dir)), "lib")
    obr = os.path.join(bin_dir, "obr")
    def cmd(mode, prog, test, n, reps):
        c = [obr] + (["--jit=off"] if mode == "nojit" else [])
        if isinstance(test, list):   # '@' rows: program plus its own arguments, ITER replaced by the repetitions
            return c + [os.path.join(work, prog + ".obe")] + [str(reps) if a == "ITER" else a for a in test]
        return c + [os.path.join(work, prog + ".obe"), test, str(n), str(reps)]
    print("%-22s %-6s %9s %9s %9s %9s  %s" % ("label", "mode", "median", "min", "max", "spread%", "n,reps"))
    for line in open(specf):
        line = line.split("#")[0].split()
        if len(line) < 4 or (only and only not in line[0]):
            continue
        if line[1] == "@":      # label @ program arg... ITER   (one element = one iteration)
            label, prog, test, n = line[0], line[2], line[3:], 1
        else:
            label, prog, test, n = line[0], line[1], line[2], int(line[3])
        for mode in modes:
            reps = 1
            try:
                while True:
                    base = cpu(cmd(mode, prog, test, n, 0), env)
                    full = cpu(cmd(mode, prog, test, n, reps), env)
                    d = full - base
                    if d > 0.3 or reps > 1 << 24:
                        break
                    reps = reps * 2 if d < 0.03 else max(reps + 1, int(reps * 0.4 / max(d, 1e-3)))
            except RuntimeError as e:
                print("%-22s %-6s FAIL %s" % (label, mode, e)); continue
            diffs = []
            for _ in range(runs):
                b = cpu(cmd(mode, prog, test, n, 0), env)
                f = cpu(cmd(mode, prog, test, n, reps), env)
                diffs.append((f - b) / (n * reps) * 1e9)
            m = statistics.median(diffs)
            print("%-22s %-6s %9.1f %9.1f %9.1f %8.0f%%  %d,%d" % (label, mode, m, min(diffs), max(diffs),
                  (max(diffs) - min(diffs)) / m * 100 if m else 0, n, reps))
            sys.stdout.flush()

main()
