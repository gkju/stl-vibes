"""Summarise the per-round CSV from run.py. Speeds are paired before taking medians."""
from collections import defaultdict
import csv
from pathlib import Path
from statistics import median
import sys

writer = csv.writer(sys.stdout, lineterminator="\n")
writer.writerow(["file", "cpu", "case", "bits", "size", "hit", "rounds", "retries", "other_cpus",
                 "old_ns", "new_ns", "speedup", "ratio_mad_pct", "batch_ns", "batch_vs_new", "std_ns", "vs_std"])
for name in sys.argv[1:]:
    groups = defaultdict(list)
    with open(name, newline="") as src:
        for row in csv.DictReader(src):
            groups[tuple(row[k] for k in ("cpu", "case", "bits", "size", "hit"))].append(row)
    for key, rows in groups.items():
        def column(k):
            return [float(r[k]) for r in rows]

        old, new, batch, std = map(column, ["original_ns", "candidate_ns", "batch_ns", "std_ns"])
        ratios = [a / b for a, b in zip(old, new)]
        ratio = median(ratios)
        mad = median(abs(x - ratio) for x in ratios) * 100 / ratio
        metrics = [median(old), median(new), ratio, mad]
        if batch[0]:
            metrics.extend([median(batch), median(b / c for b, c in zip(new, batch))])
        else:
            metrics.extend([None, None])
        if std[0]:
            metrics.extend([median(std), median(s / b for s, b in zip(std, new))])
        else:
            metrics.extend([None, None])
        writer.writerow([Path(name).stem, *key, len(rows), int(rows[0]["attempt"]) - 1, rows[0]["busy"],
                         *("" if x is None else round(x, 3) for x in metrics)])
