#!/usr/bin/env python3
"""Time every container on every shape of keys and write the medians.

    run.py gcc=./bench-gcc [clang=./bench-clang] --out results.csv

Every timing is a separate pinned process, and the types take turns within a round. A run
counts only while the rest of the machine is quiet. The lock keeps other benchmarks that
take it from running at the same time.
"""
import argparse, collections, csv, fcntl, os, statistics, subprocess, sys, time

TYPES = "std,eastl,vibes,fast,fastfast,hash,uniform,uniform_fit,quantiles,quantiles_fit,dense"
SHAPES = "uniform,dense,ascending,bell,skewed,clustered,drifting,moved"


def busy():
    with open("/proc/stat") as f:
        t = [int(x) for x in f.readline().split()[1:9]]
    return (sum(t) - t[3] - t[4]) / os.sysconf("SC_CLK_TCK")


def others(run):
    """The mean number of CPUs that other programs kept busy while run() ran."""
    own, b, t = sum(os.times()[:4]), busy(), time.monotonic()
    result = run()
    return result, (busy() - b - sum(os.times()[:4]) + own) / max(0.01, time.monotonic() - t)


def timed(command, limit):
    for attempt in range(100):
        _, load = others(lambda: time.sleep(0.1))
        if load <= limit:
            out, load = others(lambda: subprocess.run(command, check=True, capture_output=True, text=True).stdout)
            if load <= limit:
                return csv.reader(out.splitlines())
        time.sleep(min(10, 0.5 + attempt))
    sys.exit("the machine did not become quiet")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("binaries", nargs="+", metavar="compiler=path")
    p.add_argument("--types", default=TYPES)
    p.add_argument("--keys", default="u32")
    p.add_argument("--shapes", default=SHAPES)
    p.add_argument("--sizes", default="16,1024,65536,1048576")
    p.add_argument("--rounds", type=int, default=3)
    p.add_argument("--cpu", default="22")
    p.add_argument("--quiet", type=float, default=2.0, help="other CPUs allowed to be busy")
    p.add_argument("--lock", default="/tmp/stl-vibes-bench.lock")
    p.add_argument("--share", action="store_true", help="give up the lock between rounds")
    p.add_argument("--out", required=True)
    a = p.parse_args()
    types, samples = a.types.split(","), collections.defaultdict(lambda: collections.defaultdict(list))
    lock = open(a.lock, "a")
    for round_ in range(a.rounds):
        fcntl.flock(lock, fcntl.LOCK_EX)
        for key, shape, n, binary in ((k, s, n, b) for k in a.keys.split(",") for s in a.shapes.split(",") for n in a.sizes.split(",") for b in a.binaries):
            compiler, path = binary.split("=", 1)
            turn = round_ * 3 % len(types)
            for t in types[turn:] + types[:turn]:
                if t == "dense" and (key in ("f32", "f64") or shape not in ("dense", "uniform", "clustered")):
                    continue
                for _, _, _, _, operation, value in timed(["taskset", "-c", a.cpu, path, t, key, shape, n], a.quiet):
                    samples[compiler, key, shape, int(n), operation][t].append(float(value))
        with open(a.out, "w", newline="") as f:
            w = csv.writer(f, lineterminator="\n")
            w.writerow(["compiler", "key", "shape", "n", "operation", *types, *(f"{t}_spread" for t in types)])
            for key, s in samples.items():
                w.writerow([*key, *(f"{statistics.median(s[t]):.4g}" if t in s else "" for t in types),
                            *(f"{max(s[t]) / max(min(s[t]), 1e-9):.2f}" if t in s else "" for t in types)])
        print(f"round {round_ + 1} of {a.rounds} done", file=sys.stderr, flush=True)
        if a.share:
            fcntl.flock(lock, fcntl.LOCK_UN) # Whoever waits gets a turn.
            time.sleep(1)


if __name__ == "__main__":
    main()
