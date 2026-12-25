"""Isolate Zopfli process peaks without importing the scientific Python stack."""
import ctypes as ct
import hashlib
import json
from pathlib import Path
import sys
from machine import peak_rss

folder = Path(sys.argv[1])
stem = "z" + sys.argv[2]
path = next(f for f in folder.iterdir()
            if f.stem in ("lib"+stem, stem) and f.suffix in (".dll", ".so", ".dylib"))
fn = ct.CDLL(str(path.resolve())).encode
fn.argtypes = [ct.c_char_p, ct.c_size_t, ct.c_void_p, ct.c_size_t, ct.c_int, ct.c_void_p]
raw = sys.stdin.buffer.read()
buf = ct.create_string_buffer(2*len(raw)+1024)
before = peak_rss()
n = fn(raw, len(raw), buf, len(buf), 5, None)
after = peak_rss()
if n < 0:
    raise RuntimeError("codec failed")
print(json.dumps(dict(before=before, peak=after, sha256=hashlib.sha256(buf[:n]).hexdigest())))
