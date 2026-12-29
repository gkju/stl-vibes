"""Runs lives.cpp for every allocator in turns, and prints medians against malloc.

    run.py ./lives large|short|many|mixed|handover [--containers map,fastmap]
           [--sizes 8,32] [--allocators malloc,pool] [--with name=library.so]
           [--rounds 5] [--cores 1,3] [--out raw.csv]

glibc+huge is malloc with GLIBC_TUNABLES=glibc.malloc.hugetlb=1. A name that ends
in -off, such as huge-off, runs as on a system without huge pages. An allocator given
with --with is loaded in place of malloc. Two cores run two containers at once.
"""

import argparse
import os
import platform
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from queue import Queue
from statistics import median

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument("program")
p.add_argument("what")
p.add_argument("--containers", default="map,fastmap,distmap,unordered_map,fast_unordered_map,std::map,std::unordered_map")
p.add_argument("--sizes")
p.add_argument("--allocators", default="malloc,pool,huge,glibc+huge")
p.add_argument("--with", dest="more", action="append", default=[], metavar="NAME=LIBRARY")
p.add_argument("--rounds", type=int, default=5)
p.add_argument("--cores", default="1")
p.add_argument("--out")
o = p.parse_args()
libraries = dict(m.split("=", 1) for m in o.more)
allocators = o.allocators.split(",") + list(libraries)
sizes = (o.sizes or {"large": "4000000", "handover": "8,32"}.get(o.what, "2,8,32,100")).split(",")
cores = Queue()
for c in o.cores.split(","):
    cores.put(c)
raw = []


def once(container, allocator, size, core):
    env = dict(os.environ)
    if allocator in libraries:
        env["LD_PRELOAD"] = libraries[allocator]
    elif allocator == "glibc+huge":
        env["GLIBC_TUNABLES"] = "glibc.malloc.hugetlb=1"
    if allocator.endswith("-off"):
        env["VIBES_NO_HUGE_PAGES"] = "1"
    # handover needs a second core, the next one.
    where = f"{core},{int(core) + 1}" if o.what == "handover" else core
    r = subprocess.run(["taskset", "-c", where, o.program, o.what, container, allocator.removesuffix("-off"), size], env=env, capture_output=True, text=True, check=True)
    raw.append(r.stdout.replace(f",{allocator.removesuffix('-off')},", f",{allocator},"))
    return {l.split(",")[4]: float(l.split(",")[5]) for l in r.stdout.splitlines()}


def row(container, size):
    core = cores.get()
    try:
        seen = {a: [] for a in allocators}
        for r in range(o.rounds):
            turn = r % len(allocators)
            for a in allocators[turn:] + allocators[:turn]:
                seen[a].append(once(container, a, size, core))
    finally:
        cores.put(core)
    middle = {a: {m: median(x[m] for x in runs) for m in runs[0]} for a, runs in seen.items()}
    base = middle[allocators[0]]
    lines = [f"{container} {size}"]
    for a in allocators:
        # Below 1 is worse than the first allocator, for times and for memory.
        cells = (f"{m} {v:.4g}" + (f" ({base[m] / v:.2f}x)" if v and base[m] else "") for m, v in middle[a].items())
        lines.append(f"  {a:12}" + "  ".join(f"{c:28}" for c in cells))
    return "\n".join(lines)


def setting(name):
    try:
        return Path("/sys/kernel/mm/transparent_hugepage", name).read_text().strip()
    except OSError:
        return "unknown"


about = f"# Linux {platform.release()}, {' '.join(platform.libc_ver())}, huge pages: {setting('enabled')}, defrag: {setting('defrag')}, khugepaged: {setting('khugepaged/defrag')}"
print(about)
with ThreadPoolExecutor(cores.qsize()) as pool:
    for text in pool.map(lambda x: row(*x), [(c, s) for c in o.containers.split(",") for s in sizes]):
        print(text, flush=True)
if o.out:
    with open(o.out, "w", encoding="utf-8") as f:
        f.write(about + "\nwhat,container,allocator,elements,metric,value\n" + "".join(raw))
