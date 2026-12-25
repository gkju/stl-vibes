"""Run the actual SciPy CSR multiplication and sort_indices call site."""
from collections import Counter
import time

import numpy as np
from scipy import sparse
from scipy.sparse import _compressed

from data import MATRICES, matrix
from measure import describe, histogram
from native import SORT


def grid(side, wide=False, scrambled=False):
    a = sparse.diags([1., 1., 1.], [-1, 0, 1], shape=(side, side), format="csr")
    if wide:
        g = sparse.kron(a, a, format="csr")
    else:
        g = sparse.kronsum(a, a, format="csr")
    if scrambled:
        perm = np.random.default_rng(815).permutation(g.shape[0])
        g = g[perm, :][:, perm]
    g.sort_indices()
    return g


def blank():
    return np.full((33, 32), -1, "i4")


def stencil():
    # An interior row of a sorted five-point stencil. First encounters in
    # nested CSR traversal are emitted in reverse order by csr_matmat.
    offsets = [-16, -1, 0, 1, 16]
    encounter = list(dict.fromkeys(u+v for u in offsets for v in offsets))
    pattern = np.argsort(encounter[::-1])
    table = blank()
    table[len(pattern), :len(pattern)] = pattern
    return table


def fit(product):
    """One mode per width, with support and purity gates fixed before evaluation."""
    patterns = [Counter() for _ in range(33)]
    for lo, hi in zip(product.indptr[:-1], product.indptr[1:]):
        n = hi - lo
        if 2 <= n <= 32:
            order = product.indices[lo:hi].argsort().astype("u1").tobytes()
            patterns[n][order] += 1
    table = blank()
    info = {}
    for n, counts in enumerate(patterns):
        if not counts:
            continue
        order, k = counts.most_common(1)[0]
        accepted = k >= 8 and 2*k >= counts.total()
        info[n] = dict(rows=counts.total(), distinct=len(counts), mode_count=k,
                       permutation=list(order), deployed=accepted)
        if accepted:
            table[n, :n] = list(order)
    return table, info


def check_matrix(a, ref):
    if (a.shape != ref.shape or not np.array_equal(a.indptr, ref.indptr)
            or not np.array_equal(a.indices, ref.indices)
            or not np.array_equal(a.data.view("u8"), ref.data.view("u8"))):
        raise AssertionError("sorted indices or value bits changed")


def run(lab, native, pgo):
    args = lab.args
    original = _compressed.csr_sort_indices
    hand = stencil()
    training = [("grid80", grid(80))]
    if not args.synthetic:
        training.append(("3elt", matrix(args.cache, "3elt")))
        training.append(("dw2048", matrix(args.cache, "dw2048")))
    tables = []
    for name, a in training:
        product = a @ a
        start = time.perf_counter_ns()
        table, details = fit(product)
        ns = time.perf_counter_ns() - start
        tables.append(table)
        lab.profile("sparse_train", name, fit_ns=ns, patterns=details,
                    table_bytes=table.nbytes, nnz=product.nnz)
        if args.train_only:
            for method in SORT:
                trial = product.copy()
                native.sorter(method, table)(trial.shape[0], trial.indptr, trial.indices, trial.data)
    if args.train_only:
        return

    def cases():
        yield "grid128", grid(128), 0
        yield "grid320", grid(320), 0
        yield "grid9pt", grid(192, wide=True), 0
        yield "renumbered", grid(192, scrambled=True), 0
        if not args.synthetic:
            for name in MATRICES[2:]:
                a = matrix(args.cache, name)
                yield name, a, 1
                if name == "dw8192":
                    yield "waveguide", a, 2
                    yield "waveguide_AtA", a, 2

    for name, a, family in cases():
        left = a.T.tocsr() if name.endswith("_AtA") else a
        product = left @ a
        product.check_format(full_check=True)
        reference = product.copy()
        reference.sort_indices()
        table = tables[family]
        widths = np.diff(product.indptr)
        methods = {"wheel": original}
        telemetry = {}
        for method in SORT:
            if method == "avx512" and not native.vector:
                continue
            methods[method] = native.sorter(method, table)
            if method in ("insert", "source"):
                continue
            stats = np.zeros(4, "u8")
            trial = product.copy()
            native.sorter(method, table, stats)(trial.shape[0], trial.indptr, trial.indices, trial.data)
            check_matrix(trial, reference)
            telemetry[method] = dict(zip(("attempts", "hits", "relearned", "vector_attempts"), map(int, stats)))
        methods["stencil"] = native.sorter("avx512" if native.vector else "offline", hand)
        if pgo:
            for m in ("source", "offline", "avx512", "gated"):
                if m in methods:
                    methods[m + "_pgo"] = pgo.sorter(m, table)
        lab.profile("sparse_eval", name, input_nnz=a.nnz, product_nnz=product.nnz,
                    input_sorted=bool(a.has_sorted_indices), product_sorted=bool(product.has_sorted_indices),
                    train=training[family][0], widths=describe(widths), width_hist=histogram(widths),
                    eligible=int((widths >= 2).sum()), predictions=telemetry)

        def prepare(method, i):
            # Private, single-threaded process. Only this call-site binding changes.
            _compressed.csr_sort_indices = methods[method]
            ready = product.copy() if phase == "sort" else None

            def execute():
                c = ready if ready is not None else left @ a
                c.sort_indices()
                return c
            return execute

        def check(c, i):
            check_matrix(c, reference)

        for phase in ("sort", "multiply_sort"):
            try:
                lab.bench("sparse", name, phase, methods, "wheel", prepare, check)
            finally:
                _compressed.csr_sort_indices = original
