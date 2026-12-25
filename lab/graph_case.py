"""Exact SSSP. Training selects a window size, never a search cutoff."""
import time
import numpy as np
from scipy.sparse import csr_matrix
from scipy.sparse.csgraph import dijkstra

from data import grid_graph, terrain, road_gr, road_csv
from native import validate_graph
from measure import describe, histogram


def size_for(value):
    return min(1 << 18, max(64, 1 << int(value).bit_length()))


def p99(w):
    return int(np.quantile(w, 0.99, method="higher"))


def trace(native, graph, source, algo=0, width=0):
    solve, stats, events = native.graph_job(graph, source, algo, width, True)
    start = time.perf_counter_ns()
    dist = solve()
    elapsed = time.perf_counter_ns() - start
    deltas = events[:int(stats[0])]
    summary = dict(zip(("successes", "stale", "spills", "peak_entries"), map(int, stats)))
    summary.update(delta=describe(deltas), trace_ns=elapsed, bytes_written=deltas.nbytes)
    return dist, deltas, summary


def controls(w, chosen):
    return {"heap": (0, 0), "four": (1, 0), "radix": (2, 0),
            "fixed64": (3, 64), "fixed4096": (3, 4096),
            "max": (3, size_for(w.max())), "edge99": (3, size_for(p99(w))),
            "profile": (3, chosen), "adaptive": (4, 0)}


def scipy_dist(graph, source):
    p, j, w = graph
    n = len(p) - 1
    a = csr_matrix((w.astype("f8"), j, p), shape=(n, n))
    d = dijkstra(a, directed=True, indices=source)
    out = np.full(n, np.iinfo("u8").max, "u8")
    good = np.isfinite(d)
    if (d[good] > 2**53).any():
        raise ValueError("outside exact binary64 oracle range")
    out[good] = d[good].astype("u8")
    return out


def altered(graph, seed):
    p, j, w = graph
    w = w.copy()
    # Directed outliers, sampled without replacement. Never add arcs.
    rng = np.random.default_rng(seed)
    rare = rng.choice(len(w), size=len(w)//1000, replace=False)
    w[rare] += 1000000
    return p, j, w


def run(lab, native, pgo):
    args = lab.args
    if args.synthetic:
        def make(seed, side):
            z = np.random.default_rng(seed).integers(0, 45, (side, side), dtype="i4")
            return grid_graph(z)
        train = make(98, 96)
    else:
        train = terrain(args.cache, True)
    training = {"terrain": train, "rare": altered(train, 91)}
    if not args.synthetic:
        training["NY"] = road_gr(args.cache)
    choices = {}
    for family, graph in training.items():
        validate_graph(graph)
        start = time.perf_counter_ns()
        d, events, counts = trace(native, graph, 0)
        chosen = choices[family] = size_for(p99(events))
        cost = time.perf_counter_ns() - start
        # Exact bins on small deltas, powers of two on long-tailed roads.
        lab.profile("graph_train", family, source=0, profile=counts, selected=chosen, fit_ns=cost,
                    weights=describe(graph[2]), delta_bit_widths=histogram(np.frexp(events)[1]),
                    weight_bit_widths=histogram(np.frexp(graph[2])[1]))
        if args.train_only:
            for algo, width in controls(graph[2], chosen).values():
                out = native.graph_job(graph, 0, algo, width)[0]()
                if not np.array_equal(d, out):
                    raise AssertionError("training distance mismatch")
    if args.train_only:
        return
    test = make(99, 144) if args.synthetic else terrain(args.cache, False)
    cases = [("terrain", test, "terrain"), ("rare", altered(test, 92), "rare"),
             ("scaled", (test[0], test[1], test[2]*np.uint32(256)), "terrain")]
    if not args.synthetic:
        cases += [("NY", training["NY"], "NY"), ("COL", road_csv(args.cache, "COL"), "NY")]

    for name, graph, family in cases:
        validate_graph(graph)
        p, j, w = graph
        n = len(p) - 1
        sources = [n//7, n//2, 6*n//7]
        oracle = [scipy_dist(graph, s) for s in sources]
        chosen = choices[family]
        policies = controls(w, chosen)
        selection_ns = {}
        for label, fn in (("max", lambda: size_for(w.max())), ("edge99", lambda: size_for(p99(w)))):
            start = time.perf_counter_ns()
            fn()
            selection_ns[label] = time.perf_counter_ns() - start
        telemetry = {}
        for method, (algo, width) in policies.items():
            d, _, stats = trace(native, graph, sources[0], algo, width)
            if not np.array_equal(d, oracle[0]):
                raise AssertionError(f"distance mismatch {name} {method}")
            if method == "adaptive":
                # The prefix is collected using the same fixed-64 policy and
                # tie order before the refit. Use it to log the final size.
                _, early, _ = trace(native, graph, sources[0], 3, 64)
                width = size_for(p99(early[:1024])) if len(early) >= 1024 else 64
            telemetry[method] = dict(stats, width=width, directory_bytes=4*width + width//8)
        lab.profile("graph_eval", name, nodes=n, arcs=len(w), train=family, sources=sources,
                    weights=describe(w), policy=telemetry, selection_ns=selection_ns)
        methods = list(policies) + ["heap_trace"]
        if pgo:
            methods += ["heap_pgo", "profile_pgo", "max_pgo", "radix_pgo"]

        def prepare(method, i):
            engine = pgo if method.endswith("_pgo") else native
            algo, width = policies[method.removesuffix("_pgo").removesuffix("_trace")]
            return engine.graph_job(graph, sources[i%3], algo, width, method == "heap_trace")[0]

        def check(out, i):
            if not np.array_equal(out, oracle[i%3]):
                raise AssertionError(f"distance mismatch on {name} source {sources[i%3]}")
        lab.bench("graph", name, "sssp", methods, "heap", prepare, check, lambda i: sources[i%3])
