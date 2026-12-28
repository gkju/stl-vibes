#!/usr/bin/env python3
"""Time the ordered containers against std:: and EASTL and summarise the medians.

Every timing is a separate pinned process, and the implementations take turns
within a round. A run counts only while the rest of the machine is quiet and
nothing is swapped. With --probe it also counts only if the CPU had the same L3
cache before and after, and OUT.machine.csv says which one for every run.
"""
import argparse
import collections
import csv
import os
import statistics
import subprocess
import sys
import threading
import time

TYPES = ["u32", "u64", "point", "record", "text", "map_u32", "map_text"]
SIZES = [16, 1024, 65536, 1048576]


def too_slow(impl, type_, n):
    # Every insertion into the sorted array shifts half of it.
    return impl == "eastl_vector" and n > (1024 if "text" in type_ else 65536)


def busy_ticks():
    with open("/proc/stat") as f:
        t = [int(x) for x in f.readline().split()[1:9]]
    return sum(t) - t[3] - t[4]


def other_cpus(run, seconds=0.0):
    """Mean number of CPUs that something else kept busy while run() ran."""
    hz = os.sysconf("SC_CLK_TCK")
    children = os.times()
    start, ticks = time.monotonic(), busy_ticks()
    result = run()
    elapsed = time.monotonic() - start
    after = os.times()
    own = sum(after[:4]) - sum(children[:4])
    return result, max(0.0, (busy_ticks() - ticks) / hz - own) / max(elapsed, 0.01)


def memory():
    with open("/proc/meminfo") as f:
        m = {k: int(v.split()[0]) // 1024 for k, v in (line.split(":") for line in f)}
    return m["MemAvailable"], m["SwapTotal"] - m["SwapFree"]


def swapped_pages():
    with open("/proc/vmstat") as f:
        return sum(int(line.split()[1]) for line in f if line.startswith(("pswpin ", "pswpout ")))


def watched(command):
    """Run it and return its output, the least free memory and the most swap used meanwhile, in MB."""
    seen, done = [memory()], threading.Event()

    def watch():
        while not done.wait(0.2):
            seen.append(memory())

    watcher = threading.Thread(target=watch)
    watcher.start()
    try:
        out = subprocess.run(command, check=True, capture_output=True, text=True).stdout
    finally:
        done.set()
        watcher.join()
    seen.append(memory())
    return out, min(free for free, _ in seen), max(swap for _, swap in seen)


def l3_size(a):
    """The probe's time in ns, and which L3 cache that means."""
    if not a.probe:
        return 0.0, "unknown"
    ns = float(subprocess.run(["taskset", "-c", str(a.cpu), a.probe], check=True, capture_output=True, text=True).stdout)
    return ns, "large" if ns < a.large_below else "small"


def timed(command, a, log, machine):
    for attempt in range(60):
        _, load = other_cpus(lambda: time.sleep(0.25))
        why = f"{load:.1f} other CPUs busy"
        if load <= a.quiet:
            before, cache = l3_size(a)
            if a.l3 in ("any", cache):
                pages = swapped_pages()
                (out, free, swap), load = other_cpus(lambda: watched(command))
                pages = swapped_pages() - pages
                after, cache_after = l3_size(a)
                why = f"{load:.1f} other CPUs busy, {pages} pages swapped, L3 {cache} then {cache_after}"
                if load <= a.quiet and pages == 0 and cache == cache_after:
                    machine.writerow([*command[3:], cache, before, after, free, swap, pages, f"{load:.1f}"])
                    return [r for r in csv.reader(out.splitlines())]
            else:
                why = f"on the {cache} L3 ({before} ns)"
        print(f"{why}, retrying {' '.join(command[3:])}", file=log, flush=True)
        time.sleep(min(20, 1 + attempt))
    sys.exit("the machine did not become quiet")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("binaries", nargs="+", metavar="compiler=path")
    p.add_argument("--cpu", type=int, default=22)
    p.add_argument("--rounds", type=int, default=3)
    p.add_argument("--impls", default="std,std_arena,eastl,eastl_vector,vibes,fast,fastfast,fastwrite")
    p.add_argument("--types", default=",".join(TYPES))
    p.add_argument("--sizes", default=",".join(map(str, SIZES)))
    p.add_argument("--quiet", type=float, default=2.0, help="other CPUs allowed to be busy")
    p.add_argument("--probe", help="the program built from l3.cpp")
    p.add_argument("--l3", choices=["any", "large", "small"], default="any", help="count only runs on cores with this L3")
    p.add_argument("--large-below", type=float, default=35, help="ns for a load from 64 MB that still mean the large L3")
    p.add_argument("--out", required=True)
    a = p.parse_args()
    if a.l3 != "any" and not a.probe:
        p.error("--l3 needs --probe")

    samples = collections.defaultdict(list)
    order = []
    with open(a.out + ".log", "w") as log, open(a.out + ".machine.csv", "w", newline="") as f:
        machine = csv.writer(f, lineterminator="\n")
        machine.writerow(["program", "impl", "type", "n", "l3", "probe_ns_before", "probe_ns_after", "least_free_mb", "most_swap_mb", "pages_swapped", "other_cpus"])
        for round_ in range(a.rounds):
            for t in a.types.split(","):
                for n in a.sizes.split(","):
                    for binary in a.binaries:
                        compiler, path = binary.split("=", 1)
                        impls = a.impls.split(",")
                        for i in impls[round_ % len(impls):] + impls[:round_ % len(impls)]:
                            if too_slow(i, t, int(n)):
                                continue
                            for impl, type_, size, op, value in timed(["taskset", "-c", str(a.cpu), path, i, t, n], a, log, machine):
                                key = (compiler, type_, int(size), op)
                                if key not in samples:
                                    order.append(key)
                                    samples[key] = collections.defaultdict(list)
                                samples[key][impl].append(float(value))
            f.flush()
            print(f"round {round_ + 1} of {a.rounds} done", file=log, flush=True)

    with open(a.out, "w", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        impls = a.impls.split(",")
        w.writerow(["compiler", "type", "n", "operation", *impls, *(f"{i}_spread" for i in impls)])
        for key in order:
            s = samples[key]
            w.writerow([*key, *(f"{statistics.median(s[i]):.4g}" if i in s else "" for i in impls),
                        *(f"{max(s[i]) / max(min(s[i]), 1e-9):.2f}" if i in s else "" for i in impls)])


if __name__ == "__main__":
    main()
