#!/usr/bin/env python3
"""Print a Markdown table of nanoseconds, or with --against TYPE of speedups over it.

    table.py results/gcc-u32.csv --n 65536 --operations insert,find_hit,replace [--against fast]
"""
import argparse, csv

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("csv", nargs="+")
p.add_argument("--n", type=int, default=65536)
p.add_argument("--key", default="u32")
p.add_argument("--operations", default="insert,find_hit,find_other,find_waiting,lower_bound,walk_10_keys,walk_all,replace,queue,bytes")
p.add_argument("--types", default="std,eastl,fast,hash,uniform,quantiles")
p.add_argument("--against")
a = p.parse_args()
types = [t for t in a.types.split(",") if t != a.against]
print("| Keys | Operation |", " | ".join(types), "|")
print("|---|---|" + "--:|" * len(types))
for path in a.csv:
    for r in csv.DictReader(open(path)):
        if int(r["n"]) != a.n or r["key"] != a.key or r["operation"] not in a.operations.split(","):
            continue
        cells = []
        for t in types:
            v = r.get(t) or r.get("fastfast" if t == "fast" else t) # A walk of 10 keys needs iterators, so some types have none.
            base = r.get(a.against) if a.against else None
            cells.append("–" if not v or (a.against and not base) else f"{float(base) / float(v):.2f}" if base else v)
        print(f"| {r['shape']} | {r['operation']} |", " | ".join(cells), "|")
