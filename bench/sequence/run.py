"""Build, test and time each compiler on one CPU per NUMA node and L3 group."""

import argparse
import ctypes
import os
from pathlib import Path
import platform
import struct
import subprocess

from compare import write_summary

import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "uarch"))
from guard import guarded

ROOT = Path(__file__).resolve().parents[2]
WINDOWS = os.name == "nt"
SYSTEM = "WSL2" if "microsoft" in platform.release().lower() else platform.system()
COMPILERS = {"msvc": "cl", "clang-cl": "clang-cl"} if WINDOWS else {"gcc": "g++", "clang": "clang++"}


def windows_groups():
    # SYSTEM_LOGICAL_PROCESSOR_INFORMATION on x64. This runner targets one
    # processor group (up to 64 logical processors), including the 9950X3D.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    if ctypes.sizeof(ctypes.c_void_p) != 8 or kernel.GetActiveProcessorGroupCount() != 1:
        raise RuntimeError("Use 64-bit Python on a single Windows processor group")
    size = ctypes.c_uint32()
    kernel.GetLogicalProcessorInformation(None, ctypes.byref(size))
    data = ctypes.create_string_buffer(size.value)
    if not kernel.GetLogicalProcessorInformation(data, ctypes.byref(size)):
        raise ctypes.WinError(ctypes.get_last_error())
    allowed, system = ctypes.c_size_t(), ctypes.c_size_t()
    if not kernel.GetProcessAffinityMask(ctypes.c_void_p(-1), ctypes.byref(allowed), ctypes.byref(system)):
        raise ctypes.WinError(ctypes.get_last_error())
    nodes, caches = [], []
    for mask, relation, info in struct.iter_unpack("<QI4x16s", data):
        if relation == 1:  # RelationNumaNode
            nodes.append((mask, struct.unpack_from("<I", info)[0]))
        elif relation == 2 and info[0] == 3:  # RelationCache, level 3
            caches.append((mask, struct.unpack_from("<I", info, 4)[0] // 1024))
    for node_mask, node in nodes:
        for cache_mask, kib in caches:
            mask = node_mask & cache_mask & allowed.value
            if mask:
                yield node, kib, [i for i in range(64) if mask & (1 << i)]


def linux_groups():
    groups = {}
    for cpu in sorted(os.sched_getaffinity(0)):
        base = Path(f"/sys/devices/system/cpu/cpu{cpu}")
        node = next(base.glob("node[0-9]*"), None)
        indices = (base / "cache").glob("index*")
        cache = next((d for d in indices if (d / "level").read_text().strip() == "3"), None)
        if node is None or cache is None:
            raise RuntimeError(f"Cannot determine NUMA node and L3 sharing for CPU {cpu}")
        shared = (cache / "shared_cpu_list").read_text().strip()
        kib = int((cache / "size").read_text().strip().removesuffix("K"))
        groups.setdefault((int(node.name[4:]), shared, kib), []).append(cpu)
    for (node, _, kib), cpus in groups.items():
        yield node, kib, cpus


def build(directory, name, compiler, report):
    directory.mkdir(parents=True, exist_ok=True)
    arch = "AVX512" if name == "msvc" else "native"
    subprocess.run([
        "cmake", "-S", ROOT / "tests" / "sequence", "-B", directory, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_CXX_COMPILER={compiler}", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DBUILD_TESTING=ON", "-DVIBES_BUILD_BENCHMARKS=ON", f"-DVIBES_ARCH={arch}",
        f"-DVIBES_VECTOR_REPORT={'ON' if report else 'OFF'}",
    ], check=True, cwd=directory)
    subprocess.run(["cmake", "--build", directory, "--parallel"], check=True, cwd=directory)
    subprocess.run(["ctest", "--test-dir", directory, "--output-on-failure"], check=True, cwd=directory)
    return directory / ("vibes_bench.exe" if WINDOWS else "vibes_bench")


def measure(exe, path, cpu, node, kib, pattern, suite):
    prefix = []
    if not WINDOWS:
        nodes = list(Path("/sys/devices/system/node").glob("node[0-9]*"))
        if len(nodes) > 1:
            prefix = ["numactl", f"--physcpubind={cpu}", f"--membind={node}"]
        else:
            prefix = ["taskset", "-c", str(cpu)]
    print(f"Timing {exe} on {SYSTEM} CPU {cpu}, NUMA {node}, L3 {kib} KiB", flush=True)
    with path.with_suffix(".log").open("w") as log:
        _, attempt, busy = guarded([
            *prefix, exe, f"--benchmark_context=system={SYSTEM},numa_node={node},l3_kib={kib}",
            f"--benchmark_filter={pattern}", "--benchmark_min_time=0.01s",
            "--benchmark_repetitions=7", "--benchmark_enable_random_interleaving=true",
            "--benchmark_display_aggregates_only=true", "--benchmark_out_format=json",
            f"--benchmark_out={path}",
        ], cpu, 1.5, env=dict(os.environ, VIBES_BENCH_CPU=str(cpu), VIBES_BENCH_SUITE=suite), stdout=log)
        print(f"Accepted attempt {attempt}, {busy:.2f} other CPUs busy", file=log)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--built", action="store_true", help="time existing binaries without rebuilding")
    parser.add_argument("--list", action="store_true", help="show CPU groups and exit")
    parser.add_argument("--cpus", nargs="+", type=int, help="override automatic CPU selection")
    parser.add_argument("--suite", choices=["aligned", "sum-sweep", "offset-sums"],
                        default="aligned")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--build-dir", type=Path, default=Path("build-bench"))
    parser.add_argument("--filter", default=".", help="Google Benchmark name regex")
    parser.add_argument("--report", action="store_true", help="enable compiler vectorisation reports")
    args = parser.parse_args()
    if args.out is None:
        args.out = Path("runs") / ("autovec" if args.suite == "aligned" else args.suite)
    if SYSTEM == "WSL2":
        print("WSL2 exposes guest CPUs. Physical CCD placement is unverified.", flush=True)
    choices = {}
    for node, kib, cpus in windows_groups() if WINDOWS else linux_groups():
        # Use the same offset on each CCD and avoid CPU 0 where possible.
        default = cpus[4] if len(cpus) > 4 else cpus[0]
        selected = [c for c in cpus if c in args.cpus] if args.cpus else [default]
        print(f"NUMA {node}, L3 {kib} KiB, CPUs {cpus}, selected {selected}", flush=True)
        choices.update({cpu: (node, kib) for cpu in selected})
    if not choices or (args.cpus and set(args.cpus) != choices.keys()):
        parser.error("No usable L3 group or a requested CPU is unavailable")
    if args.list:
        return
    binaries = {}
    for name, compiler in COMPILERS.items():
        directory = args.build_dir.resolve() / name
        if args.built:
            binaries[name] = directory / ("vibes_bench.exe" if WINDOWS else "vibes_bench")
        else:
            binaries[name] = build(directory, name, compiler, args.report)
    args.out.mkdir(parents=True, exist_ok=True)
    paths = []
    for cpu, (node, kib) in choices.items():
        for name, exe in binaries.items():
            path = args.out.resolve() / f"{name}-cpu{cpu}.json"
            measure(exe, path, cpu, node, kib, args.filter, args.suite)
            paths.append(path)
    with (args.out / "summary.csv").open("w", newline="") as output:
        write_summary(paths, output)


if __name__ == "__main__":
    main()
