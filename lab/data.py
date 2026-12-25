"""Data acquisition and audited decoders. No downloads during timing."""
import argparse
import gzip
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
import urllib.error
import urllib.request

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
FILES = json.loads((ROOT / "datasets.json").read_text())
SHAPES = {"NY": (264346, 733846), "COL": (435666, 1057066)}
MATRICES = ("3elt", "dw2048", "fe_4elt2", "cti", "dw8192", "bcsstk18", "thermal1")


def verify(cache, name, fetch=False):
    item = FILES[name]
    path = cache / name
    if not path.exists() and fetch:
        print("Downloading", name, flush=True)
        cache.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(path.suffix + ".part")
        request = urllib.request.Request(item["url"], headers={"User-Agent": "vibes-stl-research/1.0"})
        try:
            with urllib.request.urlopen(request, timeout=120) as src, tmp.open("wb") as dst:
                shutil.copyfileobj(src, dst)
        except urllib.error.URLError:
            # Some collection redirects reject urllib. Keep the same URL
            # and still require an exact digest after the alternate transfer.
            curl = shutil.which("curl")
            if not curl:
                raise
            subprocess.run([curl, "--fail", "--silent", "--show-error", "--location",
                            "--retry", "2", "--max-time", "180", "--output", str(tmp),
                            item["url"]], check=True)
        if hashlib.sha256(tmp.read_bytes()).hexdigest() != item["sha256"]:
            raise ValueError(f"{name} changed upstream. Refusing to install.")
        tmp.replace(path)
    if not path.exists():
        raise FileNotFoundError(f"{path} missing. Run lab/data.py --fetch first.")
    if hashlib.sha256(path.read_bytes()).hexdigest() != item["sha256"]:
        raise ValueError(f"{path} failed SHA-256 verification")
    return path


def road_csv(cache, name):
    def read(field):
        text = verify(cache, f"{name}_{field}.csv").read_text()
        return np.fromstring(text, sep=",", dtype=np.int64)
    offsets, dest, weights = [read(f) for f in "IEW"]
    n, m = SHAPES[name]
    if (len(offsets) != n+1 or offsets[0] != 0 or offsets[-1] != m
            or (np.diff(offsets) < 0).any() or len(dest) != m or len(weights) != m
            or dest.min() < 1 or dest.max() > n or weights.min() < 0
            or weights.max() > 2**32-1):
        raise ValueError("invalid road CSR")
    return offsets.astype("i4"), (dest-1).astype("i4"), weights.astype("u4")


def road_gr(cache):
    # Stable grouping preserves all parallel arcs. Do not sum duplicates.
    n, m = SHAPES["NY"]
    raw = gzip.decompress(verify(cache, "NY.gr.gz").read_bytes())
    header = next(line for line in raw.splitlines() if line.startswith(b"p "))
    if header.split() != [b"p", b"sp", str(n).encode(), str(m).encode()]:
        raise ValueError("unexpected DIMACS header")
    arcs = np.loadtxt(io.BytesIO(raw), comments=(b"c", b"p"), usecols=(1, 2, 3), dtype="i8")
    if (arcs.shape != (m, 3) or arcs[:, :2].min() < 1 or arcs[:, :2].max() > n
            or arcs[:, 2].min() < 0 or arcs[:, 2].max() > 2**32-1):
        raise ValueError("invalid DIMACS arcs")
    arcs = arcs[arcs[:, 0].argsort(kind="stable")]
    p = np.bincount(arcs[:, 0], minlength=n+1).cumsum()
    return p.astype("i4"), (arcs[:, 1]-1).astype("i4"), arcs[:, 2].astype("u4")


def check_mirrors(cache):
    def weighted_arcs(graph):
        p, j, w = graph
        i = np.repeat(np.arange(len(p)-1, dtype="i4"), np.diff(p))
        a = np.column_stack((i, j, w))
        return a[np.lexsort((w, j, i))]
    a, b = weighted_arcs(road_gr(cache)), weighted_arcs(road_csv(cache, "NY"))
    if not np.array_equal(a, b):
        raise ValueError(f"NY mirrors disagree on {np.any(a != b, axis=1).sum()} sorted arcs")
    print(f"NY verified {len(a):,} directed weighted arcs, including multiplicity")
    p, j, w = road_csv(cache, "COL")
    print(f"COL validated {len(p)-1:,} nodes, {len(j):,} arcs, weights {w.min()}..{w.max()}")


def matrix(cache, name):
    from scipy.io import mmread
    from scipy.sparse import csr_matrix
    with tarfile.open(verify(cache, name + ".tar.gz")) as archive:
        buf = archive.extractfile(f"{name}/{name}.mtx").read()
    a = csr_matrix(mmread(io.BytesIO(buf)), dtype=np.float64)
    a.sum_duplicates()
    a.sort_indices()
    return a


def terrain(cache, train, side=384):
    name = "N46E007" if train else "N47E011"
    raw = gzip.decompress(verify(cache, name + ".hgt.gz").read_bytes())
    tile = np.frombuffer(raw, dtype=">i2").reshape(3601, 3601)
    start = (3601 - side) // 2
    z = tile[start:start+side, start:start+side].astype("i4")
    if z.min() == -32768:
        raise ValueError("void elevation in patch")
    return grid_graph(z)


def grid_graph(z):
    """Undirected pairs, directed storage. One plus absolute rise in metres."""
    ids = np.arange(z.size, dtype="i4").reshape(z.shape)
    a = np.concatenate((ids[:-1].ravel(), ids[:, :-1].ravel()))
    b = np.concatenate((ids[1:].ravel(), ids[:, 1:].ravel()))
    i, j = np.concatenate((a, b)), np.concatenate((b, a))
    order = np.argsort(i, kind="stable")
    p = np.r_[0, np.bincount(i, minlength=z.size).cumsum()].astype("i4")
    w = np.abs(z.ravel()[i] - z.ravel()[j]) + 1
    return p, j[order], w[order].astype("u4")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", type=Path, default=ROOT / "cache")
    ap.add_argument("--fetch", action="store_true")
    args = ap.parse_args()
    for filename in FILES:
        verify(args.cache, filename, args.fetch)
    check_mirrors(args.cache)
    for name in MATRICES:
        a = matrix(args.cache, name)
        c = a @ a
        print(name, a.shape, a.nnz, "A²", c.nnz, "sorted", c.has_sorted_indices)
    for train in (True, False):
        w = terrain(args.cache, train)[-1]
        print("terrain", "train" if train else "test", "p99/max", np.quantile(w, .99), w.max())
