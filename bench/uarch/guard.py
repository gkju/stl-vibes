"""Reject entire interleaved sweeps during scheduler or background load spikes."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import time


def busy(cpu):
    if os.name == "nt":
        idle, kernel, user = (ctypes.c_uint64() for _ in range(3))
        if not ctypes.windll.kernel32.GetSystemTimes(
                ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user)):
            raise ctypes.WinError()
        return (kernel.value + user.value - idle.value) * 1e-7, 0
    siblings = Path(f"/sys/devices/system/cpu/cpu{cpu}/topology/thread_siblings_list")
    related = set()
    for part in siblings.read_text().strip().split(","):
        a, _, b = part.partition("-")
        related.update(range(int(a), int(b or a) + 1))
    related.discard(cpu)
    result = {}
    for line in Path("/proc/stat").read_text().splitlines():
        if line.startswith("cpu"):
            name, *ticks = line.split()
            result[name] = sum(int(ticks[i]) for i in [0, 1, 2, 5, 6, 7]) / os.sysconf("SC_CLK_TCK")
    return result["cpu"], sum(result[f"cpu{i}"] for i in related)


def guarded(cmd, cpu, limit, **kwargs):
    for attempt in range(1, 9):
        before, sibling = busy(cpu)
        start = time.monotonic()
        old = os.times()
        with subprocess.Popen(cmd, **kwargs) as proc:
            out, _ = proc.communicate()
            if proc.returncode:
                raise subprocess.CalledProcessError(proc.returncode, cmd)
            if os.name == "nt":
                times = (ctypes.c_uint64 * 4)()
                if not ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(proc._handle)),
                        *(ctypes.byref(times, i * 8) for i in range(4))):
                    raise ctypes.WinError()
                used = (times[2] + times[3]) * 1e-7
            else:
                cur = os.times()
                used = cur.children_user + cur.children_system - old.children_user - old.children_system
        elapsed = time.monotonic() - start
        after, other_thread = busy(cpu)
        other = max(0, after - before - used) / elapsed
        smt = (other_thread - sibling) / elapsed
        if other <= limit and smt <= .10 and used + .025 >= .90 * elapsed:
            return out, attempt, other
        print(f"retry {attempt} on CPU {cpu}, other {other:.2f} CPUs, SMT {smt:.2f}, "
              f"child {used/elapsed:.2f}", file=sys.stderr, flush=True)
        time.sleep(.25 * attempt)
    raise RuntimeError("No quiet interval found")
