#!/usr/bin/env python3
"""Time whole processes that differ only in the library, in random interleaved order.

    measure.py --bin DIR [--reps 11] [--cpu 4] [--out runs.csv] name[:arg[:stdin]] ...

Expects DIR/name.<compiler>.<impl>, with IMPL as in swap.hpp. The outputs of all variants must
match. Prints median time, median absolute deviation, and the median of the per-block speedups over
std with a 95% bootstrap interval. Values below 1 are slowdowns.
"""
import argparse, csv, hashlib, os, random, re, statistics as st, subprocess, sys, tempfile, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

LABEL = {"0": "std", "1": "loop", "2": "vibes", "3": "vibes+vector"}

def run(exe, arg, stdin):
    """Wall time, output digest, stderr, and the seconds it was off the CPU."""
    with open(stdin or os.devnull, "rb") as f, tempfile.TemporaryFile(dir="/dev/shm") as out, tempfile.TemporaryFile(dir="/dev/shm") as err:
        t = time.perf_counter()
        p = subprocess.Popen([str(exe)] + ([arg] if arg else []), stdin=f, stdout=out, stderr=err)
        _, status, use = os.wait4(p.pid, 0)
        dt = time.perf_counter() - t
        p.returncode = os.waitstatus_to_exitcode(status)
        out.seek(0); err.seek(0); text = err.read().decode()
        if p.returncode: sys.exit(f"{exe} exited {p.returncode}: {text[-300:]}")
        return dt, hashlib.sha256(out.read()).hexdigest(), text, dt - use.ru_utime - use.ru_stime

def interval(ratios, rng):
    m = sorted(st.median(rng.choices(ratios, k=len(ratios))) for _ in range(2000))
    return m[50], m[-51]

p = argparse.ArgumentParser()
p.add_argument("--bin", type=Path, required=True); p.add_argument("--reps", type=int, default=11)
p.add_argument("--cpu", type=int, default=12); p.add_argument("--out"); p.add_argument("programs", nargs="+")
a = p.parse_args()
rng, cases, digests, shares = random.Random(1979), {}, {}, {}
def check(job):
    exe, arg, stdin = job
    _, digest, _, _ = run(exe, arg, stdin)                  # also warms the page cache
    prof = Path(f"{exe}.prof")
    if not prof.exists(): return digest, digest, ""
    _, d, err, _ = run(prof, arg, stdin)
    m = re.search(r"share (\S+)", err)
    return digest, d, m[1] if m else ""

# Outputs and profiles do not need a quiet machine, so check them on several CPUs. Timing below is serial.
jobs = []
for spec in a.programs:
    name, arg, stdin = (spec.split(":") + ["", ""])[:3]
    for exe in sorted(a.bin.glob(f"{name}.*.[0-9]")):
        jobs.append((exe, arg, stdin)); cases[exe] = (name, arg, stdin, [])
with ThreadPoolExecutor(6) as pool:
    for (exe, _, _), (digest, d, share) in zip(jobs, pool.map(check, jobs)):
        name = cases[exe][0]
        if digests.setdefault(name, digest) != digest or d != digest: sys.exit(f"output differs: {exe}")
        shares[exe] = share
os.sched_setaffinity(0, {a.cpu})
# One block holds every library once, back to back in random order, so slow drift hits them alike.
# A run that shared its CPU (off it for over 2% of the time plus 2 ms) is thrown away and repeated.
groups = {}
for exe in cases: groups.setdefault(exe.name.rsplit(".", 1)[0], []).append(exe)
blocks = [g for g in groups for _ in range(a.reps)]
rng.shuffle(blocks)
rejected = kept = 0
for g in blocks:
    for exe in rng.sample(groups[g], len(groups[g])):
        name, arg, stdin, times = cases[exe]
        for attempt in range(20):
            dt, _, _, off = run(exe, arg, stdin)
            if off <= 0.002 + 0.02 * dt: break
            rejected += 1
        else: sys.exit(f"cpu {a.cpu} is not free")
        times.append(dt); kept += 1
print(f"cpu {a.cpu}: kept {kept} runs, rejected {rejected} that shared the CPU")
rows = []
for exe, (name, _, _, times) in cases.items():
    _, cxx, impl = exe.name.rsplit(".", 2)
    ratios = [b / t for b, t in zip(cases[exe.with_name(f"{name}.{cxx}.0")][3], times)]
    med = st.median(times); mad = st.median(abs(t - med) for t in times)
    lo, hi = interval(ratios, rng)
    rows.append([name, cxx, LABEL[impl], f"{med*1e3:.1f}", f"{100*mad/med:.1f}", f"{st.median(ratios):.3f}", f"{lo:.3f}", f"{hi:.3f}", shares.get(exe, "")])
head = ["program", "compiler", "library", "ms", "mad_pct", "speedup", "ci_low", "ci_high", "replaced_share"]
print("  ".join(f"{h:>13}" for h in head))
for r in rows: print("  ".join(f"{c:>13}" for c in r))
if a.out:
    with open(a.out, "w", newline="") as f: csv.writer(f).writerows([head, *rows])
