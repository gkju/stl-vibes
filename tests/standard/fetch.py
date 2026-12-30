#!/usr/bin/env python3
"""Download the tests of libstdc++ and libc++ for run.py.

    python3 tests/standard/fetch.py [libstdcxx] [libcxx]

They come from the source packages of Ubuntu, about 100 and 180 MB, and are checked against the
hashes below. Only the folders with the tests are kept, in ~/.cache/stl-vibes/standard-tests.
We don't copy them into this repository: libstdc++'s are under the GPL.
"""
import argparse
import hashlib
import shutil
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

from run import CACHE

PLACES = ["http://archive.ubuntu.com/ubuntu/pool/main/", "https://snapshot.ubuntu.com/ubuntu/20261201T000000Z/pool/main/"]
SUITES = {
    # Name: folder, file, hash, the archive inside it, what to keep
    "libstdcxx": ("gcc", "g/gcc-15/gcc-15_15.2.0.orig.tar.gz",
                  "3063dafdeed9fb9565f099b2560379bce08dae2b461ed4e30dd8d999f5f5747c", "/gcc-15.2.0.tar.xz",
                  ("libstdc++-v3/testsuite/", "COPYING3", "COPYING.RUNTIME")),
    "libcxx": ("llvm", "l/llvm-toolchain-21/llvm-toolchain-21_21.1.8.orig.tar.xz",
               "d983d6b6ffce1d413a1910a9fd00f794bb99a5ae4c4e7d23d18a99254640f4eb", None,
               ("libcxx/test/", "libcxx/LICENSE.TXT")),
}


def download(file, digest, to):
    for place in PLACES:
        print("Downloading", place + file, flush=True)
        try:
            with urllib.request.urlopen(place + file, timeout=60) as source, open(to, "wb") as out:
                shutil.copyfileobj(source, out, 1 << 20)
        except OSError as e:
            print("  ", e)
            continue
        with open(to, "rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() == digest:
                return
        print("   This isn't the file that we expect")
    sys.exit("Could not download the tests")


def unpack(archive, keep, to):
    """Copies the files below the first folder of the archive that `keep` names."""
    for member in archive:
        path = member.name.partition("/")[2]
        if member.isfile() and path.startswith(keep):
            archive.extract(member.replace(name=path), to, filter="data")


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("suites", nargs="*", metavar="suite", help="libstdcxx or libcxx. By default both")
    p.add_argument("--to", type=Path, default=CACHE)
    options = p.parse_args()
    for suite in options.suites or SUITES:
        if suite not in SUITES:
            p.error("the suites are " + " and ".join(SUITES))
        folder, file, digest, inner, keep = SUITES[suite]
        done = options.to / folder
        if done.exists():
            print(done, "is there already")
            continue
        options.to.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=options.to) as work:
            package, tests = Path(work) / "package", Path(work) / folder
            download(file, digest, package)
            print("Unpacking", flush=True)
            with tarfile.open(package) as outer:
                if inner:
                    member = next(m for m in outer if m.name.endswith(inner))
                    with tarfile.open(fileobj=outer.extractfile(member), mode="r|xz") as archive:
                        unpack(archive, keep, tests)
                else:
                    unpack(outer, keep, tests)
            tests.rename(done)
        print("Tests are in", done)


if __name__ == "__main__":
    main()
