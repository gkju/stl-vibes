#!/usr/bin/env python3
"""compare.py WORK CPU ROUNDS OUT.csv: std against ours for every input. A simple timer for any Linux PC.

In every round the two builds run back to back in random order, pinned to one core. Prints the median over the rounds of std's time
divided by ours, with the lowest and highest round, then the average: the geometric mean over a project's inputs, then over the projects.
ONLY="draco bedtools" times just these. It does not check that the PC is quiet: close everything else, plug a laptop in, and pick a performance core (lscpu -e shows the clocks).
"""
import collections, csv, math, os, random, statistics, subprocess, sys, tempfile, time
from workloads import REPEATS, workloads
W, cpu, rounds, out = os.path.abspath(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
os.sched_setaffinity(0, {cpu}); rng = random.Random(1979); seconds = collections.defaultdict(dict); rows = []
PROJECTS = os.environ.get("ONLY", "symengine geos openfst draco assimp bedtools gmsh highs cppcheck clipper2 applybpe learnbpe").split(); LONG = {"cppcheck", "clipper2", "applybpe", "learnbpe"} # over ten seconds a run
ratios = lambda t: [t["std", r] / t["ours", r] for v, r in t if v == "std"]
with tempfile.TemporaryDirectory(dir="/dev/shm") as T:
    jobs = workloads(W, T)
    for group in PROJECTS:
        for item, command in jobs[group].items():
            command, folder = command if isinstance(command, tuple) else (command, W + "/src/cppcheck"); n = REPEATS.get(group, {}).get(item, 1); names = {}
            for r in range(min(rounds, 3) if group in LONG else rounds):
                for v in rng.sample(("0nc", "6nc") if group == "gmsh" else ("0", "2"), 2):
                    base = f"{W}/build/v{v}-g++/"; env = dict(os.environ, LD_LIBRARY_PATH=f"{base}openfst/src/lib/.libs:{base}openfst/src/script/.libs"); name = "std" if v[0] == "0" else "ours"; start = time.perf_counter()
                    for _ in range(n): text = subprocess.run((base + command).split(" "), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env, cwd=folder, check=True).stdout
                    t = {item: (time.perf_counter() - start) / n}
                    if "--benchmark_format" in command: t = {f"{item} {f[0].strip(chr(34))}": float(f[2]) / 1e9 for f in (l.split(",") for l in text.decode().splitlines()) if len(f) > 4 and f[4].strip() == "ns"}
                    for i, s in t.items(): seconds[group, i][name, r] = s; names[i] = 1; rows.append((group, i, name, r, s))
            for i in names: q = ratios(seconds[group, i]); print(f"{group:10} {i:75} {statistics.median(q):.3f}  ({min(q):.3f} to {max(q):.3f}, {len(q)} rounds)", flush=True)
with open(out, "w", newline="") as f: csv.writer(f, lineterminator="\n").writerows([("project", "input", "version", "round", "seconds"), *rows])
projects = collections.defaultdict(list)
for (g, i), t in seconds.items(): projects["fastbpe" if g.endswith("bpe") else g].append(statistics.median(ratios(t)))
mean = lambda x: math.exp(sum(map(math.log, x)) / len(x)); p = {g: mean(x) for g, x in projects.items()}
print("\n" + "\n".join(f"{g:10} {x:.3f}" for g, x in sorted(p.items(), key=lambda x: -x[1])) + f"\naverage of {len(p)} projects {mean(list(p.values())):.3f}, median {statistics.median(p.values()):.3f}")
