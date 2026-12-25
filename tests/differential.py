"""Seeded differential and metamorphic tests, independent of benchmark data."""
import argparse
import heapq
from pathlib import Path
import sys
import zlib

import numpy as np
from scipy import sparse
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "lab"))
from native import Kernels, Codec, SORT, validate_graph
from sparse_case import blank, check_matrix, fit, grid
from data import ROOT


def sparse_tests(native, rng):
    def compare(product, table):
        n = product.shape[0]
        ref = product.copy()
        native.sorter("source", table)(n, ref.indptr, ref.indices, ref.data)
        if not ref.has_sorted_indices:
            raise AssertionError("upstream did not sort")
        # A distinct library build may reorder ties. Compare the multiset
        # of paired keys and raw value bits against the input, too.
        for start, stop in zip(ref.indptr[:-1], ref.indptr[1:]):
            def pairs(a):
                return sorted(zip(a.indices[start:stop], a.data[start:stop].view("u8")))
            if pairs(ref) != pairs(product):
                raise AssertionError("reference corrupted a row")
        for method in SORT:
            c = product.copy()
            native.sorter(method, table)(n, c.indptr, c.indices, c.data)
            check_matrix(c, ref)
    for i in range(120):
        widths = rng.integers(0, 68, 34)
        p = np.r_[0, widths.cumsum()].astype("i4")
        keys = rng.integers(0, (12 if i%2 else 10000), p[-1], "i4")
        # Arbitrary doubles, including NaNs, signed zeros and subnormals.
        x = rng.bytes(8*len(keys))
        data = np.frombuffer(x, "f8").copy()
        data[:4] = [-0., np.nan, np.inf, -np.inf]
        product = sparse.csr_matrix((data, keys, p), shape=(len(widths), 10000))
        table = blank()
        for n in range(2, 33):
            table[n, :n] = rng.permutation(n)
            if i%3 == 0:
                table[n, n-1] = rng.choice([-5, n, table[n, 0], 2**31-1])
        compare(product, table)

    # Every width in isolation so final partial vector loads have no padding.
    for n in range(2, 33):
        k = rng.permutation(n).astype("i4")
        p = np.array([0, n], dtype="i4")
        raw = np.frombuffer(rng.bytes(n*8), "f8").copy()
        product = sparse.csr_matrix((raw, k, p), shape=(1, n))
        table = blank()
        table[n, :n] = k.argsort()
        compare(product, table)
        stats = np.zeros(4, "u8")
        c = product.copy()
        native.sorter("avx512", table, stats)(1, c.indptr, c.indices, c.data)
        if stats[1] != 1 or stats[3] != int(native.vector and n <= 16):
            raise AssertionError("vector dispatch or hit accounting failure")
        # An invalid model must be rejected before indirect reads.
        for invalid in (-2, n, int(table[n, 0])):
            bad = table.copy()
            bad[n, n-1] = invalid
            compare(product, bad)
        wrong = table.copy()
        wrong[n, :n] = table[n, :n][::-1]
        compare(product, wrong)
    a = grid(18)
    model = fit(a @ a)[0]
    for b in (grid(21), grid(21, True), grid(21, scrambled=True)):
        compare(b @ b, model)
    compare(sparse.csr_matrix((0, 0)), blank())
    print("CSR passed 120 random matrices, widths 2..32 with valid, wrong and malformed models, grids and empty input")


def python_dist(graph, source):
    p, dest, w = graph
    d = [2**64-1] * (len(p)-1)
    d[source] = 0
    q = [(0, source)]
    while q:
        key, u = heapq.heappop(q)
        if key != d[u]:
            continue
        for i in range(p[u], p[u+1]):
            v, weight = int(dest[i]), int(w[i])
            if key + weight < d[v]:
                d[v] = key + weight
                heapq.heappush(q, (d[v], v))
    return np.array(d, "u8")


def graph_tests(native, rng):
    def compare(g, source):
        validate_graph(g)
        expected = python_dist(g, source)
        for alg, width in [(0, 0), (1, 0), (2, 0), (3, 64), (3, 128),
                           (3, 4096), (3, 262144), (4, 0)]:
            for trace in (False, True):
                solve, counts, _ = native.graph_job(g, source, alg, width, trace)
                if not np.array_equal(expected, solve()):
                    raise AssertionError((source, alg, width))
                if trace and counts[0] > len(g[1]):
                    raise AssertionError("impossible relaxation count")

    def arcs(n, triples):
        p = np.zeros(n+1, "i4")
        edges = sorted(triples)
        for u, _, _ in edges:
            p[u+1] += 1
        p = p.cumsum(dtype="i4")
        return p, np.array([v for _, v, _ in edges], "i4"), np.array([w for _, _, w in edges], "u4")

    compare(arcs(5, [(0, 1, 50), (0, 2, 70), (1, 3, 50), (2, 3, 1), (3, 4, 0)]), 0)
    compare(arcs(6, [(0, 1, 2**32-1), (1, 2, 2**32-1), (2, 3, 2**32-1), (3, 0, 0)]), 0)
    compare(arcs(1, []), 0)
    for i in range(200):
        n = int(rng.integers(2, 80))
        m = int(rng.integers(0, 7*n))
        u, v = rng.integers(0, n, (2, m))
        w = rng.choice([0, 1, 2, 63, 64, 65, 4096, 2**32-1], m)
        compare(arcs(n, zip(u, v, w)), int(rng.integers(n)))
    # Force online refit with many live entries, stale duplicates and ties.
    compare(arcs(3000, [(0, i, 100000-i) for i in range(1, 3000)] +
                 [(i, i-1, 0) for i in range(2, 3000)]), 0)
    print("SSSP passed 204 graphs against Python arbitrary-precision heapq, traced and untraced")


def compression_tests(build, rng):
    codecs = [Codec(build, s) for s in (8, 1, 2, 4, "trace")]
    cases = [b"a", b"xx", b"xyx", b"a"*4096, bytes(range(256))*8,
             b"abracadabra "*128, b"\x00"*257+b"\x01"+b"\x00"*258]
    for n in (7, 8, 9, 15, 16, 17, 127, 255, 258, 513, 1024, 4096):
        cases.extend([rng.bytes(n), rng.integers(0, 5, n, dtype="u1").tobytes()])
    for raw in cases:
        streams = [c.job(raw, iterations=2, trace=True)[0]() for c in codecs]
        if len(set(streams)) != 1 or zlib.decompress(streams[0]) != raw:
            raise AssertionError(f"codec mismatch on {len(raw)} bytes")
    print("Zopfli passed", len(cases), "inputs at all capacities and in trace mode")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, default=ROOT / "build")
    ap.add_argument("--kernels-only", action="store_true")
    args = ap.parse_args()
    engine = Kernels(args.build)
    sparse_tests(engine, np.random.default_rng(4113))
    graph_tests(engine, np.random.default_rng(843))
    if not args.kernels_only:
        compression_tests(args.build, np.random.default_rng(733))
