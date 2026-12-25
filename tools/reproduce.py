"""Build, test and benchmark with CMake, Ninja, Python and a C++20 compiler."""
import argparse
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def run(*cmd):
    print("+", *cmd, flush=True)
    subprocess.run(list(map(str, cmd)), cwd=ROOT, check=True)


def build(directory, mode="off", extra=()):
    run("cmake", "-S", ".", "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        f"-DPython3_EXECUTABLE={sys.executable}", f"-DV_PGO={mode}", *extra)
    targets = ("--target", "kernels") if mode != "off" else ()
    run("cmake", "--build", directory, "--parallel", 8, *targets)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--full", action="store_true", help="use locked datasets and verify all mirrors")
    parser.add_argument("--fetch", action="store_true", help="download missing data for --full")
    parser.add_argument("--pgo", action="store_true", help="add GCC profile-generate and profile-use")
    parser.add_argument("--cpu", type=int)
    parser.add_argument("--pair", nargs=2, type=int, metavar=("CPU_A", "CPU_B"),
                        help="run A B B A with independent order seeds")
    parser.add_argument("--rounds", type=int)
    parser.add_argument("--warmups", type=int)
    parser.add_argument("--cache", type=Path, default=ROOT / "cache")
    parser.add_argument("--out", type=Path, default=ROOT / "runs" / time.strftime("%Y%m%d-%H%M%S"))
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--scalar", action="store_true")
    args = parser.parse_args()
    if args.cpu is not None and args.pair:
        parser.error("choose --cpu or --pair")
    if args.fetch and not args.full:
        parser.error("use --fetch with --full")
    if args.pair and args.pair[0] == args.pair[1]:
        parser.error("give two distinct logical CPUs")
    b = args.build.resolve()
    out = args.out.resolve()
    cache = args.cache.resolve()
    if out.exists() and any(out.iterdir()):
        parser.error("select an empty output directory")
    extra = ["-DV_NO_SIMD=" + ("ON" if args.scalar else "OFF"), "-DV_TRAP=OFF", "-DV_SANITIZE=OFF"]
    py = sys.executable
    build(b, extra=extra)
    run("ctest", "--test-dir", b, "--output-on-failure")
    run(py, "tests/differential.py", "--build", b)
    if args.full:
        run(py, "lab/data.py", "--cache", cache, *(["--fetch"] if args.fetch else []))
    data = ["--cache", cache] if args.full else ["--synthetic"]
    flags = []
    if args.pgo:
        # A fresh directory prevents cumulative counts from previous sessions.
        # Both GCC passes must use the exact same object paths.
        pg = b.parent / (b.name + "-pgo-" + str(time.time_ns()))
        build(pg, "generate", extra)
        cpu = args.pair[0] if args.pair else args.cpu
        affinity = ["--cpu", cpu] if cpu is not None else []
        run(py, "lab/run.py", "--train-only", "--build", pg, *data, *affinity, "--out", out / "training")
        if not list(pg.rglob("*.gcda")):
            raise RuntimeError("no GCC profile records were produced")
        build(pg, "use", extra)
        run(py, "tests/differential.py", "--kernels-only", "--build", pg)
        flags += ["--pgo-build", pg]
    rounds = args.rounds if args.rounds is not None else (9 if args.full else 2)
    warmups = args.warmups if args.warmups is not None else (2 if args.full else 1)
    order = args.pair + args.pair[::-1] if args.pair else [args.cpu]
    for i, cpu in enumerate(order):
        affinity = ["--cpu", cpu] if cpu is not None else []
        run(py, "lab/run.py", "--build", b, *data, *flags, *affinity, "--rounds", rounds,
            "--warmups", warmups, "--seed", 72461+i, "--out", out / f"session-{i+1}")
    run(py, "tools/aggregate.py", out)


if __name__ == "__main__":
    main()
