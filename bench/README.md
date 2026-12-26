# Single-threaded sequence benchmarks

[Roadmap](../ROADMAP.md) · [Benchmark source](sequence.cpp) · [Plain C++ loops](loops.hpp) · [All measured cases](9950x3d.csv)

## What counts as a speedup

**Compare within one compiler and one CPU.** The standard library, plain loops and `vibes` are compiled in the same translation unit. All have auto-vectorisation enabled. There is no forced scalar baseline.

| Primary compiler | Target and benchmark flags | Standard library |
| --- | --- | --- |
| GCC on Linux | `-march=native -mprefer-vector-width=512 -Ofast -ftree-vectorize` | libstdc++ |
| Clang on Linux | `-march=native -mprefer-vector-width=512 -O3 -ffast-math -fvectorize -fslp-vectorize` | libstdc++ |
| MSVC on Windows | `/arch:AVX512 /O2 /fp:fast` | Microsoft STL |
| clang-cl on Windows | Same optimisation flags as Linux Clang passed with `/clang:` | Microsoft STL |

Clang 21 recommended `-O3 -ffast-math` when invoked with `-Ofast`. Both spellings produced identical benchmark object code in a local check. Fast-math is private to the integer benchmark. Consumers and correctness tests retain their own floating-point settings. MinGW is a secondary compatibility target.

For sums, scans and filters, **speedup = min(median std time, median loop time) / median vibes time**. The plain loops use ordinary C++ without intrinsics or vectorisation directives. For example, the extrema loops reduce values and then recover the required first or last index.

Copy, fill, replace, transform, inner product and iota use the optimised standard library as their sole baseline. The [CSV](9950x3d.csv) names the winning baseline and gives the individual `vs_std` and `vs_loop` ratios. A value below 1 means the baseline was faster. Choosing the faster of two medians can favour the baseline when timings are very close.

## What the sum measures

The three timed implementations all receive iterators into `std::vector` storage with the same alignment, values and initial sum of zero.

| CSV column | Implementation |
| --- | --- |
| `std_ns` | `std::accumulate` with each compiler's standard library |
| `loop_ns` | A [plain loop](loops.hpp) that unwraps the iterators with `std::to_address` so the compiler sees a pointer increment |
| `vibes_ns` | The [public iterator API](../include/vibes/numeric.hpp) dispatching to the [hand-written AVX-512 sum](../include/vibes/detail/accumulate.hpp) for at least 64 bytes |

`accumulate` uses a 32-bit unsigned accumulator for 8-, 16- and 32-bit inputs, and a 64-bit unsigned accumulator for 64-bit inputs. `accumulate_u64` tests widening 32-bit inputs to 64 bits. The 8-element rows for 8-, 16- and 32-bit inputs exercise the short scalar fallback.

## Placement on the Ryzen 9 9950X3D

The [runner](run.py) enumerates **NUMA nodes and L3 sharing groups separately**. It selects one allowed logical CPU per intersection, pins the benchmark process, and verifies its affinity before allocating inputs. The Windows host exposed the following [cache and processor masks](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-system_logical_processor_information).

| System | NUMA node | Logical CPUs | Reported L3 | Pin | Interpretation |
| --- | ---: | --- | ---: | ---: | --- |
| Windows x64 | 0 | 0–15 | 96 MiB | 4 | 3D V-Cache CCD |
| Windows x64 | 0 | 16–31 | 32 MiB | 20 | Standard CCD |
| Linux under WSL2 | 0 | 0–31 | 96 MiB | 4 | Guest CPU only, physical CCD unknown |

Use the Windows rows for comparisons across CCDs. WSL2 exposes only one virtual cache group. Matching CPU numbers across host and guest give no guarantee of matching physical cores. The CPU lists in this table describe the reference machine. Always inspect the topology on a new host.

On Linux with multiple NUMA nodes the runner uses `numactl --physcpubind` and `--membind` for the CPU and its local memory node. With one node, `taskset` suffices. On Windows the runner supports one processor group and uses a single-CPU process affinity mask. All reference runs have only one memory node.

## Reproduce

Use Python 3.9+, CMake, Ninja, Google Benchmark and the two primary compilers for your OS. The Windows runner targets AVX-512 hardware. Run from the repository root in an x64 Visual Studio developer shell with `cl` and `clang-cl` on PATH. On Linux use `python3` in place of `python`.

```sh
python bench/run.py --list
python bench/run.py --report --out runs/autovec

# Aligned sums on a selected logical CPU
python bench/run.py --cpus 4 --out runs/quick --filter '^accumulate.*/u32/.*/4096/'

# Optional experiments in separate output directories
python bench/run.py --suite offset-sums
python bench/run.py --suite append
```

The runner builds and tests both Release configurations before timing the binaries serially. Use `--cpus 4 20` to choose specific CPUs if both are available. For a Windows build with sources on a WSL share, use a local Windows directory for `--build-dir`. Set `CMAKE_PREFIX_PATH` to the Google Benchmark install prefix if CMake needs help finding it.

Each case uses seven randomly interleaved repetitions with a 0.01 s minimum wall time per repetition. We use `UseRealTime()` throughout. The native Windows thread CPU clock returned zero for some short samples in a trial run. Keep every implementation in a filter. The [comparison script](compare.py) reads raw JSON samples and writes `summary.csv` in the output directory. It reports median wall-clock nanoseconds per call and median absolute deviation as a percentage of each median. Local raw runs are ignored by Git.

The build directories contain `compile_commands.json`. Enable `--report` for GCC vectorisation diagnostics, Clang loop and SLP remarks and [MSVC vectoriser reports](https://learn.microsoft.com/en-us/cpp/build/reference/qvec-report-auto-vectorizer-reporting-level). These are compile-time reports, so use a fresh build directory to regenerate them. Compilers remain free to choose scalar code, vector instructions or library calls for each baseline.

## What is timed

- The default suite aligns **both inputs and the output to 64 bytes**. Each vector gets extra storage. The harness independently selects and checks each starting address before timing. The original element count is unchanged, so odd lengths still exercise masked tails. Allocations, initialisation and alignment checks occur outside the timed loop.
- The optional `offset-sums` suite shifts the sum input by exactly one element from a 64-byte boundary. The separate `append` suite times container construction, optional reservation, sequential pushes and destruction with each container's own allocator. The CSV records the placement of the data in the `alignment` column.
- Input lengths count elements. The standard sizes are 8, 64, 4,096, 4,099 and 1,048,576. The odd size exercises tails. Append tests use 64, 4,096 and 1,048,576.
- The default generator uses `minstd_rand` with seed 1979 and values 1–127. Searches target zero, absent or injected at the first or middle index. Equality and mismatch compare identical, separate buffers. Adjacent search sees distinct consecutive integers.
- The default extrema cases have frequent ties. The `wide` cases draw directly from the generator so recovering the first minimum or last maximum typically scans farther. The combined routine can visit the input up to three times.
- Count, remove-copy and unique-copy cases inject zeros with the indicated frequency, 50% for unique-copy. Threshold predicates test values below 64. `replace_pair` measures two passes, changing zero to 200 and back to restore the next iteration’s input.
- Repeating a fixed input permits cache and branch-predictor learning. These measurements describe warm, repeated calls. A 4 MiB vector can fit in the exposed last-level cache. Use separate experiments for streaming DRAM, mixed query distributions or end-to-end workloads.

## Results

The reference run used Google Benchmark 1.9.1 built in Release mode on both systems. There are 221 cases per compiler and placement, 1,326 rows in total. The counts below use the three-decimal speedups in the CSV.

| Compiler | Placement | Above 1.10× | Below 0.90× |
| --- | --- | ---: | ---: |
| GCC 15.2.0 | WSL2 CPU 4 | 103 | 32 |
| Clang 21.1.8 | WSL2 CPU 4 | 101 | 47 |
| MSVC 19.51.36248 | Windows 96 MiB CCD | 101 | 70 |
| clang-cl 22.1.3 | Windows 96 MiB CCD | 105 | 52 |
| MSVC 19.51.36248 | Windows 32 MiB CCD | 101 | 71 |
| clang-cl 22.1.3 | Windows 32 MiB CCD | 103 | 54 |

### Selected cases with 4,096 unsigned 32-bit integers

Each cell is a speedup over the faster available baseline on that CPU. The first two columns are Linux guest measurements. The four Windows columns identify the physical CCD by L3 size.

| Operation | GCC | Clang | MSVC 96 MiB | clang-cl 96 MiB | MSVC 32 MiB | clang-cl 32 MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `find`, absent | 1.49× | 10.89× | 1.40× | 1.68× | 1.50× | 1.67× |
| `count`, 50% matches | 2.89× | 1.78× | 1.41× | 1.82× | 1.45× | 1.83× |
| `copy_if`, about half retained | 4.40× | 4.38× | 4.03× | 4.86× | 4.04× | 4.79× |
| `mismatch`, identical | 8.26× | 7.99× | 1.16× | 1.25× | 1.14× | 1.61× |
| `minmax_element`, wide values | 3.83× | 6.89× | 1.31× | 1.39× | 1.32× | 1.40× |
| `equal`, identical | 1.20× | 0.76× | 1.15× | 1.01× | 1.10× | 0.96× |
| `fill` | 1.00× | 1.00× | 0.07× | 0.99× | 0.07× | 1.00× |
| `inner_product` | 1.01× | 1.02× | 0.07× | 1.02× | 0.07× | 1.00× |
| `accumulate` | 1.02× | 0.99× | 0.06× | 1.00× | 0.06× | 1.00× |
| `transform`, addition | 1.25× | 1.04× | 0.11× | 1.01× | 0.10× | 0.74× |

- **A plain loop can change the conclusion.** On the 96 MiB CCD, MSVC took 5,888 ns for `std::copy_if`, 866 ns for the plain loop and 215 ns for `vibes::copy_if`. The 4.03× speedup uses the loop. The direct comparison with `std` gives 27.43×.
- **MSVC arithmetic needs attention.** On the same CCD, `std::accumulate` took 47 ns and `vibes::accumulate` took 771 ns. MSVC reported vectorisation in the standard numeric header. The generic `vibes` arithmetic loops received no such report. This regression appears on both CCDs.
- **Cache size needs a separate experiment.** Even three 8 MiB buffers fit in the smaller L3. Clock frequency, OS scheduling and run-to-run variation were uncontrolled. These timings do not establish the advantage of extra cache capacity.
