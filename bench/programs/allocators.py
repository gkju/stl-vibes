#!/usr/bin/env python3
"""Containers and allocators apart: every program with std and with ours, each with several allocators.

    allocators.py run WORK CPU ROUNDS OUT.csv [--budget SECONDS] [--groups "draco bedtools"] [--versions "std ours"] [--libs FOLDER]
    allocators.py count WORK CPU OUT.csv ...      the same once with perf counters instead of a clock
    run and count take the programs of new-programs.md with --new, where WORK is the folder of new.sh
    allocators.py table OUT.csv [REFERENCE]       medians of the ratios. counts does it for the counters

In every round all versions run once, in random order and one at a time. A run is written down as soon as it is over, so the same
command goes on where it stopped, and --budget lets others have the processor in between. A run is repeated later if other programs
kept more than MOST_BUSY processors busy meanwhile. That looks only at the load, never at the time. "std again" is the same program
as std: how far it is from 1 shows what this PC can tell apart.
"""
import argparse, collections, csv, math, os, pathlib, random, re, statistics, subprocess, sys, tempfile, time
from workloads import REPEATS, new_workloads, workloads

HUGE = {"GLIBC_TUNABLES": "glibc.malloc.hugetlb=1"}
def versions(libs):
    """Name: build, environment."""
    pre = lambda lib: {"LD_PRELOAD": str(lib)}
    je, mi = "/usr/lib/x86_64-linux-gnu/libjemalloc.so.2", next(iter(sorted(pathlib.Path(libs).resolve().glob("**/libmimalloc.so.3"))), None) if libs else None
    v = {"std": ("0", {}), "std again": ("0", {}), "std, pool": ("0p", {}), "std, huge": ("0h", {}), "std, local": ("0l", {}),
         "ours": ("2", {}), "ours, pool": ("2p", {}), "ours, huge": ("2h", {}), "ours, local": ("2l", {})}
    for name, build in ("std", "0"), ("ours", "2"):
        v[name + ", glibc huge pages"] = (build, HUGE)
        if os.path.exists(je): v[name + ", jemalloc"] = (build, pre(je))
        if mi: v[name + ", mimalloc"] = (build, pre(mi))
    return v
MOST_BUSY = 3.0
COLUMNS = ["project", "input", "version", "round", "seconds", "user", "system", "peak_kb", "faults", "busy"]
# The third and the fourth together are the cache lines that the program reads from memory, also by prefetching and before it writes to them.
# For reads and writes of a known size they were right to within 20%, mostly 5%. What is written back to memory, what the kernel does and
# writes past the caches can't be counted in WSL, which doesn't pass on the counters of the memory controller.
COUNTERS = ["cycles:u", "instructions:u", "ls_any_fills_from_sys.mem_io_local:u", "l2_pf_miss_l2_l3:u", "l2_cache_misses_from_dc_misses:u", "l2_dtlb_misses:u"]

def jobs(a, T):
    """Program, input, command, folder, how often in one run, and for programs that run for a given time where they print their rate."""
    W = os.path.abspath(a.work)
    for group, items in (new_workloads if a.new else workloads)(W, T).items():
        if a.groups and group not in a.groups: continue
        for item, x in items.items():
            command, folder, rate = x if a.new else (x, W + "/src/cppcheck", None)
            yield group, item, command, folder, REPEATS.get(group, {}).get(item, 1), rate
def command_of(a, group, build, command, folder, extra):
    W = os.path.abspath(a.work)
    if group == "gmsh": build = {"0": "0nc", "2": "6nc"}[build[0]] + build[1:]
    base = f"{W}/v{build}/{group}/" if a.new else f"{W}/build/v{build}-g++/"
    if not os.path.exists(base + command.split()[0]) or a.new and not os.path.exists(f"{W}/v{build}/{group}.ok"): return None, None, None
    return (base + command).split(" "), dict(os.environ, LD_LIBRARY_PATH=f"{base}openfst/src/lib/.libs:{base}openfst/src/script/.libs", **extra), folder.replace("BUILD/", base)
def google(text):
    """What Google Benchmark reports, as the mean of the logarithms."""
    t = [float(f[2]) for f in (l.split(",") for l in text.splitlines()) if len(f) > 4 and f[4].strip() == "ns"]
    return math.exp(sum(map(math.log, t)) / len(t)) / 1e9

def run(a):
    W, out = os.path.abspath(a.work), pathlib.Path(a.out); done = collections.Counter()
    if out.exists():
        for r in csv.DictReader(out.open()):
            if float(r["busy"]) <= MOST_BUSY: done[r["project"], r["input"], r["version"], int(r["round"])] += 1
    else: out.write_text(",".join(COLUMNS) + "\n")
    table = {n: v for n, v in versions(a.libs).items() if not a.versions or n in a.versions}; end = time.monotonic() + a.budget; left = 0
    launch = str(pathlib.Path(W).parent / "tools/launch")
    with tempfile.TemporaryDirectory(dir="/dev/shm") as T, out.open("a", newline="") as file:
        for r in range(a.rounds):
            for group, item, command, folder, n, rate in jobs(a, T):
                for name in random.Random(f"{r} {group} {item}").sample(list(table), len(table)):
                    if done[group, item, name, r]: continue
                    argv, env, cwd = command_of(a, group, table[name][0], command, folder, table[name][1])
                    if not argv: continue
                    if time.monotonic() > end: left += 1; continue
                    p = subprocess.run([launch, str(a.cpu), str(n), T + "/stdout", *argv], env=env, cwd=cwd, stdout=subprocess.PIPE, text=True, check=True)
                    wall, user, system, peak, faults, bad, busy = p.stdout.split()
                    if bad != "0": print("FAILED", group, item, name, flush=True); continue
                    if "--benchmark_format" in command: wall = google(open(T + "/stdout").read())
                    if rate: wall = 1 / float(re.search(rate[0], open(max(pathlib.Path(cwd).glob(rate[1]), key=os.path.getmtime) if rate[1] else T + "/stdout", errors="replace").read())[1])
                    csv.writer(file, lineterminator="\n").writerow([group, item, name, r, wall, user, system, peak, faults, busy]); file.flush()
    print("left", left); return left

def count(a):
    W, out = os.path.abspath(a.work), pathlib.Path(a.out); os.sched_setaffinity(0, {a.cpu}); table = {n: v for n, v in versions(a.libs).items() if n != "std again" and (not a.versions or n in a.versions)}
    done = {(r["project"], r["input"], r["version"]) for r in csv.DictReader(out.open())} if out.exists() else set()
    if not out.exists(): out.write_text("project,input,version,cycles,instructions,read,l2_misses,tlb_misses\n")
    end = time.monotonic() + a.budget
    with tempfile.TemporaryDirectory(dir="/dev/shm") as T, out.open("a", newline="") as file:
        for group, item, command, folder, n, rate in jobs(a, T):
            for name, (build, extra) in table.items():
                if (group, item, name) in done or time.monotonic() > end: continue
                argv, env, cwd = command_of(a, group, build, command, folder, extra)
                if not argv: continue
                # perf itself runs with the usual allocator
                words = [f"{k}={v}" for k, v in extra.items()]
                p = subprocess.run(["perf", "stat", "-x", ",", "-e", ",".join(COUNTERS), "-o", T + "/perf", "env", *words, *argv], env={k: v for k, v in env.items() if k not in extra}, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                got = {f[2]: f[0] for f in (l.split(",") for l in open(T + "/perf")) if len(f) > 3}
                if any(c not in got for c in COUNTERS): print("no counters", group, item, name); continue
                c = [int(got[c]) for c in COUNTERS]
                csv.writer(file, lineterminator="\n").writerow([group, item, name, c[0], c[1], c[2] + c[3], c[4], c[5]]); file.flush()

def table(a):
    rows = [r for r in csv.DictReader(open(a.out)) if float(r["busy"]) <= MOST_BUSY]; t = collections.defaultdict(dict); order = []
    for r in rows:
        t[r["project"], r["input"]][r["version"], int(r["round"])] = r
        if r["version"] not in order: order.append(r["version"])
    known = ["std", "std again", "std, pool", "std, huge", "std, local", "std, glibc huge pages", "std, jemalloc", "std, mimalloc", "ours", "ours, pool", "ours, huge", "ours, local", "ours, glibc huge pages", "ours, jemalloc", "ours, mimalloc"]
    order.sort(key=known.index); ref = a.reference
    print(f"{'':32}" + "".join(f"{v:>24}" for v in order)); speed, memory = collections.defaultdict(list), collections.defaultdict(list)
    for key, runs in t.items():
        line = f"{' '.join(key)[:31]:32}"
        for v in order:
            both = [(runs[ref, r], x) for (w, r), x in runs.items() if w == v and (ref, r) in runs]
            if not both: line += f"{'':24}"; continue
            s = statistics.median(float(x["seconds"]) / float(y["seconds"]) for x, y in both); m = statistics.median(float(y["peak_kb"]) / float(x["peak_kb"]) for x, y in both)
            speed[v].append(s); memory[v].append(m); line += f"{s:>9.3f}x {m:>5.2f} mem {len(both):>2}"
        print(line)
    mean = lambda x: math.exp(sum(map(math.log, x)) / len(x)) if x else math.nan
    print(f"{'mean of inputs':32}" + "".join(f"{mean(speed[v]):>9.3f}x {mean(memory[v]):>5.2f} mem {len(speed[v]):>2}" for v in order))

def counts(a):
    rows = list(csv.DictReader(open(a.out))); base = {(r["project"], r["input"]): r for r in rows if r["version"] == a.reference}
    kinds = ["cycles", "instructions", "read", "l2_misses", "tlb_misses"]; mean = collections.defaultdict(list)
    print(f"{'relative to ' + a.reference:60}" + "".join(f"{k:>14}" for k in kinds))
    for r in rows:
        b = base[r["project"], r["input"]]; q = [int(r[k]) / max(1, int(b[k])) for k in kinds]; mean[r["version"]].append(q)
        print(f"{r['project'] + ' ' + r['input']:32}{r['version']:28}" + "".join(f"{x:>14.2f}" for x in q))
    for v, q in mean.items(): print(f"{'mean of inputs':32}{v:28}" + "".join(f"{math.exp(sum(math.log(max(x, 1e-9)) for x in c) / len(c)):>14.2f}" for c in zip(*q)))

p = argparse.ArgumentParser(); s = p.add_subparsers(dest="what", required=True)
for name in ("run", "count"):
    q = s.add_parser(name); q.add_argument("work"); q.add_argument("cpu", type=int)
    if name == "run": q.add_argument("rounds", type=int)
    q.add_argument("--budget", type=float, default=100)
    q.add_argument("out"); q.add_argument("--groups", type=str.split); q.add_argument("--versions", type=lambda x: x.split("; ")); q.add_argument("--libs"); q.add_argument("--new", action="store_true")
for name in ("table", "counts"): q = s.add_parser(name); q.add_argument("out"); q.add_argument("reference", nargs="?", default="std")
a = p.parse_args(); sys.exit(0 if {"run": run, "count": count, "table": table, "counts": counts}[a.what](a) is None else 0)
