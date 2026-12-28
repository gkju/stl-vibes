"""Draws the plots of this folder from its CSV files and prints its tables. Needs matplotlib."""
import collections, csv, math, os, statistics as st
import matplotlib as mp
mp.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.colors import LinearSegmentedColormap

INK, SEC, GRID = "#191919", "#666666", "#e6e6e6"
mp.rcParams.update({"font.family": "DejaVu Sans", "font.size": 10, "axes.edgecolor": GRID, "axes.labelcolor": SEC, "xtick.color": SEC, "ytick.color": SEC,
                    "text.color": INK, "axes.spines.top": False, "axes.spines.right": False, "axes.grid": True, "grid.color": GRID, "grid.linewidth": .8,
                    "axes.axisbelow": True, "svg.hashsalt": "stl-vibes", "svg.fonttype": "path", "xtick.major.size": 0, "ytick.major.size": 0})


def title(f, text, sub):
    f.text(.012, .97, text, fontsize=13.5, weight="bold", va="top")
    f.text(.012, .97 - .42 / f.get_figheight(), sub, fontsize=9.5, color=SEC, va="top", linespacing=1.4)


def save(f, name):
    f.savefig(f"{name}.svg", metadata={"Date": None})
    if os.environ.get("PNG"):
        f.savefig(os.path.join(os.environ["PNG"], name + ".png"), dpi=200)
    plt.close(f)


def table(ax, rows, columns, value, split=None):
    """Speeds against the tree as coloured cells: blue is faster, red slower, grey the same."""
    colours = LinearSegmentedColormap.from_list("", ["#ec4647", "#efefef", "#257de0"])
    for i, r in enumerate(rows):
        for j, c in enumerate(columns):
            v = value(r, c)
            if v is None:
                ax.text(j, i, "–", ha="center", va="center", color=SEC)
                continue
            shade = max(-1, min(1, math.log2(v) / 2))
            ax.add_patch(plt.Rectangle((j - .48, i - .46), .96, .92, color=colours(.5 + shade / 2 * .85), lw=0))
            ax.text(j, i, f"{v:.2f}×" if v < 10 else f"{v:.0f}×", ha="center", va="center", fontsize=9, color=INK if abs(shade) < .75 else "white")
    if split:
        ax.axhline(split - .5, color=SEC, lw=1)
    ax.set_xlim(-.5, len(columns) - .5); ax.set_ylim(len(rows) - .5, -.5); ax.grid(False); ax.xaxis.tick_top()
    for s in ax.spines.values(): s.set_visible(False)


OURS = {"uniform": "one line", "quantiles": "32 quantiles", "cuts1024": "1,024 quantiles", "lines": "long lines", "cells256": "256 cells", "curve": "growing cells",
        "log256": "256 log cells", "nodes": "nested cells", "pieces": "cells with own lines"}
THEIRS = {"alex": "ALEX", "lipp": "LIPP", "pgm": "PGM-index, dynamic", "pgm_static": "PGM-index, static"}
SHAPES = {"uniform": "uniform", "bell": "bell", "lognormal": "lognormal", "two_bells": "two bells", "clustered": "clustered", "mix10": "10% in\nclusters", "ascending": "ascending", "drifting": "drifting"}

# The mapping by itself.
d = collections.defaultdict(list)
for r in csv.DictReader(open("mapping.csv")):
    d[r["type"], r["key"], r["shape"], r["n"]].append(r)
six = [s for s in SHAPES if s not in ("ascending", "drifting")]
at = lambda t, s, w: st.median(float(r[w]) for r in d[t, "4", s, "65536"])
print("| Approximation | Uniform keys, ns | Bell curve, ns | " + " | ".join(SHAPES[s].replace("\n", " ") for s in six[:-1]) + " | 10% in one cluster |\n|---|--:|--:|" + "--:|" * len(six))
for t, name in OURS.items():
    print(f"| {name} | {at(t, 'uniform', 'chained'):.1f} | {at(t, 'bell', 'chained'):.1f} | " + " | ".join(f"{100 * at(t, s, 'misfits'):.1f}%" for s in six) + " |")
f, ax = plt.subplots(figsize=(8.4, 5)); f.subplots_adjust(left=.09, right=.95, top=.78, bottom=.12)
title(f, "Cells that are found without a search are the better deal", "Time to turn a key into a bucket, and the share of keys that don't fit into the buckets, both as the mean over six shapes\nof 65,536 keys. The best is at the bottom left.")
PUT = {"cells256": (-10, 7, "right"), "curve": (-10, -7, "right"), "log256": (0, 13, "center"), "nodes": (3, -15, "center"), "cuts1024": (0, 13, "center"), "lines": (-11, 2, "right"), "pieces": (11, 5, "left")}
for t, name in OURS.items():
    x, y = st.mean(at(t, s, "chained") for s in six), 100 * st.mean(at(t, s, "misfits") for s in six)
    ax.plot([x], [y], "o", ms=10, color="#00b894" if t == "pieces" else "#257de0", mec="white", mew=1.5, clip_on=False, zorder=3)
    dx, dy, ha = PUT.get(t, (10, 0, "left"))
    ax.annotate(name, (x, y), xytext=(dx, dy), textcoords="offset points", ha=ha, va="center", fontsize=9.5, weight="bold" if t == "pieces" else "normal")
ax.set_xlim(0, 15); ax.set_ylim(0, 45); ax.set_xlabel("ns a key, each waiting for the last one"); ax.set_ylabel("Keys without a place"); ax.yaxis.set_major_formatter(lambda v, _: f"{v:g}%")
save(f, "mapping")

# Whole sets.
sets = {(r["key"], r["n"], r["operation"], r["shape"]): r for r in csv.DictReader(open("sets.csv"))}


def speed(key, n, op):
    def value(t, s):
        r = sets.get((key, n, op, s))
        return min(float(r["vibes"]), float(r["fast"])) / float(r[t]) if r and r.get(t) else None
    return lambda t, s: None if t == "pgm_static" and op == "insert" else value(t, s) # Only a push_back, the work comes later.


rows = [t for t in (*OURS, *THEIRS)]
for op, name, text, sub in (("find_hit", "find", "Cells with their own lines find keys faster than the tree in most shapes", "Finding keys that are there"),
                            ("insert", "insert", "Inserting gains less, because the approximation is made anew as the set grows", "Inserting into an empty set")):
    f, ax = plt.subplots(figsize=(9.4, 6)); f.subplots_adjust(left=.19, right=.99, top=.76, bottom=.02)
    title(f, text, f"{sub}: speed relative to the faster of our two trees, 65,536 keys of 32 bits. Blue is faster.\nAbove the line are our buckets with each approximation, below it published structures.")
    table(ax, rows, list(SHAPES), speed("u32", "65536", op), len(OURS))
    ax.set_yticks(range(len(rows)), [{**OURS, **THEIRS}[t] for t in rows], color=INK); ax.set_xticks(range(len(SHAPES)), SHAPES.values(), color=INK)
    save(f, name)
for key in ("u32", "u64", "f64"):
    for n in ("1024", "65536"):
        for op in ("find_hit", "find_waiting", "insert", "lower_bound", "walk_all", "bytes"):
            v = speed(key, n, op)
            print(f"\n{key} {n} {op}\n| | " + " | ".join(s.replace("\n", " ") for s in SHAPES.values()) + " |\n|---|" + "--:|" * len(SHAPES))
            for t in rows:
                print(f"| {({**OURS, **THEIRS})[t]} | " + " | ".join("–" if (x := v(t, s)) is None else f"{x:.2f}×" for s in SHAPES) + " |")
