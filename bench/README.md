# Single-threaded sequence benchmarks

[Throughput and speedup tables](throughput.md) · [Aligned results](9950x3d.csv) · [Sum size sweep](9950x3d-sums.csv) · [Benchmark source](sequence.cpp) · [Plain C++ loops](loops.hpp) · [Roadmap](../ROADMAP.md)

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

The [tables](throughput.md) report logical throughput in decimal GB/s. The CSV gives the work per call in `logical_bytes` and divides it by each median time in nanoseconds to get `baseline_GB_s` and `vibes_GB_s`. The counters count one position per element or pair. A search through the middle counts `n / 2 + 1` positions, a first hit counts one and the two replacements count `2 * n`. For fill and iota we count the destination. Other outputs, extra streams and internal rereads add no credit. This convention compares useful work across implementations even when their memory traffic differs.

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
| Linux under WSL2 | 0 | 0–31 | 96 MiB | 8 | Guest CPU only, physical CCD unknown |

Use the Windows rows for comparisons across CCDs. WSL2 exposes only one virtual cache group. Matching CPU numbers across host and guest give no guarantee of matching physical cores. The CPU lists in this table describe the reference machine. Always inspect the topology on a new host.

On Linux with multiple NUMA nodes the runner uses `numactl --physcpubind` and `--membind` for the CPU and its local memory node. With one node, `taskset` suffices. On Windows the runner supports one processor group and uses a single-CPU process affinity mask. All reference runs have only one memory node.

## Reproduce

Use Python 3.9+, CMake, Ninja, Google Benchmark and the two primary compilers for your OS. The Windows runner targets AVX-512 hardware. Run from the repository root in an x64 Visual Studio developer shell with `cl` and `clang-cl` on PATH. On Linux use `python3` in place of `python`.

```sh
python bench/run.py --list
python bench/run.py --report --out runs/autovec
python bench/table.py runs/autovec/summary.csv

# Regenerate the reference tables, or inspect a different width and size
python bench/table.py bench/9950x3d.csv > bench/throughput.md
python bench/table.py bench/9950x3d.csv --type u8 --n 4099

# Aligned sums on a selected logical CPU
python bench/run.py --cpus 4 --out runs/quick --filter '^accumulate.*/u32/.*/4096/'

# Optional experiments in separate output directories
python bench/run.py --suite sum-sweep
python bench/run.py --suite offset-sums
python bench/run.py --suite append
```

The runner builds and tests both Release configurations before timing the binaries serially. We used `--cpus 4 20` on Windows and `--cpus 8` on WSL2. Another workload occupied guest CPU 4 during early trials, so we repeated both Linux suites on an idle CPU. For a Windows build with sources on a WSL share, use a local Windows directory for `--build-dir`. Set `CMAKE_PREFIX_PATH` to the Google Benchmark install prefix if CMake needs help finding it.

Each case uses seven randomly interleaved repetitions with a 0.01 s minimum wall time per repetition. We use `UseRealTime()` throughout. The native Windows thread CPU clock returned zero for some short samples in a trial run. Keep every implementation in a filter. The [comparison script](compare.py) reads raw JSON samples and writes `summary.csv` in the output directory. It reports median wall-clock nanoseconds per call and median absolute deviation as a percentage of each median. Local raw runs are ignored by Git.

The build directories contain `compile_commands.json`. Enable `--report` for GCC vectorisation diagnostics, Clang loop and SLP remarks and [MSVC vectoriser reports](https://learn.microsoft.com/en-us/cpp/build/reference/qvec-report-auto-vectorizer-reporting-level). These are compile-time reports, so use a fresh build directory to regenerate them. Compilers remain free to choose scalar code, vector instructions or library calls for each baseline.

## What is timed

- The default suite aligns **both inputs and the output to 64 bytes**. Each vector gets extra storage. The harness independently selects and checks each starting address before timing. The original element count is unchanged, so odd lengths still exercise masked tails. Allocations, initialisation and alignment checks occur outside the timed loop.
- The separate `sum-sweep` suite reads progressively larger prefixes of a single 64-byte-aligned `uint32_t` vector, from 16 KiB through 256 MiB. The input contains consecutive integers starting at zero. Each implementation warms the prefix and checks its sum against `n * (n - 1) / 2` modulo 2³² before timing. The [sweep CSV](9950x3d-sums.csv) counts elements in `n`. Divide `4 * n` by median nanoseconds for input throughput in decimal GB/s.
- The optional `offset-sums` suite shifts the sum input by exactly one element from a 64-byte boundary. The separate `append` suite times container construction, optional reservation, sequential pushes and destruction with each container's own allocator. The CSV records the placement of the data in the `alignment` column.
- Input lengths count elements. The standard sizes are 8, 64, 4,096, 4,099 and 1,048,576. The odd size exercises tails. Append tests use 64, 4,096 and 1,048,576.
- The default generator uses `minstd_rand` with seed 1979 and values 1–127. Searches target zero, absent or injected at the first or middle index. Equality and mismatch compare identical, separate buffers. Adjacent search sees distinct consecutive integers.
- The default extrema cases have frequent ties. The `wide` cases draw directly from the generator so recovering the first minimum or last maximum typically scans farther. The combined routine can visit the input up to three times.
- Count, remove-copy and unique-copy cases inject zeros with the indicated frequency, 50% for unique-copy. Threshold predicates test values below 64. `replace_pair` measures two passes, changing zero to 200 and back to restore the next iteration’s input.
- Repeating a fixed input permits cache and branch-predictor learning. These measurements describe repeated calls. Input throughput includes cache hits. It does not measure traffic on the DRAM bus.

## Results

The aligned suite has 235 cases per compiler and placement, 1,410 rows in all. Both systems used Google Benchmark 1.9.1 in Release mode. The counts use the three-decimal speedups in the CSV.

| Compiler | Placement | Above 1.10× | Below 0.90× |
| --- | --- | ---: | ---: |
| GCC 15.2.0 | WSL2 CPU 8 | 116 | 25 |
| Clang 21.1.8 | WSL2 CPU 8 | 115 | 41 |
| MSVC 19.51.36248.0 | Windows 96 MiB CCD | 109 | 75 |
| clang-cl 22.1.3 | Windows 96 MiB CCD | 114 | 49 |
| MSVC 19.51.36248.0 | Windows 32 MiB CCD | 108 | 73 |
| clang-cl 22.1.3 | Windows 32 MiB CCD | 112 | 48 |

### Summing 4,096 integers

Each cell compares `vibes::accumulate` with the faster of `std::accumulate` and the pointer loop. The first two columns are Linux guest measurements. Windows columns identify the physical CCD by L3 size.

| Input → accumulator | GCC | Clang | MSVC 96 MiB | clang-cl 96 MiB | MSVC 32 MiB | clang-cl 32 MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| u8 → u32 | 6.66× | 3.92× | 4.23× | 3.19× | 5.51× | 3.89× |
| u16 → u32 | 1.61× | 1.18× | 1.62× | 1.22× | 1.69× | 1.20× |
| u32 → u32 | 2.43× | 0.99× | 1.46× | 1.04× | 1.48× | 1.01× |
| u32 → u64 | 1.83× | 1.31× | 1.86× | 1.28× | 1.92× | 1.23× |
| u64 → u64 | 2.91× | 1.01× | 1.68× | 1.01× | 1.70× | 1.01× |

On MSVC with the 96 MiB CCD, the 32-bit sum took 24.8 ns versus 36.7 ns for the standard library and 36.2 ns for the pointer loop. The earlier 0.06× result measured a generic iterator loop with uncontrolled alignment. The new comparison changes both the implementation and the benchmark conditions.

### How the sum scales

The [working-set sweep](9950x3d-sums.csv) isolates 32-bit unsigned addition. Each entry is a speedup over the faster auto-vectorised baseline. These are separate runs with a shared allocation and a warm-up pass. The default suite uses fresh inputs per sample, so overlapping sizes can differ.

| Input size | GCC | Clang | MSVC 96 MiB | clang-cl 96 MiB | MSVC 32 MiB | clang-cl 32 MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 KiB | 2.54× | 1.00× | 1.39× | 1.00× | 1.39× | 0.99× |
| 32 KiB | 2.49× | 1.01× | 1.65× | 1.00× | 1.65× | 1.00× |
| 64 KiB | 1.34× | 0.85× | 1.01× | 0.99× | 1.00× | 0.99× |
| 256 KiB | 1.44× | 0.98× | 1.02× | 1.00× | 1.01× | 1.00× |
| 512 KiB | 1.71× | 0.90× | 0.86× | 0.98× | 0.87× | 0.91× |
| 4 MiB | 1.00× | 1.00× | 1.00× | 1.00× | 1.00× | 0.99× |
| 16 MiB | 1.09× | 1.00× | 0.98× | 1.01× | 1.04× | 1.00× |
| 64 MiB | 1.11× | 0.90× | 1.00× | 1.00× | 1.00× | 0.95× |
| 256 MiB | 0.99× | 0.94× | 0.97× | 0.96× | 0.97× | 0.98× |

For small, hot inputs, **independent sums matter**. In both 32-bit baseline loops GCC used one 512-bit accumulator, MSVC used two, and both Clang builds used four. Each dependent add has to wait for the preceding value of its accumulator. Our four independent accumulators let the CPU work on other cache lines during that wait. Clang already exploits that opportunity in the baseline.

For larger inputs, **the cost of reading the same bytes dominates**. At 4 MiB both loops are within about 1% on every configuration. That input fits in either L3. At 64 MiB the MSVC kernel reads 159 GB/s on the 96 MiB CCD and 81 GB/s on the 32 MiB CCD. The corresponding baselines read 160 and 82 GB/s. The working set fits in just the larger L3. The pattern is consistent with a limit on data delivery. Clock speeds, scheduling, physical page placement and other traffic can also affect the timings.

The type matters too. At 1,048,576 elements the byte-to-32-bit sum still wins by 3.02× on GCC and 1.77× on Clang. It reads only 1 MiB and uses `vpsadbw` to sum byte groups, avoiding much of the widening work in the baselines.

### What changed during tuning

The following experiments used the 9950X3D. They explain choices in the [integer kernel](../include/vibes/detail/accumulate.hpp). They are separate from the published baseline comparisons.

**Dependency chains.** We varied the number of independent AVX-512 sums over whole aligned blocks with GCC on WSL2 CPU 8. Each of seven repetitions read 512 MiB by repeating the selected range. The table gives median user-mode cycles per 64-byte line for these experimental loops. Changing the number of accumulators also changes the amount of loop bookkeeping per line.

| Input | 1 accumulator | 2 accumulators | 4 accumulators | 8 accumulators |
| --- | ---: | ---: | ---: | ---: |
| 16 KiB | 1.44 | 0.76 | 0.58 | 0.57 |
| 256 KiB | 1.98 | 1.36 | 1.36 | 1.37 |
| 4 MiB | 2.57 | 2.59 | 2.36 | 2.56 |
| 256 MiB | 6.85 | 6.73 | 6.59 | 6.25 |

Four chains captured most of the benefit. In a separate comparison within that run, at 4 MiB the public kernel retired 2.75 instructions per line versus 4.00 for `std::accumulate`, yet took 2.43 cycles per line versus 2.51. Prefetching every line 2 or 4 KiB ahead helped some 4 MiB trials but hurt smaller and 256 MiB cases, so the kernel leaves prefetching to the CPU.

- **Excess unrolling.** Clang generated 32 full-width loads per branch over just four independent sums. We tried unroll factors of 1, 2, 4 and 8. Limiting the four-load loop to two copies improved the 256 KiB clang-cl sum from 1,557 ns to 1,059 ns on the 96 MiB CCD and from 1,515 ns to 1,016 ns on the 32 MiB CCD. The speedup went from 0.68× to about 1.00× on both. The timings isolate the effect of this code change. They do not identify a specific internal CPU mechanism.
- **Short sums.** Initialising four chains and reducing them cost too much for a few blocks. A direct path through four blocks reduced the 64-element GCC kernel from 1.68 ns to 0.66 ns in the aligned trial.
- **Split loads.** Starting one element past a 64-byte boundary made every 512-bit load cross a cache line. At 4,096 elements the GCC trial fell from 47.6 ns to 26.0 ns after using one masked prefix to align the long loop. The aligned timings were 25.1 and 25.3 ns. The default comparisons always use aligned addresses.
- **Remaining losses.** In the sweep, Clang reaches 0.85× at 64 KiB, and MSVC reaches 0.86× and 0.87× at 512 KiB. At 256 MiB the tuned sum trails the fastest baseline on every configuration. Small differences can fall within the variation reported in the CSV.

### Other algorithms

The [full tables](throughput.md) give throughput and speedup for all 26 measured 32-bit cases at 4,096 and 1,048,576 elements. Filtering shows the largest gains. On the million-element inputs, `remove_copy` with 50% removed reached 42.75–43.59× on Linux and 2.02–2.54× on Windows. The Microsoft STL baseline processed about 28–29 GB/s versus 1.6–1.7 GB/s for the faster Linux baselines. Both platforms used the same AVX-512 compaction algorithm in `vibes`.

More work per element does not guarantee a win. At the same length, `minmax_element` on wide values reached 3.30× on GCC and 4.09× on Clang, but 0.92× on MSVC on the 96 MiB CCD. `minmax_element` combines a compiler-vectorisable reduction with hand-written scans to recover the required indices. MSVC's generic `fill`, `inner_product` and binary `transform` still have large regressions.

### Smallest and largest element

`min_element` and `max_element` first left the reduction to the compiler and only searched for the position by hand. GCC vectorises that loop with a single running minimum, so each vector waits for the previous one. The current kernel keeps four, reads ranges of 16 KiB and more once in 8 KiB blocks, and searches for the position only in the block that improved last. The tables above predate it.

[extrema.cpp](extrema.cpp) times `min_element` for all eight integer types, 1 element to 256 MiB, eight data orders and minimum positions, aligned and one element off. [Every case](9950x3d-min-element.csv) is recorded for two separate rounds on WSL2 CPU 12 with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. A case counts as faster or slower when both rounds differ from the plain loop by more than 5%.

| Ranges | Compiler | Cases | Faster | Slower | Geometric mean over the plain loop |
| --- | --- | ---: | ---: | ---: | ---: |
| One vector or more | GCC | 1,864 | 1,784 | 8 | 1.88× |
| One vector or more | Clang | 1,864 | 1,646 | 18 | 3.34× |
| Below one vector | GCC | 256 | 65 | 49 | 1.04× |
| Below one vector | Clang | 256 | 69 | 12 | 1.05× |

- **Clang gains little when the minimum comes early.** It leaves the plain loop's position search scalar, which costs nothing if the search stops at once. For those orders the mean is 1.02–1.19× from 4 KiB to 1 MiB. The large Clang means come from minima further in.
- **Slower cases of one vector or more** all start one element off alignment. They reach 0.89× at 96 bytes and 0.92× at 2 KiB with GCC, and 0.92× between 2 and 32 KiB with Clang.
- **Below one vector** the code still calls `std::min_element`, at worst 0.66× the plain loop, or 0.7 ns slower.
- **Against the previous version** GCC is slower in 9 cases, down to 0.88×, and Clang in 34. Of those, 32 are exactly 64 bytes of 8-bit values, 1.4 ns instead of 1.1.
- The 8 KiB block was chosen from 4, 8, 16 and 32 KiB by the whole matrix, on this machine only.

### Sorting

[`vibes::sort`](../include/vibes/detail/sort.hpp) is a first version of vqsort, written from [the paper](https://arxiv.org/abs/2205.05982) and not tuned further. [sort.cpp](sort.cpp) times it against `std::sort` for five key types, 2 to 16,777,216 keys and six input orders. [Every case](9950x3d-sort.csv) is recorded for two rounds on WSL2 CPU 12 with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. Copying the input back between runs is not timed.

Each cell gives the geometric mean speedup over `std::sort`, GCC then Clang. A case counts as faster or slower when both rounds differ by more than 5%.

| Keys | Random | Few distinct | All equal | Ascending | Descending | 1% swapped |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2–16 | 0.32 / 0.36 | 0.31 / 0.35 | 0.03 / 0.05 | 0.03 / 0.05 | 0.13 / 0.15 | 0.03 / 0.05 |
| 24–64 | 5.20 / 5.39 | 4.73 / 4.91 | 0.31 / 0.32 | 0.43 / 0.42 | 0.38 / 0.48 | 0.45 / 0.45 |
| 96–256 | 16.7 / 16.9 | 10.9 / 11.4 | 1.71 / 1.82 | 1.51 / 1.57 | 1.24 / 1.43 | 1.76 / 1.84 |
| 257–1,024 | 15.0 / 15.3 | 7.95 / 8.54 | 7.24 / 10.2 | 1.53 / 1.57 | 1.17 / 1.33 | 1.71 / 1.75 |
| 4,096 and up | 17.1 / 18.1 | 20.5 / 28.9 | 16.6 / 31.4 | 2.17 / 2.26 | 1.60 / 1.75 | 2.43 / 2.56 |

Of 694 cases, 374 are faster and 290 slower with GCC, and 387 and 285 with Clang.

- **Short inputs lose badly.** Two 32-bit keys take about 75 ns instead of 3–5. The base case always runs the full 16-row network through a buffer, so its cost is nearly the same for any 2 to 16 keys. Random input breaks even at about 16 keys, already ordered input at about 96.
- **Ordered input gains little.** `std::sort` predicts its branches well there, and this version does not look for existing order. Descending 64-bit integers are slower than `std::sort` at several sizes with GCC, down to 0.60× at 384 keys and still 0.88–0.90× at 1,048,576.
- **64-bit keys gain about half as much** as 16- and 32-bit keys. On random input of 4,096 keys and up they reach about 10–13×, against 20–28×.
- **Crossing 256 keys costs a partition.** At 257 random 32-bit keys the time per key doubles from 0.57 to 1.22 ns with GCC. For 64-bit keys the same step comes after 128.

### Why filtering speedups vary

In the aligned run, `copy_if` retained about half of 1,048,576 integers. The [AVX-512 kernel](../include/vibes/detail/simd.hpp) compares 16 values at once, compresses the selected lanes into the output and advances by the population count of the mask. Its 36–44× gain depends heavily on the order of the matches.

We checked this separately on WSL2 CPU 8 using the same compiler flags, seed, predicate and 64-byte alignment. We placed all retained values first, preserving their order, and all rejected values last. Both arrangements produce exactly the same output. We checked the output and returned iterator, warmed each input and timed seven repetitions with the implementations shuffled. These measurements used separate non-inlined functions and Linux user-mode performance counters, so their times differ from the main Google Benchmark run.

| Compiler | Match order | Faster baseline GB/s | vibes GB/s | Speedup | Baseline branch misses per 1,000 inputs |
| --- | --- | ---: | ---: | ---: | ---: |
| GCC | Random | 1.63 | 66.69 | 40.84× | 498.79 |
| GCC | Grouped | 18.84 | 69.05 | 3.66× | 0.01 |
| Clang | Random | 1.61 | 67.92 | 42.16× | 497.38 |
| Clang | Grouped | 20.71 | 70.95 | 3.43× | 0.03 |

Grouping primarily helped the baselines. We also tested a branchless loop that writes every candidate and only increments the output pointer for matches. On random input `vibes` was 4.65× faster than this loop on GCC and 4.40× on Clang. That control needs a scratch buffer with room for rejected stores and can modify a position beyond the returned range. We excluded it from the standard algorithm comparison.
