#!/usr/bin/env python3
"""Run the binary built from writes.cpp for several sets and sizes, and write the medians.

Every timing is a separate pinned process, and the sets take turns within a round.
A run counts only while the rest of the machine is quiet.
"""
import argparse
import collections
import csv
import statistics

from run import Watched, timed

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("binaries", nargs="+", metavar="compiler=path")
p.add_argument("--impls", default="std,eastl,fastfast,fastwrite,fastbuffer")
p.add_argument("--types", default="u32,u64,map_u32")
p.add_argument("--sizes", default="16,1024,65536,1048576")
p.add_argument("--latency", action="store_true")
p.add_argument("--cpu", type=int, default=22)
p.add_argument("--rounds", type=int, default=3)
p.add_argument("--quiet", type=float, default=2.0, help="other CPUs allowed to be busy")
p.add_argument("--probe", help="bench/ordered/probe.cpp, compiled")
p.add_argument("--out", required=True)
a = p.parse_args()

impls = a.impls.split(",")
samples = collections.defaultdict(lambda: collections.defaultdict(list))
watched = Watched(a.out + ".machine.csv", a.probe)
with open(a.out + ".log", "w") as log:
    for r in range(a.rounds):
        for type_ in a.types.split(","):
            for n in a.sizes.split(","):
                for binary in a.binaries:
                    compiler, path = binary.split("=", 1)
                    for impl in impls[r % len(impls):] + impls[:r % len(impls)]:
                        command = ["taskset", "-c", str(a.cpu), path, impl, type_, n] + ["latency"] * a.latency
                        for _, _, size, op, value in timed(command, a.quiet, log, watched):
                            samples[compiler, type_, int(size), op][impl].append(float(value))
        print(f"round {r + 1} of {a.rounds} done", file=log, flush=True)

with open(a.out, "w", newline="") as f:
    w = csv.writer(f, lineterminator="\n")
    w.writerow(["compiler", "type", "n", "operation", *impls, *(f"{i}_spread" for i in impls)])
    for key, s in samples.items():
        w.writerow([*key, *(f"{statistics.median(s[i]):.4g}" for i in impls), *(f"{max(s[i]) / max(min(s[i]), 1e-9):.2f}" for i in impls)])
