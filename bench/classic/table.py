#!/usr/bin/env python3
"""Summarise run.py output: table.py runs.csv [--csv summary.csv]

Speed relative to std is the median over rounds of std time / library time, with a 95% bootstrap
interval. A program counts as faster or slower when the whole interval is more than 2% from 1.
"""
import argparse, collections, csv, random, statistics as st

NAMES = {"1": "eastl", "2": "vibes", "3": "fast", "4": "fastfast", "5": "sort_only", "6": "fast_pushed"}
p = argparse.ArgumentParser(); p.add_argument("runs"); p.add_argument("--csv"); a = p.parse_args()
rng = random.Random(1979)
t = collections.defaultdict(dict)
for r in csv.DictReader(open(a.runs)): t[r["program"], r["size"], r["compiler"], r["library"]][r["round"]] = float(r["seconds"])
rows = []
for (name, size, c, lib), runs in sorted(t.items()):
    base = t[name, size, c, "0"]
    q = [base[k] / v for k, v in runs.items()]
    boot = sorted(st.median(rng.choices(q, k=len(q))) for _ in range(2000))
    rows.append((name, size, c, NAMES.get(lib, "std"), 1e3 * st.median(runs.values()), st.median(q), boot[50], boot[-51]))
if a.csv:
    with open(a.csv, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n"); w.writerow(("program", "size", "compiler", "library", "ms", "speed_vs_std", "low", "high"))
        w.writerows((*r[:4], f"{r[4]:.4g}", *(f"{x:.3f}" for x in r[5:])) for r in rows)
v = {r[:4]: r for r in rows}
libs = [n for n in NAMES.values() if any(r[3] == n for r in rows)]
sizes = sorted({r[1] for r in rows}, key=lambda s: s != "large")
print("Each cell is GCC / Clang.\n")
print("| Program |", " | ".join(f"std ms, {s} | " + " | ".join(libs) for s in sizes), "|")
print("| --- |", " | ".join("---:" for _ in sizes for _ in ("std", *libs)), "|")
for name in sorted({r[0] for r in rows}):
    cells = []
    for s in sizes:
        cells.append(" / ".join(f"{v[name, s, c, 'std'][4]:.3g}" for c in ("g++", "clang++")))
        cells += [" / ".join(f"{v[name, s, c, l][5]:.2f}" for c in ("g++", "clang++")) if (name, s, "g++", l) in v else "" for l in libs]
    print(f"| {name} |", " | ".join(cells), "|")
print()
for l in libs:
    for c in ("g++", "clang++"):
        q = [r for r in rows if r[3] == l and r[2] == c]
        print(f"{l:10} {c:8} {len(q):3} cases: geomean {st.geometric_mean(r[5] for r in q):.3f}, faster {sum(r[6] > 1.02 for r in q)}, slower {sum(r[7] < .98 for r in q)}; slowest", ", ".join(f"{r[0]} {r[1]} {r[5]:.2f}" for r in sorted(q, key=lambda r: r[5])[:4]))
