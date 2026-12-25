"""Verify the bundled reference evidence without mutating any measurement files."""
import argparse
import csv
import json
from pathlib import Path
import tempfile
import shutil
import sys
import hashlib

from aggregate import aggregate, require
from figure import render
from measure import write_summary
from data import ROOT


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def same(a, b):
    require(a.read_text(encoding="utf-8") == b.read_text(encoding="utf-8"), f"drift in {a.name}")


def verify(folder):
    expected = read(folder / "zopfli_before_fix.json")
    manifest = hashlib.sha256((ROOT / "datasets.json").read_bytes()).hexdigest()
    first = None
    with tempfile.TemporaryDirectory() as working:
        tmp = Path(working)
        for i, (session, cpu) in enumerate([("vcache-a", 4), ("standard-a", 20),
                                            ("standard-b", 20), ("vcache-b", 4)]):
            src = folder / session
            dst = tmp / session
            dst.mkdir()
            for f in ("raw.csv", "environment.json"):
                shutil.copyfile(src/f, dst/f)
            meta = read(src / "environment.json")
            require((meta["pin"], meta["seed"]) == (cpu, 72461+i), "affinity or seed")
            require(meta["manifest_sha256"] == manifest, "wrong data manifest")
            require(meta["measured_calls"] == 3186 and meta["warmups"] == 2, "protocol drift")
            require(meta["builds"]["pgo"]["V_PGO"] == "use", "missing PGO")
            prof = read(src / "profiles.json")
            frozen = {k: v["patterns"] for k, v in prof["sparse_train"].items()}
            if first is not None:
                require(first == frozen, "inconsistent fitted permutations")
            first = frozen
            require(prof["sparse_eval"]["renumbered"]["predictions"]["offline"]["hits"] == 0,
                    "renumbering no longer adversarial")
            require(all(x["source"] == 0 for x in prof["graph_train"].values()), "training sources")
            require(all(0 not in x["sources"] for x in prof["graph_eval"].values()), "source leakage")
            require(prof["zopfli_train"]["pooled"]["selected"] == 4, "capacity selection")
            for case, digest in expected.items():
                z = prof["zopfli_eval"][case]
                require(z["sha256"] == digest, f"stream mismatch {case}")
                require(all(s["sha256"] == digest for s in z["memory"].values()), "memory probe mismatch")
            with (src / "raw.csv").open() as f:
                write_summary(dst / "summary.csv", csv.DictReader(f))
            same(src / "summary.csv", dst / "summary.csv")
        train = read(folder / "training/environment.json")
        require(train["train_only"] and train["measured_calls"] == 0, "training contamination")
        aggregate(tmp)
        render(tmp)
        for f in ("combined.csv", "baselines.svg"):
            same(folder/f, tmp/f)
    print("All recorded session summaries, paired results, figure and Zopfli hashes agree.")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder", type=Path)
    verify(ap.parse_args().folder)
