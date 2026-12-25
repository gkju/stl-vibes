"""Audit randomized pairing and recompute cross-session medians by CPU."""
import argparse
import csv
from collections import defaultdict
import json
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from measure import metrics

EXTRA = {
    "sort": {"source": ["wheel", "avx512", "offline", "online", "insert", "gated", "stencil", "source_pgo"],
             "source_pgo": ["avx512_pgo", "offline_pgo", "gated_pgo"],
             "offline": ["avx512"], "stencil": ["avx512"], "avx512": ["avx512_pgo"]},
    "sssp": {"max": ["profile", "edge99", "adaptive"], "edge99": ["profile", "adaptive"],
             "fixed64": ["profile"], "fixed4096": ["profile"], "radix": ["profile"],
             "profile": ["profile_pgo"], "max_pgo": ["profile_pgo"],
             "heap_pgo": ["profile_pgo", "max_pgo", "radix_pgo"]},
}
EXTRA["multiply_sort"] = EXTRA["sort"]


def require(cond, message):
    if not cond:
        raise ValueError(message)


def audit(folder):
    meta = json.loads((folder / "environment.json").read_text())
    with (folder / "raw.csv").open() as f:
        rows = list(csv.DictReader(f))
    require(len(rows) == meta["measured_calls"], f"truncated run {folder}")
    groups = defaultdict(lambda: defaultdict(list))
    for r in rows:
        require(int(r["ns"]) > 0, "nonpositive time")
        groups[r["suite"], r["case"], r["phase"]][int(r["round"])].append(r)
    signatures = set()
    for key, blocks in groups.items():
        require(set(blocks) == set(range(meta["rounds"])), f"missing block in {key}")
        methods = {r["method"] for r in blocks[0]}
        for i, block in blocks.items():
            require({r["method"] for r in block} == methods and len(block) == len(methods), str(key))
            require({int(r["order"]) for r in block} == set(range(len(block))), str(key))
            require(len({r["input"] for r in block}) == 1, f"unpaired inputs in {key}")
            require(len({r["baseline"] for r in block}) == 1 and block[0]["baseline"] in methods, str(key))
            signatures.add((*key, i, block[0]["input"], tuple(sorted(methods))))
    return meta, rows, signatures


def aggregate(root):
    cpus = defaultdict(list)
    fingerprint = None
    seeds = set()
    for folder in sorted(root.iterdir()):
        if not (folder / "raw.csv").exists():
            continue
        meta, rows, sig = audit(folder)
        if meta["train_only"]:
            continue
        key = (sig, meta["binaries"], meta["cpu"], meta["synthetic"], meta["manifest_sha256"],
               meta["scipy"], meta["numpy"], meta["warmups"])
        if fingerprint is not None:
            require(fingerprint == key, "runs are not comparable")
        fingerprint = key
        require(meta["seed"] not in seeds, "duplicate randomization seed")
        seeds.add(meta["seed"])
        cpu = meta["pin"]
        offset = len(cpus[cpu]) and max(int(r["round"]) for r in cpus[cpu]) + 1
        for row in rows:
            row["round"] = int(row["round"]) + offset
        cpus[cpu].extend(rows)

    result = []
    for cpu, records in cpus.items():
        result.extend(dict(cpu=cpu, **x) for x in metrics(records))
        for base in sorted({b for phase in EXTRA.values() for b in phase}):
            for x in metrics(records, base):
                if x["method"] in EXTRA.get(x["phase"], {}).get(base, ()):
                    result.append(dict(cpu=cpu, **x))
    require(len(result) > 0, "no completed runs")
    result.sort(key=lambda x: tuple(x[k] for k in ("cpu", "suite", "case", "phase", "baseline", "method")))
    with (root / "combined.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=result[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(result)
    print(f"Audited {sum(map(len, cpus.values())):,} calls across {len(seeds)} sessions")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="directory containing individual run folders")
    aggregate(parser.parse_args().root)
