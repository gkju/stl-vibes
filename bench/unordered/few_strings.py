#!/usr/bin/env python3
"""Compare maps of strings, mostly with only a few in each, between commits and with std.

    python3 bench/unordered/few_strings.py build before=<commit> after=<commit>
    python3 bench/unordered/few_strings.py time before:unordered,fast after:unordered,fast --cpu 12
    python3 bench/unordered/few_strings.py show few-strings.csv

"build" takes the headers from each commit and few_strings.cpp from here, and
builds it with each compiler and three alignments of the code, because where
the code lies moves such short timings. "time" runs every container in a
process of its own: in a shared one, the memory that one container has freed
slows down the next. std is always timed as well. The CSV has the median of all
passes and alignments, in nanoseconds per call, or per element for walk, copy
and ==. With --own, the strings are inside a type with its own hash and ==, for
which std::hash and std::equal_to can't be recognised. Only "std" and
"unordered" take it. "show" counts the cases that are slower than std and lists the worst.
"""
import argparse
import collections
import concurrent.futures
import csv
import fcntl
import io
import math
import os
import pathlib
import statistics
import subprocess
import tarfile
import time

HERE = pathlib.Path(__file__).resolve().parent
KINDS = ["4-12:0", "16-31:0", "62-62:38", "64-128:0", "140-140:120", "320-320:300", "980-1000:0"]
ORDERS = {"random, 2000 strings": ("2000", "0"), "random, 50 strings": ("50", "0"), "same 100 again, 50 strings": ("50", "100")}
ALIGNMENTS = [16, 32, 64]
LOOKUPS = {"find", "find missing", "contains", "++map[key]", "emplace present", "find after erase", "find missing after erase"}


def build(a):
    out = pathlib.Path(a.dir)
    jobs = []
    for v in a.what:
        name, commit = v.split("=", 1)
        headers = out / name
        headers.mkdir(parents=True, exist_ok=True)
        tar = subprocess.run(["git", "archive", commit, "include"], cwd=HERE.parent.parent, check=True, capture_output=True).stdout
        with tarfile.open(fileobj=io.BytesIO(tar)) as t:
            t.extractall(headers)
        for i, compiler in enumerate(a.compilers.split(",")):
            for n in ALIGNMENTS:
                align = ["-mllvm", f"-align-all-functions={n.bit_length() - 1}"] if "clang" in compiler else [f"-falign-functions={n}"]
                jobs.append([compiler, "-std=c++20", "-O3", "-DNDEBUG", f"-march={a.march}", *align, f"-I{headers / 'include'}",
                             str(HERE / "few_strings.cpp"), "-o", str(out / f"{name}.{i}.{n}")])
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(lambda job: subprocess.run(job, check=True), jobs))
    (out / "compilers").write_text(a.compilers)


def measure(a):
    out = pathlib.Path(a.dir)
    compilers = (out / "compilers").read_text().split(",")
    tables = [(v.split(":")[0], c) for v in a.what for c in v.split(":")[1].split(",")]
    tables.insert(0, (tables[0][0], "std"))
    times = collections.defaultdict(lambda: collections.defaultdict(list))
    start, done, total = time.time(), 0, a.passes * len(ALIGNMENTS)
    for p in range(a.passes):
        for n in ALIGNMENTS:
            with open(a.lock, "a") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                for i, compiler in enumerate(compilers):
                    for order, (strings, repeat) in ORDERS.items():
                        for kind in a.kinds.split(","):
                            for name, container in tables[::-1] if p % 2 else tables:
                                lines = subprocess.run(["taskset", "-c", a.cpu, str(out / f"{name}.{i}.{n}"), a.own * "own-" + container, kind, strings, repeat, str(a.rounds), *a.sizes.split(",")],
                                                       check=True, capture_output=True, text=True).stdout.splitlines()
                                label = "std" if container == "std" else f"{name}:{container}"
                                for line in lines:
                                    characters, size, operation, ns = line.split(",")
                                    if repeat == "0" or operation in LOOKUPS:
                                        times[os.path.basename(compiler), order, characters, int(size), operation][label].append(float(ns))
            done += 1
            print(f"{done} of {total} parts done after {(time.time() - start) / 60:.1f} minutes", flush=True)
            write(a.out, times)
    show(a.out, a.worst)


def write(path, times):
    labels = list(next(iter(times.values())))
    labels.sort(key=lambda x: x != "std")
    with open(path, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(["compiler", "lookups", "characters", "strings", "operation", *labels])
        for key, row in times.items():
            w.writerow([*key, *(f"{statistics.median(row[x]):.2f}" for x in labels)])


def show(path, worst):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    labels = list(rows[0])[6:]
    for order in ORDERS:
        for lookups in (True, False):
            some = [r for r in rows if r["lookups"] == order and (r["operation"] in LOOKUPS) == lookups]
            if not some:
                continue
            print(f"\n{order}: {'lookups' if lookups else 'the rest'}, {len(some)} cases, / std")
            for x in labels:
                q = [float(r[x]) / float(r["std"]) for r in some]
                print(f"  {x:24} mean {math.exp(sum(map(math.log, q)) / len(q)):.2f}, over 10% slower {sum(v > 1.1 for v in q):4}, over 3% slower {sum(v > 1.03 for v in q):4}, worst {max(q):.2f}")
    for x in labels:
        print(f"\n{x}, slowest against std")
        for r in sorted(rows, key=lambda r: -float(r[x]) / float(r["std"]))[:worst]:
            print(f"  {float(r[x]) / float(r['std']):6.2f}  {float(r[x]):8.1f} ns, std {float(r['std']):8.1f}  {r['compiler']}, {r['lookups']}, {r['characters']}, {r['strings']} strings, {r['operation']}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("mode", choices=["build", "time", "show"])
    p.add_argument("what", nargs="+", metavar="name=commit | name:containers | CSV")
    p.add_argument("--dir", default="build-few-strings", help="where the headers and binaries are")
    p.add_argument("--compilers", default="g++,clang++")
    p.add_argument("--march", default="native")
    p.add_argument("--jobs", type=int, default=3)
    p.add_argument("--cpu", default="12")
    p.add_argument("--passes", type=int, default=2)
    p.add_argument("--rounds", type=int, default=11)
    p.add_argument("--kinds", default=",".join(KINDS))
    p.add_argument("--sizes", default="1,2,3,4,5,8,16,24,100")
    p.add_argument("--lock", default="/dev/null", help="a file to lock during each part, so that other benchmarks wait")
    p.add_argument("--own", action="store_true", help="time keys of an own type")
    p.add_argument("--worst", type=int, default=12)
    p.add_argument("--out", default="few-strings.csv")
    a = p.parse_args()
    if a.mode == "show":
        show(a.what[0], a.worst)
    else:
        build(a) if a.mode == "build" else measure(a)


if __name__ == "__main__":
    main()
