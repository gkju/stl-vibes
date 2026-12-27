#!/usr/bin/env python3
"""Time programs built once per library and compare each with std.

    run.py --bin DIR --out runs.csv [--sizes sizes.csv | --stdin DIR] [--reps 9] [--cpu 12]

DIR holds name.<compiler>.<library>, numbered as in containers.hpp. With --sizes the programs
report their own solving time. With --stdin they read DIR/name.txt and whole runs are timed.
Within a repetition the libraries take turns back to back in random order. All must print the same
output. A run counts only if the rest of the machine was quiet. The lock keeps other benchmarks
that take it from running at the same time. The CSV has every accepted time.
"""
import argparse, collections, csv, fcntl, hashlib, os, random, re, subprocess, sys, time
from pathlib import Path

def busy():
    with open("/proc/stat") as f: t = [int(x) for x in f.readline().split()[1:9]]
    return (sum(t) - t[3] - t[4]) / os.sysconf("SC_CLK_TCK")

def own(): return sum(os.times()[:4])

def quiet(limit):
    """Wait until other programs use less than limit CPUs."""
    for _ in range(600):
        a, o, t = busy(), own(), time.monotonic()
        time.sleep(0.3)
        if (busy() - a - (own() - o)) / (time.monotonic() - t) <= limit: return
        time.sleep(2)
    sys.exit("the machine did not become quiet")

def run(cmd, stdin, limit):
    for _ in range(100):
        with open(stdin or os.devnull, "rb") as f:
            b, o, t = busy(), own(), time.perf_counter()
            p = subprocess.run(["taskset", "-c", CPU, *cmd], stdin=f, capture_output=True)
            wall = time.perf_counter() - t
        # Clock ticks are 10 ms, so allow two of them on short runs.
        others = busy() - b - (own() - o)
        if p.returncode: sys.exit(f"{cmd} exited {p.returncode}")
        if others <= limit * wall + 0.02:
            m = re.search(rb"seconds (\S+)", p.stderr)
            return wall if stdin else float(m[1]), hashlib.sha256(p.stdout).hexdigest()
        global rejected; rejected += 1
        quiet(limit)
    sys.exit(f"{cmd} was always disturbed")

a = argparse.ArgumentParser()
a.add_argument("--bin", type=Path, required=True); a.add_argument("--out", required=True)
a.add_argument("--sizes"); a.add_argument("--stdin", type=Path); a.add_argument("--only", default="")
a.add_argument("--skip", default="", help="name.library to leave out, separated by commas")
a.add_argument("--reps", type=int, default=9); a.add_argument("--cpu", default="12")
a.add_argument("--limit", type=float, default=0.5); a.add_argument("--lock", default="/tmp/stl-vibes-bench.lock")
a = a.parse_args(); CPU = a.cpu; rejected = 0; rng = random.Random(1979)
groups = []
if a.sizes:
    for r in csv.DictReader(open(a.sizes)):
        for size in ("small", "large"): groups.append((r["program"], size, [r[f"{size}_n"], r[f"{size}_inputs"]], None))
else:
    for f in sorted(a.stdin.glob("*.txt")): groups.append((f.stem, "whole", [], str(f)))
if a.only: groups = [g for g in groups if g[0] in a.only.split(",")]
skip = set(a.skip.split(","))
output, rows = {}, []
lock = open(a.lock, "a")
fcntl.flock(lock, fcntl.LOCK_EX)
for rep in range(a.reps):
    quiet(a.limit)
    order = [(g, c) for g in groups for c in ("g++", "clang++")]
    rng.shuffle(order)
    for (name, size, args, stdin), c in order:
        exes = [e for e in a.bin.glob(f"{name}.{c}.[0-9]") if f"{name}.{e.suffix[1:]}" not in skip]
        for e in rng.sample(sorted(exes), len(exes)):
            t, digest = run([str(e), *args], stdin, a.limit)
            if output.setdefault((name, size), digest) != digest: sys.exit(f"output differs: {e} {size}")
            rows.append((name, size, c, e.suffix[1:], rep, f"{t:.6f}"))
    print(f"round {rep + 1} of {a.reps}, {rejected} runs repeated so far", file=sys.stderr, flush=True)
lock.close()
with open(a.out, "w", newline="") as f:
    csv.writer(f, lineterminator="\n").writerows([("program", "size", "compiler", "library", "round", "seconds"), *rows])
