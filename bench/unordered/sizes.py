#!/usr/bin/env python3
"""Compare hash tables with elements of different sizes.

    python3 bench/unordered/sizes.py main=build/sizes-main:fastfast new=build/sizes:fastfast boost=build/sizes:boost --out sizes.csv
    python3 bench/unordered/sizes.py --show sizes.csv

Each table is a name, a binary built from sizes.cpp, and the container to time
in it. A table that has just grown is half empty and quick to search, so a
single number of elements favours whichever table happens to have grown. The
sizes are therefore spread over a doubling, and the summary has geometric means
over them, relative to the first table. The CSV has every timing, the best of
all passes, in nanoseconds per operation.
"""
import argparse
import csv
import fcntl
import math
import subprocess

BANDS = {
    "1k": [700, 900, 1150],
    "30k": [20000, 26000, 33000],
    "300k": [180000, 230000, 300000],
    "3m": [2000000, 2800000],
}
SHAPES = ["int4", "int8", "int64", "int256", "pair16", "key64", "key256", "text", "long_text"]


def measure(a):
    tables = {}
    for t in a.tables:
        name, rest = t.split("=", 1)
        tables[name] = rest.rsplit(":", 1)
    best = {}
    for _ in range(a.passes):
        with open(a.lock, "a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            one_pass(a, tables, best)
        write(a.out, tables, best)


def one_pass(a, tables, best):
    for band in a.bands.split(","):
        for n in BANDS[band]:
            for shape in a.shapes.split(","):
                for name, (path, impl) in tables.items():
                    out = subprocess.run(["taskset", "-c", a.cpu, path, impl, shape, str(n)], check=True, capture_output=True,
                                         text=True, stdin=subprocess.DEVNULL).stdout
                    for line in out.splitlines():
                        op, ns = line.split(",")
                        key = band, n, shape, op
                        row = best.setdefault(key, {})
                        row[name] = min(row.get(name, math.inf), float(ns))


def write(path, tables, best):
    with open(path, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["band", "elements", "shape", "operation", *tables])
        for key, row in best.items():
            w.writerow([*key, *(f"{row[t]:.4g}" for t in tables)])


def show(path):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    tables = list(rows[0])[4:]
    groups = {}
    for r in rows:
        groups.setdefault((r["band"], r["shape"]), {}).setdefault(r["operation"], []).append([float(r[t]) for t in tables])

    def mean(v):
        return math.exp(sum(math.log(max(x, 1e-3)) for x in v) / len(v))

    for (band, shape), ops in groups.items():
        print(f"{band} {shape}".ljust(20) + "".join(f"{op:>12}" for op in ops))
        print(f"  {tables[0]}, ns".ljust(20) + "".join(f"{mean([v[0] for v in values]):12.3g}" for values in ops.values()))
        for i, t in enumerate(tables[1:], 1):
            print(f"  {t} / {tables[0]}".ljust(20) + "".join(f"{mean([v[i] / max(v[0], 1e-3) for v in values]):12.2f}" for values in ops.values()))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("tables", nargs="*", metavar="name=binary:container")
    p.add_argument("--cpu", default="14")
    p.add_argument("--passes", type=int, default=2)
    p.add_argument("--bands", default="1k,30k,300k")
    p.add_argument("--shapes", default=",".join(SHAPES))
    p.add_argument("--lock", default="/dev/null", help="a file to lock during each pass, so that other benchmarks wait")
    p.add_argument("--out", default="sizes.csv")
    p.add_argument("--show", metavar="CSV")
    a = p.parse_args()
    if not a.show:
        measure(a)
    show(a.show or a.out)


if __name__ == "__main__":
    main()
