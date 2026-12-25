"""Shared collection, randomized timing blocks and paired summaries for all cases."""
import csv
import gc
import hashlib
import json
import platform
import random
import re
import sys
import time
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path

import numpy as np
import scipy
from machine import cycle_reader, peak_rss, topology
from data import ROOT


def histogram(values):
    keys, counts = np.unique(values, return_counts=True)
    return {str(k): int(c) for k, c in zip(keys, counts)}


def describe(values):
    values = np.asarray(values)
    keys = ("min", "p50", "p90", "p99", "max")
    quantiles = np.quantile(values, [0, .5, .9, .99, 1], method="higher")
    return dict(count=len(values), **dict(zip(keys, map(int, quantiles))))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, obj):
    path.write_text(json.dumps(obj, indent=2, allow_nan=False, sort_keys=True) + "\n", encoding="utf-8")


def metrics(records, reference=None):
    """Ratios within a randomized block, never ratios of independent best times."""
    groups = defaultdict(lambda: defaultdict(dict))
    for row in records:
        key = (row["suite"], row["case"], row["phase"], reference or row["baseline"])
        groups[key][row["method"]][int(row["round"])] = (int(row["ns"]), int(row["cycles"]))
    for (suite, case, phase, base), methods in groups.items():
        if base not in methods:
            continue
        for method, runs in methods.items():
            ref = methods[base]
            if runs.keys() != ref.keys():
                raise ValueError(f"incomplete pairing for {case} {method}")
            times, cycles = np.array([runs[i] for i in sorted(runs)]).T
            ratios = np.array([ref[i][0] for i in sorted(runs)]) / times
            lo, mid, hi = np.quantile(ratios, [.25, .50, .75])
            yield dict(suite=suite, case=case, phase=phase, method=method, baseline=base,
                       rounds=len(times), median_ms=round(np.median(times)/1e6, 6),
                       mad_ms=round(np.median(np.abs(times-np.median(times)))/1e6, 6),
                       paired_speedup=round(mid, 5), p25=round(lo, 5), p75=round(hi, 5),
                       thread_cycles=int(np.median(cycles)) or "")


def write_summary(path, records, base=None):
    rows = list(metrics(records, base))
    if not rows:
        raise ValueError("no measurements for requested reference")
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


class Lab:
    def __init__(self, args):
        self.args = args
        self.rng = random.Random(args.seed)
        self.cycles = cycle_reader()
        self.rows = []
        self.profiles = {}
        self.start = time.perf_counter()
        self.out = args.out
        self.out.mkdir(parents=True, exist_ok=True)
        if (self.out / "raw.csv").exists():
            raise FileExistsError(f"refusing to mix runs in {self.out}")
        cpu, caches = topology()
        self.meta = dict(utc=datetime.now(timezone.utc).isoformat(), cpu=cpu, l3=caches, pin=args.cpu,
                         platform=platform.platform(), python=sys.version.split()[0], numpy=np.__version__,
                         scipy=scipy.__version__, rounds=args.rounds, warmups=args.warmups, seed=args.seed,
                         train_only=args.train_only, synthetic=args.synthetic, suite=args.suite,
                         manifest_sha256=digest(ROOT / "datasets.json"),
                         cycles="QueryThreadCycleTime" if sys.platform == "win32" else None,
                         binaries={}, builds={})
        for label, folder in (("normal", args.build), ("pgo", args.pgo_build)):
            if folder:
                # Record configuration without usernames or machine-specific paths.
                cfg = folder / "CMakeCache.txt"
                if cfg.is_file():
                    self.meta["builds"][label] = dict(re.findall(
                        r"^(CMAKE_BUILD_TYPE|CMAKE_CXX_FLAGS_RELEASE|CMAKE_C_FLAGS_RELEASE|V_PGO|V_NO_SIMD|V_TRAP|V_SANITIZE):\w+=(.*)$",
                        cfg.read_text(encoding="utf-8"), flags=re.M))
                    for spec in folder.glob("CMakeFiles/*/CMakeCXXCompiler.cmake"):
                        version = re.search(r'set\(CMAKE_CXX_COMPILER_VERSION "([^"]+)"', spec.read_text())
                        if version:
                            self.meta["builds"][label]["compiler_version"] = version[1]
                for f in folder.iterdir():
                    if f.suffix in (".dll", ".so", ".dylib"):
                        self.meta["binaries"][label+"/"+f.name] = dict(bytes=f.stat().st_size, sha256=digest(f))
        self.raw = (self.out / "raw.csv").open("w", newline="")
        self.writer = csv.DictWriter(self.raw, fieldnames=[
            "suite", "case", "phase", "method", "baseline", "round", "order", "ns", "cycles", "input"
        ], lineterminator="\n")
        self.writer.writeheader()

    def profile(self, domain, name, **values):
        self.profiles.setdefault(domain, {})[name] = values
        write_json(self.out / "profiles.json", self.profiles)

    def bench(self, suite, case, phase, methods, baseline, prepare, check, input_id=lambda i: ""):
        """prepare returns a zero-arg callable. All setup and validation are untimed."""
        print(suite, case, phase, flush=True)
        for i in range(-self.args.warmups, self.args.rounds):
            order = list(methods)
            self.rng.shuffle(order)
            for pos, method in enumerate(order):
                job = prepare(method, i)
                gc_state = gc.isenabled()
                gc.disable()
                try:
                    c0 = self.cycles()
                    t0 = time.perf_counter_ns()
                    result = job()
                    ns = time.perf_counter_ns() - t0
                    cycles = self.cycles() - c0
                finally:
                    if gc_state:
                        gc.enable()
                check(result, i)
                del job, result
                if i >= 0:
                    row = dict(suite=suite, case=case, phase=phase, method=method, baseline=baseline,
                               round=i, order=pos, ns=ns, cycles=cycles or 0, input=input_id(i))
                    self.writer.writerow(row)
                    self.rows.append(row)
            self.raw.flush()

    def finish(self):
        self.raw.close()
        if self.rows:
            write_summary(self.out / "summary.csv", self.rows)
        self.meta.update(elapsed_s=round(time.perf_counter()-self.start, 3),
                         peak_process_bytes=peak_rss(), measured_calls=len(self.rows))
        write_json(self.out / "environment.json", self.meta)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("--against", help="e.g. source, offline, fixed64, max, s8")
    a = parser.parse_args()
    with (a.folder / "raw.csv").open() as f:
        write_summary(a.folder / (f"vs_{a.against}.csv" if a.against else "summary.csv"),
                      csv.DictReader(f), a.against)
