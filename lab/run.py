"""Entry point. Run one isolated process per affinity and build configuration."""
import argparse
import os
from pathlib import Path
import time

for var in ("OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS", "OMP_NUM_THREADS", "BLIS_NUM_THREADS"):
    os.environ[var] = "1"

from machine import pin
from data import ROOT
from measure import Lab
from native import Kernels
import graph_case
import sparse_case


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--pgo-build", type=Path)
    parser.add_argument("--cache", type=Path, default=ROOT / "cache")
    parser.add_argument("--out", type=Path, default=ROOT / "runs" / time.strftime("%Y%m%d-%H%M%S"))
    parser.add_argument("--suite", choices=["all", "kernels", "sparse", "graph", "compression"], default="all")
    parser.add_argument("--seed", type=int, default=72461)
    parser.add_argument("--cpu", type=int)
    parser.add_argument("--rounds", type=int, default=9)
    parser.add_argument("--warmups", type=int, default=2)
    parser.add_argument("--train-only", action="store_true", help="compiler instrumentation run")
    parser.add_argument("--synthetic", action="store_true", help="offline smoke inputs, no downloaded files")
    args = parser.parse_args()
    if args.rounds < 1 or args.warmups < 0:
        parser.error("need at least one round and nonnegative warmups")
    if args.cpu is not None and pin(args.cpu) != args.cpu:
        raise RuntimeError("affinity unsuccessful")
    lab = Lab(args)
    if args.suite != "compression":
        native = Kernels(args.build)
        pgo = Kernels(args.pgo_build) if args.pgo_build else None
        lab.meta["avx512"] = native.vector
        if pgo and pgo.lib._handle == native.lib._handle:
            raise RuntimeError("PGO and baseline resolve to the same binary")
        if args.suite in ("all", "kernels", "sparse"):
            sparse_case.run(lab, native, pgo)
        if args.suite in ("all", "kernels", "graph"):
            graph_case.run(lab, native, pgo)
    if args.suite in ("all", "compression") and not args.train_only:
        import compression_case
        compression_case.run(lab)
    lab.finish()
    print("Completed", lab.meta["measured_calls"], "timed calls", flush=True)


if __name__ == "__main__":
    main()
