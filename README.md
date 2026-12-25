# vibes-stl

A working research repository for profile-guided data structure specialization. The first three cases use SciPy CSR sorting, Dijkstra queues and Zopfli's longest-match cache. Training, randomized evaluation and correctness checks are separated. The [research report](REPORT.md) includes unsuccessful transfers and simpler alternatives.

**Start with [the findings](REPORT.md), [the running log](RESEARCH_LOG.md) or [the measured data](results/9950x3d/combined.csv).** For the experiment design see [the protocol](docs/PROTOCOL.md), [data and attribution](docs/SOURCES.md) and [related work](docs/RELATED_WORK.md).

![Comparison of profile-guided policies with alternative baselines](results/9950x3d/baselines.svg)

## Build and run

Use 64-bit Python 3.11–3.13, CMake 3.20+, Ninja and a C++20 toolchain. GCC 13 is the tested compiler. On Windows, put MinGW-w64 GCC and its runtime DLLs on PATH. Use a short checkout path if the Windows toolchain limits path lengths. The repository vendors the upstream kernel sources. Once the Python wheels are installed, the included cache allows the entire experiment to run offline.

**Windows PowerShell**

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install --only-binary=:all: -r requirements.txt
.\.venv\Scripts\python.exe tools/reproduce.py
.\.venv\Scripts\python.exe lab/machine.py
```

**Linux**

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install --only-binary=:all: -r requirements.txt
python tools/reproduce.py
python lab/machine.py
```

The default command performs a native build, runs the C++ and Python differential tests, and measures a small synthetic suite using no external datasets. It prints a run folder under `runs/`. The rest of the commands assume an activated virtual environment. In PowerShell, using `.\.venv\Scripts\python.exe` in place of `python` also works.

### Repeat the full study

```sh
python lab/data.py
python tools/reproduce.py --full --pgo --pair 4 20 --out runs/replication
python tools/figure.py runs/replication
```

- The full command uses the recorded nine rounds, two warmups and four order seeds. CPUs 4 and 20 are the measured machine's choices. Pick two available logical CPUs in separate L3 groups using the topology output on another machine. Use `--cpu N` for one run or omit affinity for a functional check. The figure expects two L3 groups, the full workload set and AVX-512 measurements.
- The ZIP includes the SHA-256-locked `cache/` directory. A Git-only checkout omits these 68,725,674 bytes. Use `python lab/data.py --fetch` to populate it or add `--fetch` to the full driver. Fetching requires internet access. You can point both commands at another `--cache PATH`. Missing or changed inputs cause an error. Cached verified files are reused.
- Omit `--pgo` for a standard build. GCC PGO uses a fresh training directory per invocation. Use `--scalar` to force the portable implementation. Avoid reusing a nonempty result directory. Machine-specific binaries and build trees are excluded from the archive.
- To run a single case after a regular build use `python lab/run.py --build build --suite graph --cpu 4 --out runs/graph-only`. Other suite names are `sparse`, `compression` and `kernels`. The latter runs both C++ experiments. Add `--synthetic` to skip real inputs.
- The code has been executed on the Windows host, including scalar, AVX-512, PGO and undefined-behavior trap builds. Linux support is supplied for replication and has not been exercised on this host.

### Audit the recorded data without benchmarking

```sh
python tools/verify_results.py results/9950x3d
python tools/aggregate.py results/9950x3d
python tools/figure.py results/9950x3d
```

The first command checks the archived evidence in a temporary directory, including the paired summaries, figure, CPU assignments and output hashes. The last two intentionally regenerate the corresponding files. For an extra comparison within one session use `python lab/measure.py results/9950x3d/vcache-a --against online`. This writes a new CSV using the selected denominator.

| Artifact | Meaning |
|---|---|
| `results/9950x3d/combined.csv` | All primary methods and additional paired comparisons, 18 ratios per CPU |
| `{vcache,standard}-{a,b}/raw.csv` | One row per timed call with input identifier, randomized position, nanoseconds and thread-cycle delta |
| `summary.csv` | Per-session median, median absolute deviation and paired quartiles |
| `profiles.json` | Separate training and evaluation observations, frozen choices, overheads, counters and stream hashes |
| `environment.json` | Versions, build flags, CPU topology, affinity, seeds, binary fingerprints and process peak |
| `training/` | Instrumented GCC training metadata and semantic profiles. Its timing CSV intentionally contains no evaluation rows |
| `zopfli_before_fix.json` | Output hashes from the eight-slot reference before its portability fix |

### Native development loop

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 8
ctest --test-dir build --output-on-failure
python tests/differential.py --build build
```

`tools/patch_sources.py` generates an overload in `build/generated/sparse/csr.h` and separate Zopfli sources during CMake configuration. [C++ policies](src/sparse.cpp) execute inside the original CSR row loop. The installed SciPy wheel stays unchanged. The Python process temporarily rebinds one internal dispatcher for this controlled single-threaded experiment. The wrapper accepts trusted int32/float64 CSR only. This is research code, with no drop-in STL or SciPy API guarantee.

For GCC without the sanitizer runtime libraries, use the same test commands with a separate build directory.

```sh
cmake -S . -B build-trap -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DV_TRAP=ON
cmake --build build-trap --parallel 8
ctest --test-dir build-trap --output-on-failure
python tests/differential.py --build build-trap
```

On Linux with GCC runtimes, configure `-DV_SANITIZE=ON` instead for ASan and UBSan. To load the instrumented shared libraries into an ordinary Python process, run the tests with the matching runtime preloaded, for example

```sh
LD_PRELOAD="$(gcc -print-file-name=libasan.so)" ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 python tests/differential.py --build build-san
```

The [tests](tests/) cover adversarial queue ordering, random graphs against a Python integer oracle, malformed permutation tables, bit-exact key/value pairing, duplicate indices and compressed byte equality. Performance runs additionally compare every measured answer with the relevant application oracle.

## Adding a case

Keep collection specific to the workload. Use `Lab.profile` for compact trace summaries and `Lab.bench` for balanced timing blocks. The latter accepts a preparation function returning a zero-argument timed callable and a separate output checker. Add the training-only branch before constructing evaluation inputs, define a cheap control that consumes no training data and document the failure path. Never train the offline choice from the evaluation timing table.

The project started from a written specification. Neither the prior archive nor the Python prototype was available for inspection. The numbers here describe an independent implementation. No remote repository was created or published.
