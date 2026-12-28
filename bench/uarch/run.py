"""Run lookup.cpp on one logical CPU. Writes paired samples in ns per query."""
import argparse
import csv
import os
from pathlib import Path
import statistics
import subprocess
import sys

from guard import guarded

CASES = ["fastset", "set", "fastmap", "map", "fastmap.contains", "map.contains",
         "unordered_set", "unordered_map", "unordered_map.contains"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--cpu", required=True, type=int)
    parser.add_argument("--sizes", nargs="+", type=int, default=[4096, 65536, 1048576])
    parser.add_argument("--bits", nargs="+", type=int, choices=[32, 64], default=[32, 64])
    parser.add_argument("--hits", nargs="+", type=int, default=[50])
    parser.add_argument("--cases", nargs="+", choices=CASES, default=CASES)
    parser.add_argument("--rounds", default=10, type=int)
    parser.add_argument("--max-other", type=float, default=1.5)
    parser.add_argument("--std", action="store_true")
    args = parser.parse_args()
    prefix = [] if os.name == "nt" else ["taskset", "-c", str(args.cpu)]
    if args.rounds < 2 or args.rounds % 2 or min(args.sizes) < 1 or max(args.sizes) >= 2**30:
        parser.error("Use positive sizes below 2^30 and an even number of rounds")
    if min(args.hits) < 0 or max(args.hits) > 100:
        parser.error("Use a hit rate between 0 and 100")
    output = csv.writer(sys.stdout, lineterminator="\n")
    output.writerow(["case", "bits", "size", "hit", "cpu", "attempt", "busy", "round",
                     "original_ns", "candidate_ns", "batch_ns", "std_ns"])
    for n in args.sizes:
        for bits in args.bits:
            for hits in args.hits:
                for name in args.cases:
                    cmd = [*prefix, args.exe.resolve(), name, *map(str, (
                        bits, n, hits, args.rounds, int(args.std), args.cpu))]
                    text, attempt, busy = guarded(cmd, args.cpu, args.max_other,
                                                   stdout=subprocess.PIPE, text=True)
                    rows = list(csv.reader(text.splitlines()))
                    for r, row in enumerate(rows):
                        output.writerow([name, bits, n, hits, args.cpu, attempt, round(busy, 3), r, *row])
                    sys.stdout.flush()
                    ratio = statistics.median(float(a) / float(b) for a, b, *_ in rows)
                    line = f"{name} {bits} {n} {hits}%: {ratio:.3f}x"
                    if float(rows[0][2]):
                        batch = statistics.median(float(b) / float(c) for _, b, c, _ in rows)
                        line += f", batch vs candidate {batch:.3f}x"
                    print(line, file=sys.stderr, flush=True)


if __name__ == "__main__":
    main()
