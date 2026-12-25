"""Create the paired-ratio forest plot from tools/aggregate.py output. Standard library only."""
import argparse
import csv
from html import escape
import json
from math import log2
from pathlib import Path
import xml.etree.ElementTree as ET

SECTIONS = [
    ("01   SPARSE SORTING", [
        ("Grid 320²", "AVX-512 vs SciPy source", "grid320", "sort", "source", "avx512"),
        ("Grid 320²", "AVX-512 vs stencil", "grid320", "sort", "stencil", "avx512"),
        ("Waveguide", "AVX-512 vs SciPy source", "waveguide", "sort", "source", "avx512"),
        ("Waveguide", "AVX-512 vs stencil", "waveguide", "sort", "stencil", "avx512"),
        ("Nine-point grid", "Online vs SciPy source", "grid9pt", "sort", "source", "online"),
        ("Renumbered", "Online vs SciPy source", "renumbered", "sort", "source", "online"),
    ]),
    ("02   DIJKSTRA", [
        ("Terrain", "Profile vs binary heap", "terrain", "sssp", "heap", "profile"),
        ("Terrain", "Profile vs max weight", "terrain", "sssp", "max", "profile"),
        ("Rare outliers", "Profile vs edge p99", "rare", "sssp", "edge99", "profile"),
        ("Scaled ×256", "Profile vs max weight", "scaled", "sssp", "max", "profile"),
        ("New York", "Profile vs edge p99", "NY", "sssp", "edge99", "profile"),
        ("Colorado", "Profile vs edge p99", "COL", "sssp", "edge99", "profile"),
    ]),
    ("03   ZOPFLI", [
        ("English text", "4 slots vs 8", "text", "encode", "s8", "s4"),
        ("C source", "4 slots vs 8", "C", "encode", "s8", "s4"),
    ]),
]


def render(folder):
    with (folder / "combined.csv").open() as f:
        rows = {(int(r["cpu"]), r["case"], r["phase"], r["baseline"], r["method"]): r
                for r in csv.DictReader(f)}
    cpus = sorted({k[0] for k in rows})
    if len(cpus) != 2:
        raise ValueError("this plot needs the full paired two-CPU AVX-512 suite")
    env = next(folder.glob("*/environment.json"))
    caches = json.loads(env.read_text())["l3"]

    def domain(cpu):
        for d in caches:
            if cpu in d["cpus"]:
                return f"{d['bytes']//1048576} MiB L3"
        return f"CPU {cpu}"

    cpus.sort(key=lambda i: -next((d["bytes"] for d in caches if i in d["cpus"]), 0))
    palette = ["#006a67", "#b45120"]
    s = ['<svg xmlns="http://www.w3.org/2000/svg" width="1160" height="950" viewBox="0 0 1160 950" '
         'role="img" aria-labelledby="title desc">',
         '<title id="title">Speedup depends on the baseline</title>',
         '<desc id="desc">Paired speedups and interquartile ranges for two CPUs. '
         'Values above one favor the first named method.</desc>',
         '<rect width="1160" height="950" fill="#ffffff"/>',
         '<g font-family="Segoe UI, DejaVu Sans, sans-serif">']

    def label(x, y, msg, size=16, fill="#192d3c", w=400, anchor="start"):
        s.append(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" '
                 f'font-weight="{w}" fill="{fill}">{escape(msg)}</text>')

    def line(x1, y1, x2, y2, color, width=1):
        s.append(f'<path d="M{x1:.2f} {y1} L{x2:.2f} {y2}" stroke="{color}" '
                 f'stroke-width="{width}" fill="none" stroke-linecap="round"/>')

    def pos(r):
        return 680 + 113*log2(r)

    def point(x, y, i):
        if i:
            s.append(f'<path d="M{x:.2f} {y-5} l5 5 -5 5 -5 -5 Z" fill="{palette[i]}"/>')
        else:
            s.append(f'<circle cx="{x:.2f}" cy="{y}" r="4.6" fill="{palette[i]}"/>')

    label(32, 48, "Speedup depends on the baseline", 32, w=700)
    label(33, 79, "A ratio above 1× favors the first method. Each line spans the middle 50% of paired observations.",
          17, "#476174")
    label(32, 125, "WORKLOAD", 13, w=700)
    label(192, 125, "COMPARISON", 13, w=700)
    for i, cpu in enumerate(cpus):
        point(946+104*i, 119, i)
        label(957+104*i, 124, domain(cpu), 13, palette[i], 700)
    for ratio in (.25, .5, 1, 2, 4):
        x = pos(ratio)
        label(x, 125, f"{ratio:g}×", 14, w=700, anchor="middle")
        line(x, 139, x, 888, "#8199a7" if ratio == 1 else "#dce5eb", 1.6 if ratio == 1 else 1)
    y = 140
    for title, cases in SECTIONS:
        s.append(f'<rect x="22" y="{y}" width="1116" height="34" fill="#eef3f6"/>')
        label(32, y+23, title, 14, "#385466", 700)
        y += 34
        for desc, comparison, case, phase, base, method in cases:
            label(32, y+28, desc, 16, w=600)
            label(192, y+28, comparison, 15, "#375262")
            for i, cpu in enumerate(cpus):
                record = rows[cpu, case, phase, base, method]
                lo, mid, hi = [float(record[k]) for k in ("p25", "paired_speedup", "p75")]
                if lo < .2 or hi > 4.5:
                    raise ValueError("broaden plot range for this run")
                y0 = y+17+i*12
                line(pos(lo), y0, pos(hi), y0, palette[i], 2.5)
                point(pos(mid), y0, i)
                label(993+105*i, y+29, f"{mid:.2f}×", 17, palette[i], 700, "middle")
            y += 46
            line(30, y, 1130, y, "#e5ebef")
    label(32, 923, "Median of within-round ratios   /   Logarithmic scale   /   L3 capacity identifies the pinned CPU’s cache domain.",
          15, "#476174")
    s.append("</g></svg>")
    output = "\n".join(s) + "\n"
    ET.fromstring(output)
    (folder / "baselines.svg").write_text(output, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    render(parser.parse_args().folder)
