"""Thin local bindings. Raw C symbols require trusted, already-validated CSR buffers."""
import ctypes as ct
import os
from pathlib import Path
import shutil
import sys
import zlib
import numpy as np

I, P = ct.c_int, ct.c_void_p
if os.name == "nt" and shutil.which("g++"):
    _mingw = os.add_dll_directory(str(Path(shutil.which("g++")).parent))


def load(build, stem):
    suffix = ".dll" if os.name == "nt" else (".dylib" if sys.platform == "darwin" else ".so")
    for prefix in ("lib", ""):
        f = (build / (prefix + stem + suffix)).resolve()
        if f.is_file():
            return ct.CDLL(str(f))
    raise FileNotFoundError(f"{stem} missing in {build}")


SORT = {"source": 0, "insert": 1, "offline": 2, "avx512": 3, "online": 4, "gated": 5}


def addr(a):
    return None if a is None else a.ctypes.data


def valid(a, dtype):
    return a.dtype == np.dtype(dtype) and a.flags.c_contiguous and a.flags.aligned


def validate_graph(graph):
    p, j, w = graph
    if not (valid(p, "i4") and valid(j, "i4") and valid(w, "u4")
            and p.ndim == j.ndim == w.ndim == 1 and 2 <= p.size <= 2**31
            and p[0] == 0 and p[-1] == j.size == w.size and (p[1:] >= p[:-1]).all()
            and (j >= 0).all() and (j < len(p)-1).all()):
        raise ValueError("invalid graph buffers")


class Kernels:
    def __init__(self, build):
        self.lib = load(build, "kernels")
        self.lib.sort_csr.argtypes = [I, I, P, P, P, P, P]
        self.lib.sssp.argtypes = [I, ct.c_uint, I, P, P, P, I, P, P, P]
        self.vector = bool(self.lib.has_vector())

    def sorter(self, name, table, stats=None):
        if not valid(table, "i4") or table.shape != (33, 32):
            raise ValueError("invalid prediction table")
        if stats is not None and (not valid(stats, "u8") or stats.shape != (4,)):
            raise ValueError("invalid stats buffer")
        method = SORT[name]

        def sort(n, p, j, x):
            if not (valid(p, "i4") and valid(j, "i4") and valid(x, "f8")
                    and p.size == n+1 and j.size == x.size and x.flags.writeable and j.flags.writeable):
                raise TypeError("benchmark supports contiguous int32/float64 CSR only")
            rc = self.lib.sort_csr(method, n, addr(p), addr(j), addr(x), addr(table), addr(stats))
            if rc:
                raise RuntimeError(f"csr_sort_indices returned {rc}")
        return sort

    def graph_job(self, graph, source, algo, width, trace=False):
        # Graph validation is performed once at workload construction.
        p, j, w = graph
        out = np.empty(len(p)-1, dtype="u8")
        stats = np.empty(4, dtype="u8") if trace else None
        events = np.empty(len(j), dtype="u4") if trace else None
        args = (algo, width, len(out), addr(p), addr(j), addr(w), int(source), addr(out),
                addr(stats), addr(events))

        def solve():
            keep_alive = graph, stats, events
            rc = self.lib.sssp(*args)
            if rc:
                raise RuntimeError(f"sssp returned {rc}")
            return out
        return solve, stats, events


class Codec:
    def __init__(self, build, slots):
        self.lib = load(build, "z" + str(slots))
        self.lib.encode.argtypes = [ct.c_char_p, ct.c_size_t, P, ct.c_size_t, I, P]

    def job(self, payload, iterations=5, trace=False):
        buf = ct.create_string_buffer(2 * len(payload) + 1024)
        counts = np.zeros(257, "u8") if trace else None

        def encode():
            size = self.lib.encode(payload, len(payload), buf, len(buf), iterations, addr(counts))
            if size < 0:
                raise RuntimeError("Zopfli output buffer too small")
            return buf[:size]
        return encode, counts


def check_stream(raw, data, expected):
    if data != expected or zlib.decompress(data) != raw:
        raise AssertionError("byte mismatch or failed round trip")
