#!/usr/bin/env python3
"""Time the vibes unordered containers against std:: and EASTL.

    python3 bench/unordered/run.py gcc=build-gcc clang=... --out results.csv

Every timing is a separate pinned process, and the implementations take turns
within a round. A run counts only while the rest of the machine is quiet. The
CSV holds the median of the rounds, in nanoseconds per operation, and how far
apart the slowest and the fastest round were.
"""
import argparse
import collections
import csv
import os
import statistics
import subprocess
import sys
import time

CASES = ["set/u32", "set/u64", "set/text", "map/u64", "map/u64_counting", "map/long_text"]
SIZES = [16, 256, 3000, 65536, 1048576, 1600000]  # 3000 and 1600000 nearly fill our tables.
IMPLS = ["std", "eastl", "vibes", "fast", "fastfast"]


def busy():
    with open("/proc/stat") as f:
        t = [int(x) for x in f.readline().split()[1:9]]
    return (sum(t) - t[3] - t[4]) / os.sysconf("SC_CLK_TCK")


def with_load(run):
    """What run() returns, and how many CPUs something else kept busy meanwhile."""
    start, before, own = time.monotonic(), busy(), sum(os.times()[:4])
    result = run()
    others = busy() - before - (sum(os.times()[:4]) - own)
    return result, max(0.0, others) / max(time.monotonic() - start, 0.01)


def timed(command, limit):
    for attempt in range(200):
        out, load = with_load(lambda: subprocess.run(command, check=True, capture_output=True, text=True).stdout)
        if load <= limit:
            return csv.reader(out.splitlines())
        print(f"{load:.1f} other CPUs busy, retrying {' '.join(command[3:])}", file=sys.stderr, flush=True)
        while with_load(lambda: time.sleep(1))[1] > limit:
            time.sleep(4)
    sys.exit("the machine did not become quiet")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("binaries", nargs="+", metavar="compiler=path")
    p.add_argument("--cpu", default="22")
    p.add_argument("--rounds", type=int, default=3)
    p.add_argument("--cases", default=",".join(CASES))
    p.add_argument("--sizes", default=",".join(map(str, SIZES)))
    p.add_argument("--impls", default=",".join(IMPLS))
    p.add_argument("--quiet", type=float, default=0.5, help="other CPUs allowed to be busy")
    p.add_argument("--out", required=True)
    a = p.parse_args()

    impls = a.impls.split(",")
    samples = collections.defaultdict(lambda: collections.defaultdict(list))
    for r in range(a.rounds):
        for binary in a.binaries:
            compiler, path = binary.split("=", 1)
            for case in a.cases.split(","):
                for n in a.sizes.split(","):
                    for i in impls[r % len(impls):] + impls[:r % len(impls)]:
                        for shape, _, type_, _, op, ns in timed(["taskset", "-c", a.cpu, path, i, *case.split("/"), n], a.quiet):
                            samples[compiler, shape, type_, int(n), op][i].append(float(ns))
        print(f"round {r + 1} of {a.rounds} done", file=sys.stderr, flush=True)

    with open(a.out, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["compiler", "container", "key", "n", "operation", *impls, *(f"{i}_spread" for i in impls)])
        for key, s in samples.items():
            w.writerow([*key, *(f"{statistics.median(s[i]):.4g}" if i in s else "" for i in impls),
                        *(f"{max(s[i]) / max(min(s[i]), 1e-9):.2f}" if i in s else "" for i in impls)])


if __name__ == "__main__":
    main()
