#!/usr/bin/env python3
"""Time several versions of set and map against std for many kinds of keys.

Each version is a commit, of which only include/ is used. Prints for each kind of key how
long everything takes against std, how many cases are clearly slower than std, and which.
A case is one operation at one size. It is clearly slower if it takes over 10% longer on
average and over 5% longer in both code layouts.
"""
import argparse
import collections
import concurrent.futures
import contextlib
import csv
import fcntl
import math
import os
import random
import statistics
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from run import Watched, timed  # noqa: E402

KEYS = {0: "int", 1: "u64", 2: "short strings", 3: "long strings", 4: "strings, same start", 5: "struct of 2 ints", 6: "pointers, own order",
        7: "file paths", 8: "C++ symbols", 10: "indices, global table", 11: "string_view, own order", 12: "pair of ints", 13: "struct with pointer",
        14: "paths in 8 folders", 15: "same start, 1 in 200 not", 16: "500 characters shared", 17: "dates as text", 18: "digits with zeros",
        21: "long, own order", 22: "struct of 2 longs", 23: "indices, own table"}
MAPS = [0, 2, 4, 5, 7, 11, 23]
LAYOUTS = {"A": [], "B": ["-falign-functions=64", "-falign-loops=32"]}
GROUPS = {"0-1": lambda n: n < 2, "2-32": lambda n: 2 <= n <= 32, "100+": lambda n: n >= 100}


@contextlib.contextmanager
def lock(path):
    if not path:
        yield
        return
    with open(path, "a") as f:
        fcntl.flock(f, fcntl.LOCK_EX)
        yield


def texts(out):
    """Real texts of this machine: names of files, and symbols of its libraries."""
    paths, symbols, libraries = [], set(), []
    for folder, _, files in os.walk("/usr"):
        paths += [os.path.join(folder, f) for f in files]
        libraries += [os.path.join(folder, f) for f in files if ".so" in f]
    for l in sorted(libraries, key=lambda l: os.path.getsize(l) if os.path.exists(l) else 0)[-60:]:
        r = subprocess.run(["nm", "-D", "--defined-only", "--format=just-symbols", l], capture_output=True, text=True, errors="ignore")
        symbols.update(s.split("@")[0] for s in r.stdout.split() if s.startswith("_Z"))
    r = random.Random(1)
    for name, lines in ("paths", paths), ("symbols", symbols):
        lines = sorted(l for l in lines if l.isprintable())
        r.shuffle(lines)
        if len(lines) < 1000:
            sys.exit(f"only {len(lines)} {name} found")
        with open(f"{out}/{name}.txt", "w") as f:
            f.write("\n".join(lines[:100000]) + "\n")


def mean(v):
    return math.exp(sum(math.log(max(x, 0.01)) for x in v) / len(v))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("versions", nargs="+", metavar="name=commit")
    p.add_argument("--out", required=True, help="folder for programs and results")
    p.add_argument("--compilers", default="g++,clang++")
    p.add_argument("--keys", default=",".join(map(str, KEYS)))
    p.add_argument("--cpu", type=int, default=22)
    p.add_argument("--seeds", type=int, default=2)
    p.add_argument("--rounds", type=int, default=3)
    p.add_argument("--jobs", type=int, default=3, help="compilers at once")
    p.add_argument("--quiet", type=float, default=2.0, help="other CPUs allowed to be busy")
    p.add_argument("--build-lock", help="file to lock while compiling")
    p.add_argument("--bench-lock", help="file to lock while timing")
    a = p.parse_args()
    versions = [v.split("=", 1) for v in a.versions]
    compilers = a.compilers.split(",")
    os.makedirs(a.out, exist_ok=True)
    texts(a.out)
    for name, commit in versions:
        os.makedirs(f"{a.out}/{name}", exist_ok=True)
        with subprocess.Popen(["git", "-C", f"{HERE}/../..", "archive", commit, "include"], stdout=subprocess.PIPE) as git:
            subprocess.run(["tar", "x", "-C", f"{a.out}/{name}"], stdin=git.stdout, check=True)
        if git.returncode:
            sys.exit(f"no commit {commit}")
    cases = [(c, k, m) for c in compilers for k in map(int, a.keys.split(",")) for m in ([0, 1] if k in MAPS else [0])]
    program = lambda c, k, m, l, v: f"{a.out}/{os.path.basename(c)}-{k}-{m}-{l}-{v}"  # noqa: E731

    def build(job):
        c, k, m, l, v = job
        subprocess.run(["nice", "-n", "19", c, "-std=c++20", "-O3", "-march=native", "-w", *LAYOUTS[l], f"-DKIND={k}", f"-DMAP={m}",
                        f"-I{a.out}/{v}/include", f"{HERE}/against_std.cpp", "-o", program(*job)], check=True)

    jobs = [(*case, l, v) for case in cases for l in LAYOUTS for v, _ in versions]
    with lock(a.build_lock), concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        subprocess.run(["nice", "-n", "19", compilers[0], "-O2", f"{HERE}/probe.cpp", "-o", f"{a.out}/probe"], check=True)
        list(pool.map(build, jobs))
    print(f"{len(jobs)} programs built", flush=True)

    times = collections.defaultdict(lambda: collections.defaultdict(list))
    with lock(a.bench_lock), open(f"{a.out}/log.txt", "w") as log, open(f"{a.out}/times.csv", "w", newline="") as f:
        rows = csv.writer(f, lineterminator="\n")
        rows.writerow(["compiler", "keys", "container", "layout", "version", "seed", "size", "operation", "std", "std_again", "ours"])
        watched = Watched(f"{a.out}/machine.csv", f"{a.out}/probe")
        for seed in range(1, a.seeds + 1):
            for i, job in enumerate(jobs):
                c, k, m, l, v = job
                text = f"{a.out}/{'symbols' if k == 8 else 'paths'}.txt"
                for _, box, n, op, x, y, ours in timed(["taskset", "-c", str(a.cpu), program(*job), str(a.rounds), str(seed), text], a.quiet, log, watched):
                    rows.writerow([os.path.basename(c), KEYS[k], box, l, v, seed, n, op, x, y, ours])
                    times[c, k, m, v][op, int(n)].append((l, float(ours) / max(math.sqrt(float(x) * float(y)), 0.05)))
                f.flush()
                if (i + 1) % 20 == 0:
                    print(f"seed {seed}: {i + 1} of {len(jobs)}", flush=True)

    def by_layout(v):
        return [statistics.median(x for l, x in v if l == layout) for layout in LAYOUTS]

    with open(f"{a.out}/summary.txt", "w") as f:
        def say(line=""):
            print(line)
            print(line, file=f)
        say("Time against std (1.00 is the same), and how many cases are clearly slower than std")
        say(f"{'':50}" + "".join(f"{g + ' elements':>25}" for g in GROUPS))
        total = collections.defaultdict(lambda: [0, 0])
        slow = {}
        for c, k, m in cases:
            for v, _ in versions:
                R = {key: by_layout(x) for key, x in times[c, k, m, v].items()}
                slow[c, k, m, v] = {key: mean(x) for key, x in R.items() if mean(x) > 1.1 and min(x) > 1.05}
                line = f"{os.path.basename(c)[:9]:10}{KEYS[k][:25]:26}{'map' if m else 'set'} {v:10}"
                for g, inside in GROUPS.items():
                    x = [mean(r) for key, r in R.items() if inside(key[1])]
                    s = sum(inside(key[1]) for key in slow[c, k, m, v])
                    total[c, v][0] += s
                    total[c, v][1] += len(x)
                    line += f"{mean(x):12.2f}{f'{s} of {len(x)}':>13}"
                say(line)
        say()
        for (c, v), (s, n) in total.items():
            say(f"{os.path.basename(c)} {v}: {s} of {n} cases clearly slower than std")
        say("\nClearly slower than std (operation, size, time against std), and in brackets the first version")
        for c, k, m in cases:
            first = times[c, k, m, versions[0][0]]
            for v, _ in versions:
                say(f"{os.path.basename(c)} {KEYS[k]} {'map' if m else 'set'} {v}: " + ", ".join(
                    f"{op} {n} {x:.2f} ({mean(by_layout(first[op, n])):.2f})" for (op, n), x in sorted(slow[c, k, m, v].items(), key=lambda e: -e[1])))
    print(f"\nEverything is in {a.out}")


main()
