"""Zopfli 1.0.3. Test capacity selection and its speed, space and byte cost."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time
import zlib
import numpy as np

from data import ROOT, verify
from native import Codec, check_stream

SLOTS = (1, 2, 4, 8)
BATCH = 32


def stream_stats(codec, raw):
    job, counts = codec.job(raw, trace=True)
    start = time.perf_counter_ns()
    encoded = job()
    ns = time.perf_counter_ns() - start
    if zlib.decompress(encoded) != raw:
        raise AssertionError("instrumented encoder failed")
    return counts, ns, encoded


def distribution(counts):
    total = max(1, int(counts.sum()))
    return dict(hist={str(i): int(k) for i, k in enumerate(counts) if k},
                coverage={s: float(counts[:s+1].sum()) / total for s in SLOTS})


def peak(args, slots, raw):
    # One fresh Python process per variant and case. This is diagnostic only.
    response = subprocess.run([sys.executable, str(Path(__file__).with_name("memory.py")),
                               str(args.build), str(slots)], input=raw,
                              stdout=subprocess.PIPE, check=True)
    return json.loads(response.stdout)


def run(lab):
    args = lab.args
    codecs = {s: Codec(args.build, s) for s in (*SLOTS, "trace")}
    source = (ROOT / "vendor/zopfli/lz77.c").read_bytes()
    text = ((ROOT / "vendor/scipy/csr.h").read_bytes() if args.synthetic
            else verify(args.cache, "alice.txt").read_bytes())
    train = [source, text[:16384]]
    start = time.perf_counter_ns()
    counts = np.zeros(257, "u8")
    for raw in train:
        counts += stream_stats(codecs["trace"], raw)[0]
    info = distribution(counts)
    chosen = next((s for s in SLOTS if info["coverage"][s] >= .95), 8)
    lab.profile("zopfli_train", "pooled", **info, selected=chosen,
                fit_ns=time.perf_counter_ns()-start, bytes=list(map(len, train)))
    cases = {
        "text": text[16384:49152],
        "C": (ROOT / "vendor/zopfli/deflate.c").read_bytes()[:32768],
        "periodic": (b"network/row/00001\nnetwork/row/00002\n"*1024)[:32768],
        "noise": np.random.default_rng(909).bytes(32768)
    }
    for name, raw in cases.items():
        counts, trace_ns, instrumented = stream_stats(codecs["trace"], raw)
        reference = codecs[8].job(raw)[0]()
        check_stream(raw, instrumented, reference)
        memory = {}
        for s in SLOTS:
            m = peak(args, s, raw)
            if m["sha256"] != hashlib.sha256(reference).hexdigest():
                raise AssertionError("memory probe changed bitstream")
            memory[s] = dict(cache_bytes=(4+3*s)*len(raw), **m)
        lab.profile("zopfli_eval", name, **distribution(counts), bytes=len(raw), selected=chosen,
                    compressed=len(reference), sha256=hashlib.sha256(reference).hexdigest(),
                    trace_ns=trace_ns, memory=memory, decode_batch=BATCH)

        def prepare(method, i):
            return codecs[int(method[1:])].job(raw)[0]

        def check(data, i):
            check_stream(raw, data, reference)

        lab.bench("zopfli", name, "encode", [f"s{s}" for s in SLOTS], "s8", prepare, check)

        # The checked streams are identical. Time the common decoder once per block.
        def decode():
            for _ in range(BATCH):
                result = zlib.decompress(reference)
            return result

        def verify_raw(result, i):
            if result != raw:
                raise AssertionError("decode mismatch")

        lab.bench("zopfli", name, "decode32", ["zlib"], "zlib",
                  lambda method, i: decode, verify_raw)
