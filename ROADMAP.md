# Roadmap

The first target is single-threaded work on contiguous vectors on the Ryzen 9 9950X3D. Use the [standards guide](docs/README.md) to check each overload. Keep the public functions in `vibes` so they can be measured beside `std` in the same process.

| Stage | Work | Evidence |
| --- | --- | --- |
| 1. Baseline | Run Google Benchmark with GCC and Clang at `-march=native -Ofast` or equivalent, and MSVC at `/O2 /fp:fast /arch:AVX512`. Allow auto-vectorisation throughout. | Within each compiler and pinned CPU, time the same inputs and flags across `std`, the plain loops and `vibes`. Use the faster available baseline for speedup. |
| 2. Storage | Implement a contiguous `vector<T>` with standard allocation, element lifetime management, growth, insertion and erasure. | Compare operation traces with `std::vector`. Exercise aliases during growth, exceptions and move-only elements. |
| 3. Scans | Vectorise integer search, counts, adjacent matches, mismatch, equality and extrema. | Check first and last ties, partial vectors, unaligned ranges and exact ends at guard pages. |
| 4. Writes and arithmetic | Add stable filtering, replacement and the common sequential copy, fill, transform and numeric routines. | Check order, overlap, returned positions, predicate behaviour and accumulation order. |
| 5. Measure and refine | Compare AVX-512 kernels against the optimised baselines. Publish per-compiler medians, regressions and reproduction commands. | Test release, portable and sanitizer builds. Check vectorisation reports and generated instructions. |

The first pass covers stages 1–5. See the [measurements and limitations](bench/README.md) and [build instructions](README.md#build-and-test).

The [hand-written integer sum](include/vibes/detail/accumulate.hpp) is the first arithmetic kernel. It supports signed and unsigned inputs, widening accumulators, masked tails and an aligned main loop on long ranges. The benchmark compares the public iterator API with both `std::accumulate` and an optimised raw-pointer loop. The [sum size sweep](bench/9950x3d-sums.csv) covers 16 KiB through 256 MiB on both CCDs.

For each new kernel, add the standard library benchmark and a plain C++ loop where it offers a different compiler optimisation opportunity. Keep loop and SLP vectorisation enabled. Report regressions alongside wins. Check floating-point semantics separately under strict flags.

## Benchmark policy

- Prioritise GCC and Clang on Linux and MSVC and clang-cl on Windows. MinGW is a secondary compatibility target.
- Align every input and output to 64 bytes and check their addresses before timing. Run deliberately offset inputs and container allocation tests separately.
- Pin a single logical CPU per NUMA node and shared L3 group. Record the CPU, node and cache size. Keep the 96 MiB 3D V-Cache CCD and the 32 MiB CCD separate even when both share one NUMA node.
- Use native measurements for CCD comparisons. Treat virtual CPU placements such as this WSL2 guest as a separate experiment. Never infer a physical CCD from a guest CPU number.

## Next experiments

- Evaluate hand-written integer kernels for `fill`, `inner_product`, binary `transform` and `iota`. Keep the optimised pointer loop in the benchmark and recheck aliasing, accumulation order and generic iterators.
- Extend the working-set sweep to widening sums and multi-input kernels. Separate arithmetic limits from the cost of reading and writing more streams.
- Use the first measurements to choose cutoffs by type and size. Vary match position, selectivity and working set on held-out inputs before using a profile for dispatch.
- Consider a separate floating-point backend, wider predicate support, reverse, partition and sorted searches. Preserve NaN, signed-zero, ordering and comparison-count rules. Add each benchmark before specialising the operation.
- Expand allocator and ranges support where a workload needs it. Compare narrower vectors on the same host and measure any Intel target independently.

Ordered and unordered sets and maps are reserved for a later joint design pass. No associative container implementation is in this phase.
