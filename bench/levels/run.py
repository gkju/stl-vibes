#!/usr/bin/env python3
"""Build levels.cpp for several processors and libraries, run it, and print std's time over ours.

    run.py --work DIR [--include new=include,old=/other/include] [--march x86-64-v2,x86-64-v3]
           [--compilers g++,clang++] [--parts 1,2,3] [--cpus 8,10,12,14] [--rounds 9]
           [--jobs 3] [--below 0.95] [--only "find"] [--built]

One program runs on each CPU of --cpus at a time, so name one CPU to rule out that they
disturb each other. With --rounds 0 it only builds, and with --built it only times. The
lock keeps other benchmarks that take it from running meanwhile.
DIR gets the programs, one CSV per program and results.csv with every row.
"""
import argparse, collections, concurrent.futures as cf, csv, fcntl, queue, subprocess, sys
from pathlib import Path

here = Path(__file__).resolve().parent
a = argparse.ArgumentParser()
a.add_argument("--work", type=Path, required=True)
a.add_argument("--include", default=f"new={here.parent.parent / 'include'}")
a.add_argument("--march", default="x86-64-v2,x86-64-v3,x86-64-v4")
a.add_argument("--compilers", default="g++,clang++")
a.add_argument("--parts", default="1,2,3"); a.add_argument("--cpus", default="8")
a.add_argument("--rounds", default="9"); a.add_argument("--only", default="")
a.add_argument("--jobs", type=int, default=3); a.add_argument("--below", type=float)
a.add_argument("--lock", default="/tmp/stl-vibes-bench.lock")
a.add_argument("--built", action="store_true")
a = a.parse_args(); a.work.mkdir(parents=True, exist_ok=True)

libraries = dict(x.split("=", 1) for x in a.include.split(","))
builds = [(lib, march, c, part) for part in a.parts.split(",") for c in a.compilers.split(",")
          for march in a.march.split(",") for lib in libraries]
def path(b): return a.work / ".".join((b[0], b[1], Path(b[2]).name, b[3]))

def build(b):
    lib, march, c, part = b
    subprocess.run([c, "-std=c++20", "-O3", f"-march={march}", f"-DPART={part}", f"-I{libraries[lib]}",
                    str(here / "levels.cpp"), "-o", str(path(b))], check=True)
if not a.built:
    with cf.ThreadPoolExecutor(a.jobs) as pool: list(pool.map(build, builds))
if a.rounds == "0": sys.exit()

cpus = queue.Queue()
for c in a.cpus.split(","): cpus.put(c)
def run(b):
    cpu = cpus.get()
    try: out = subprocess.run(["taskset", "-c", cpu, str(path(b)), a.only, a.rounds], check=True, capture_output=True, text=True).stdout
    finally: cpus.put(cpu)
    Path(f"{path(b)}.csv").write_text(out)
    print("timed", path(b).name, file=sys.stderr, flush=True)
    return b, list(csv.DictReader(out.splitlines()))
with open(a.lock, "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    with cf.ThreadPoolExecutor(cpus.qsize()) as pool: results = list(pool.map(run, builds))

table, everything = collections.defaultdict(dict), []
for (lib, march, c, part), rows in results:
    for r in rows:
        everything.append([lib, march, Path(c).name, *r.values()])
        table[r["what"], int(r["n"])][lib, march, Path(c).name] = float(r["std_ns"]) / float(r["vibes_ns"])
with open(a.work / "results.csv", "w", newline="") as f:
    csv.writer(f, lineterminator="\n").writerows([("library", "march", "compiler", "what", "n", "std_ns", "vibes_ns", "std_cycles", "vibes_cycles"), *everything])
columns = list(dict.fromkeys((lib, march, Path(c).name) for lib, march, c, _ in builds))
print("| Operation | Elements | " + " | ".join(" ".join(c) for c in columns) + " |")
print("| --- | ---: |" + " ---: |" * len(columns))
for (what, n), cells in table.items():
    if a.below and min(cells.values()) >= a.below: continue
    print(f"| {what} | {n:,} | " + " | ".join(f"{cells[c]:.2f}" if c in cells else "" for c in columns) + " |")
