"""Pin a single-threaded experiment to a known CPU. Do not infer CCDs from numbers."""
import ctypes as ct
import os
import platform
import sys
from pathlib import Path


def topology():
    if sys.platform == "win32":
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
            name = winreg.QueryValueEx(key, "ProcessorNameString")[0].strip()
        # SYSTEM_LOGICAL_PROCESSOR_INFORMATION in a single, 64-bit processor group.
        class Info(ct.Structure):
            _fields_ = [("mask", ct.c_size_t), ("kind", ct.c_uint32), ("reserved", ct.c_uint32),
                        ("level", ct.c_ubyte), ("ways", ct.c_ubyte), ("line", ct.c_uint16),
                        ("size", ct.c_uint32), ("rest", ct.c_uint64)]
        api = ct.windll.kernel32.GetLogicalProcessorInformation
        size = ct.c_ulong()
        api(None, ct.byref(size))
        if not size.value or ct.sizeof(ct.c_size_t) != 8:
            return name, []
        data = (Info * (size.value // ct.sizeof(Info)))()
        if not api(data, ct.byref(size)):
            raise ct.WinError()
        return name, [dict(bytes=x.size, cpus=[i for i in range(64) if x.mask & (1 << i)])
                      for x in data if x.kind == 2 and x.level == 3]
    if sys.platform.startswith("linux"):
        cpuinfo = Path("/proc/cpuinfo").read_text().splitlines()
        name = next((x.split(":", 1)[1].strip() for x in cpuinfo if x.startswith("model name")),
                    platform.machine())
        domains = {}
        for folder in Path("/sys/devices/system/cpu").glob("cpu[0-9]*/cache/index*"):
            if (folder / "level").read_text().strip() == "3":
                shared = (folder / "shared_cpu_list").read_text().strip()
                size = (folder / "size").read_text().strip()
                if not size.endswith("K"):
                    continue
                d = domains.setdefault(shared, dict(bytes=int(size[:-1])*1024, cpus=[]))
                d["cpus"].append(int(folder.parents[1].name[3:]))
        return name, list(domains.values())
    return platform.processor(), []


def pin(cpu):
    if cpu is None:
        return None
    if cpu < 0:
        raise ValueError("invalid CPU")
    if os.name == "nt":
        if cpu >= 64:
            raise ValueError("expected CPU < 64 in current processor group")
        k = ct.windll.kernel32
        k.GetCurrentProcess.restype = ct.c_void_p
        k.SetProcessAffinityMask.argtypes = [ct.c_void_p, ct.c_size_t]
        if not k.SetProcessAffinityMask(k.GetCurrentProcess(), 1 << cpu):
            raise ct.WinError()
        return k.GetCurrentProcessorNumber()
    os.sched_setaffinity(0, {cpu})
    if os.sched_getaffinity(0) != {cpu}:
        raise RuntimeError("affinity failed")
    return cpu


def cycle_reader():
    if sys.platform != "win32":
        return lambda: 0
    k = ct.windll.kernel32
    k.GetCurrentThread.restype = ct.c_void_p
    k.QueryThreadCycleTime.argtypes = [ct.c_void_p, ct.POINTER(ct.c_uint64)]
    value = ct.c_uint64()
    thread = k.GetCurrentThread()

    def read():
        if not k.QueryThreadCycleTime(thread, ct.byref(value)):
            raise ct.WinError()
        return value.value
    return read


def peak_rss():
    if sys.platform == "win32":
        k = ct.windll.kernel32
        k.GetCurrentProcess.restype = ct.c_void_p
        buf = (ct.c_size_t * 10)()
        fn = ct.windll.psapi.GetProcessMemoryInfo
        fn.argtypes = [ct.c_void_p, ct.c_void_p, ct.c_uint32]
        if fn(k.GetCurrentProcess(), buf, ct.sizeof(buf)):
            return buf[1]  # 64-bit PROCESS_MEMORY_COUNTERS.PeakWorkingSetSize
        return None
    import resource
    return resource.getrusage(resource.RUSAGE_SELF).ru_maxrss * (1 if sys.platform == "darwin" else 1024)


if __name__ == "__main__":
    print(topology())
    print("thread cycles", cycle_reader()(), "peak bytes", peak_rss())
