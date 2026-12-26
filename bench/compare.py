"""Report logical throughput and speedup over the fastest baseline per compiler and input."""

import argparse
import csv
import json
import math
import sys
from pathlib import Path
from statistics import median

# Keep filters from accidentally dropping a competing baseline.
STD_ONLY = {
    "append_growing", "append_reserved", "copy", "fill",
    "inner_product", "iota", "replace_pair", "transform_plus",
}
ITEM_BYTES = {"u8": 1, "u16": 2, "u32": 4, "u64": 8}


def mad_pct(samples, center):
    """Median absolute deviation relative to the median."""
    return 100 * median(abs(x - center) for x in samples) / center


def work_bytes(row, dtype, ns):
    """Recover bytes per call from the harness's wall-time rate counter."""
    if "bytes_per_second" in row:
        rate = row["bytes_per_second"]
    elif "items_per_second" in row:
        # SetItemsProcessed already accounts for early exits and two-pass replace.
        rate = row["items_per_second"] * ITEM_BYTES[dtype]
    else:
        raise ValueError(f"{row['run_name']}: missing throughput counter")
    count = rate * ns / 1e9
    if not math.isfinite(count) or round(count) < 1 or abs(count - round(count)) > 1e-5:
        raise ValueError(f"{row['run_name']}: invalid bytes per call")
    return round(count)


def read_run(path):
    run = json.loads(path.read_text())
    context = run["context"]
    if context.get("arch") not in {"native", "AVX512"} or context.get("fast_math") != "enabled":
        raise ValueError(f"{path}: expected a native or AVX512 fast-math benchmark build")
    placement = ("system", "numa_node", "l3_kib", "cpu", "compiler", "alignment")
    if not all(name in context for name in placement):
        raise ValueError(f"{path}: missing placement, alignment or compiler data, use bench/run.py")
    samples = {}
    for row in run["benchmarks"]:
        if row.get("error_occurred"):
            raise ValueError(f"{row['name']}: {row['error_message']}")
        if row["run_type"] != "iteration":
            continue
        op, dtype, lib, length, clock = row["run_name"].split("/")
        if clock != "real_time":
            raise ValueError(f"Expected wall-clock measurements for {row['run_name']}")
        ns = row["real_time"] * {"ns": 1, "us": 1e3, "ms": 1e6, "s": 1e9}[row["time_unit"]]
        if not math.isfinite(ns) or ns <= 0:
            raise ValueError(f"Invalid wall time for {row['run_name']}")
        # Include the amount of work in the key so every baseline must match it.
        key = (op, dtype, int(length), work_bytes(row, dtype, ns))
        samples.setdefault(key, {}).setdefault(lib, []).append(ns)
    if not samples:
        raise ValueError("No iteration timings. Keep raw repetitions in the JSON file.")
    for key, times in samples.items():
        alignment = "64B"
        if key[0].endswith("_offset"):
            alignment = "64B+1element"
        elif key[0].startswith("append_"):
            alignment = "allocator"
        if context["alignment"] != alignment:
            raise ValueError(f"{path}: unexpected alignment for {key}")
        expected = {"std", "vibes"} if key[0] in STD_ONLY else {"std", "loop", "vibes"}
        if times.keys() != expected or len({len(v) for v in times.values()}) != 1:
            raise ValueError(f"{path}: unpaired measurements for {key}, expected {sorted(expected)}")
    return tuple(context[name] for name in placement), samples


def compare(paths):
    runs = {}
    for path in paths:
        config, samples = read_run(path)
        if config in runs:
            raise ValueError(f"Duplicate placement and compiler {config}")
        if runs and samples.keys() != next(iter(runs.values())).keys():
            raise ValueError(f"{path}: cases differ between compilers")
        runs[config] = samples

    for key in sorted(next(iter(runs.values()))):
        op, dtype, n, size = key
        for config, samples in runs.items():
            times = samples[key]
            med = {lib: median(values) for lib, values in times.items()}
            baseline = min((lib for lib in med if lib != "vibes"), key=med.get)
            libs = ("std", "loop", "vibes")
            yield (
                op, dtype, n, *config, len(times["std"]),
                *(f"{med[lib]:.3f}" if lib in med else "" for lib in libs),
                baseline, f"{med[baseline]/med['vibes']:.3f}",
                f"{med['std']/med['vibes']:.3f}",
                f"{med['loop']/med['vibes']:.3f}" if "loop" in med else "",
                *(f"{mad_pct(times[lib], med[lib]):.2f}" if lib in med else "" for lib in libs),
                size, f"{size/med[baseline]:.3f}", f"{size/med['vibes']:.3f}",
            )


def write_summary(paths, output):
    rows = list(compare(paths))
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(["operation", "type", "n", "system", "numa_node", "l3_kib", "cpu",
                     "compiler", "alignment", "repetitions",
                     "std_ns", "loop_ns", "vibes_ns", "baseline", "speedup",
                     "vs_std", "vs_loop", "std_mad_pct", "loop_mad_pct", "vibes_mad_pct",
                     "logical_bytes", "baseline_GB_s", "vibes_GB_s"])
    writer.writerows(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("json", type=Path, nargs="+")
    write_summary(parser.parse_args().json, sys.stdout)
