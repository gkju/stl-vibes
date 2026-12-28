"""Turn a benchmark summary CSV into Markdown tables by compiler and CPU."""

import argparse
import csv
from pathlib import Path


def column(row):
    compiler = row["compiler"].split()[0]
    if compiler == "GNU":
        compiler = "GCC"
    if row["system"] == "Windows":
        if compiler == "Clang":
            compiler = "clang-cl"
        return f"{compiler} {int(row['l3_kib']) // 1024} MiB (CPU {row['cpu']})"
    return f"{compiler} {row['system']} (CPU {row['cpu']})"


def cell(row):
    if row["operation"] == "find_first":
        value = f"{float(row['vibes_ns']):.2f} ns"
    else:
        value = f"{float(row['vibes_GB_s']):.1f}"
    return f"{value} · {float(row['speedup']):.2f}×"


def tables(rows, dtype, sizes):
    print("# Algorithm throughput and speedup")
    print("""
Each cell gives **vibes GB/s · speedup** over the faster of the standard
library and the plain loop on the same CPU. Operations without a loop use
the standard library alone. A speedup below 1 means the baseline finished
sooner. The first-hit search shows nanoseconds per call instead of GB/s.

Logical throughput counts one element per position for paired scans and
both input lengths for merge and sorted set operations. It counts the searched
prefix for early exits and both passes of `replace_pair`. Filtered output
and internal rereads add no extra credit.
The Windows column sizes identify the CCD's L3 cache. WSL2 exposes guest CPUs.""")
    for n in sizes:
        cases = {}
        columns = {}
        for row in rows:
            if row["type"] != dtype or int(row["n"]) != n:
                continue
            name = column(row)
            columns[name] = None
            group = cases.setdefault(row["operation"], {})
            if name in group:
                raise ValueError(f"Duplicate measurement for {name}, {row['operation']}, {n}")
            group[name] = cell(row)
        if not cases:
            raise ValueError(f"No {dtype} measurements for {n} elements")
        print(f"\n## {n:,} {dtype} elements\n")
        print("| Case | " + " | ".join(columns) + " |")
        print("| --- |" + " ---: |" * len(columns))
        for op, group in cases.items():
            print(f"| `{op}` | " + " | ".join(group.get(c, "—") for c in columns) + " |")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--type", default="u32")
    parser.add_argument("--n", type=int, nargs="+", default=[1048576, 4096])
    args = parser.parse_args()
    with args.csv.open(newline="") as stream:
        tables(list(csv.DictReader(stream)), args.type, args.n)
