#!/usr/bin/env python3
"""same_output.py A B FILE...: 0 if B has the same outputs as A. Three differences are allowed: Assimp's build id, the unused bytes between
the blocks of its GLB file, which it leaves uninitialised, and in sym.txt the order of a series' terms, which SymEngine takes from its hash tables."""
import json, os, re, struct, sys
a, b, *files = sys.argv[1:]; bad = 0
def read(path):
    with open(path, "rb") as f: x = f.read()
    if path.endswith(".glb"):
        x = bytearray(x); n = struct.unpack("<I", x[12:16])[0]; start = 28 + n; end = 0
        for o, size in sorted((v.get("byteOffset", 0), v["byteLength"]) for v in json.loads(x[20:20 + n])["bufferViews"]):
            if o > end: x[start + end:start + o] = bytes(o - end)
            end = max(end, o + size)
        x = bytes(x)
    if "dragon" in path: x = re.sub(rb"v\d+\.\d+\.[0-9a-f]{7,}", b"v", x)
    if path.endswith("sym.txt"): x = b"\n".join(sorted(x.split(b"\n")))
    return x
for f in files:
    p, q = os.path.join(a, f), os.path.join(b, f)
    if not os.path.exists(q) or os.path.getsize(q) == 0 and os.path.getsize(p): print("FAIL missing", q); bad = 1
    elif read(p) != read(q): print("FAIL different", q); bad = 1
sys.exit(bad)
