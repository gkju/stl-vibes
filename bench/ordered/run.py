#!/usr/bin/env python3
"""Time the ordered containers against std:: and EASTL and summarise the medians.

Every timing is a separate pinned process, and the implementations take turns
within a round. A run counts only while the rest of the machine is quiet.
"""
import argparse
import collections
import csv
import os
import statistics
import subprocess
import sys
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
    """MB available, MB of swap in use, and pages swapped since the machine started."""
    with open("/proc/meminfo") as f:
        m = {l.split(":")[0]: int(l.split()[1]) // 1024 for l in f}
    with open("/proc/vmstat") as f:
        v = dict(l.split() for l in f)
    return m["MemAvailable"], m["SwapTotal"] - m["SwapFree"], int(v["pswpin"]) + int(v["pswpout"])


class Watched:
    """Runs a command, and records the memory it used and which L3 it had.

    A processor can have groups of cores with different L3 sizes, and a virtual
    machine does not say which one it runs on. bench/ordered/probe.cpp tells them
    apart by the latency of 56 MB.
    """

    def __init__(self, path, probe):
        self.file = open(path, "w", newline="")
        self.rows = csv.writer(self.file, lineterminator="\n")
        self.rows.writerow(["command", "l3_ns_before", "l3_ns_after", "available_mb", "swap_mb", "swapped_pages", "peak_mb"])
        self.probe = probe

    def latency(self, pin):
        return subprocess.run([*pin, self.probe], check=True, capture_output=True, text=True).stdout.strip() if self.probe else ""

    def __call__(self, command):
        before = self.latency(command[:3])
        available, swap, pages = memory()
        with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as run:
            out = run.stdout.read()
            _, status, usage = os.wait4(run.pid, 0)
            run.returncode = os.waitstatus_to_exitcode(status)
        if run.returncode:
            raise subprocess.CalledProcessError(run.returncode, command)
        swapped = memory()[2] - pages
        self.rows.writerow([" ".join(command[3:]), before, self.latency(command[:3]), available, swap, swapped, usage.ru_maxrss // 1024])
        self.file.flush()
        return out, swapped


def timed(command, limit, log, watched, wait=time.sleep):
    """wait can give up a lock that other benchmarks need while the machine is busy."""
    for attempt in range(60):
        _, load = other_cpus(lambda: time.sleep(0.25))
        if load <= limit:
            (out, swapped), load = other_cpus(lambda: watched(command))
            if load <= limit and not swapped:
                return [r for r in csv.reader(out.splitlines())]
        print(f"{load:.1f} other CPUs busy, retrying {' '.join(command[3:])}", file=log, flush=True)
        wait(min(20, 1 + attempt))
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
    p.add_argument("--probe", help="bench/ordered/probe.cpp, compiled")
    p.add_argument("--out", required=True)
    a = p.parse_args()

    samples = collections.defaultdict(list)
    order = []
    watched = Watched(a.out + ".machine.csv", a.probe)
    with open(a.out + ".log", "w") as log:
        for round_ in range(a.rounds):
            for t in a.types.split(","):
                for n in a.sizes.split(","):
                    for binary in a.binaries:
                        compiler, path = binary.split("=", 1)
                        impls = a.impls.split(",")
                        for i in impls[round_ % len(impls):] + impls[:round_ % len(impls)]:
                            if too_slow(i, t, int(n)):
                                continue
                            for impl, type_, size, op, value in timed(["taskset", "-c", str(a.cpu), path, i, t, n], a.quiet, log, watched):
                                key = (compiler, type_, int(size), op)
                                if key not in samples:
                                    order.append(key)
                                    samples[key] = collections.defaultdict(list)
                                samples[key][impl].append(float(value))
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
