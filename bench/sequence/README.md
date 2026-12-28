# Sequential algorithms

Compile as C++20 with a consistent ISA across translation units. Set `VIBES_DISABLE_SIMD` for scalar code. The SIMD path needs AVX-512F, BW and POPCNT. Input may be unaligned, and constant evaluation uses the scalar path.

```cpp
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>

std::vector<unsigned> a(4099), b(a.size());
vibes::iota(a.begin(), a.end(), 0u);
auto end = vibes::copy_if(a.begin(), a.end(), b.begin(), vibes::less_than{64u});
vibes::inclusive_scan(b.begin(), end, b.begin());
```

## Current coverage

| Operation | Accelerated cases |
| --- | --- |
| `find`, `count`, predicate scans, `all_of`, `any_of`, `none_of`, `is_partitioned` | Contiguous 8/16/32/64-bit integers. Use `vibes::equal_to{value}` or `vibes::less_than{value}` for known predicates |
| `equal`, `mismatch`, `adjacent_find`, `lexicographical_compare`, `is_sorted[_until]`, extrema | Integer ranges with standard comparisons. Sortedness checks support both directions |
| Filtering, removal, `unique[_copy]`, `partition_copy` | Stable compression. 8/16-bit lanes require VBMI2 |
| Replacement, `fill[_n]`, `iota`, `reverse[_copy]`, `swap_ranges` | Integer blocks with scalar or masked tails |
| Binary `transform` | Matching integer types and standard plus, minus or bitwise operations. Multiplication for 32-bit and, with DQ, 64-bit inputs |
| `accumulate`, `reduce` | Integer addition. `accumulate` also handles widening sums |
| `inner_product`, binary `transform_reduce` | Matching 32-bit integers or 64-bit with DQ, plus and multiply |
| `partial_sum`, `inclusive_scan`, `exclusive_scan`, `adjacent_difference` | Matching 32/64-bit integer inputs and outputs, plus or minus as appropriate. Exact in-place operation supported |
| `sort` | See the [sort benchmarks](../sort/README.md) |

Other types, custom operations and non-contiguous iterators use scalar loops or the standard library. The remaining classic C++20 algorithm names are imported from the host library. Custom algorithms currently omit execution policies and ranges overloads. This is work in progress in the [conformance tracker](../../conformance/README.md).

## Where the standard library is faster

One run of 1 to 100,000 elements with GCC 15.2 and Clang 21.1.8 on a Ryzen 9 9950X3D found these cases. From 17 elements on, filtering, scans, extrema, sortedness and adjacent differences were nearly always faster than both the standard algorithm and a plain loop. For filtering, both of those branch on every element. A loop without a branch has not been timed yet, so don't read the large gains on random input as gains over the best simple code. [All timings](results/9950x3d.csv) are medians of five repetitions.

- **Up to 15 elements** many operations are slower, usually by less than 1 ns. The worst was `minmax_element` on one element with Clang, at 5 times.
- **`find` when the first element matches**: up to 50% slower for 32-bit integers, and about 20% for short ranges of 8-bit integers with GCC.
- **17 to 100 elements of 32 bits with GCC**: `equal` 26% to 56%, `mismatch` 23% to 89% and `inner_product` 30% to 57% slower.
- **17 to 100 elements of 32 bits with Clang**: `accumulate` up to 43%, `replace` up to 24%, and `transform` and `reverse_copy` 26% slower at some lengths.
- **8-bit integers with GCC**: `equal` 12% to 25% slower from 4 to 100 elements, and `mismatch` 53% slower at 64.
- **Longer ranges**: with GCC `reverse_copy` 19% slower at 100,000 elements, `replace` 12% at 100,000 and `replace_copy_if` 17% at 1,000. With Clang `replace` 21% and `iota` 18% slower at 1,000.

## Reproduce

From the repository root, with Google Benchmark 1.9.1 available to CMake, build once outside the timed interval.

```sh
for pair in gcc:g++ clang:clang++; do
  build="build-seq/${pair%:*}"
  cmake -S tests/sequence -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_COMPILER="${pair#*:}" -DVIBES_BUILD_BENCHMARKS=ON
  cmake --build "$build" && ctest --test-dir "$build" --output-on-failure
done
python3 bench/sequence/run.py --list
flock /tmp/stl-vibes-bench.lock python3 bench/sequence/run.py --built --build-dir build-seq \
  --filter '^(inclusive_scan|exclusive_scan|inner_product|iota|adjacent_difference|reverse_copy|transform_plus|fill|copy_if_half|partition_copy_half|replace_copy_if_half|is_sorted_until|accumulate)/u32/.*/4096/' --out runs/seq
python3 bench/sequence/table.py runs/seq/summary.csv --n 4096
```

The runner can also configure and build both compilers if `--built` is omitted. On Windows, use an x64 Visual Studio developer environment with Ninja, Python and clang-cl. For a shared WSL host, invoke the native Python runner from WSL under the same lock. Use `--list` to see the physical L3 groups. WSL guest CPU numbers alone cannot select a physical CCD reliably.

Each compiler uses the same optimisation settings for every implementation, including autovectorisation. The primary metric is the ratio of median times against the faster of the plain loop and the standard algorithm where both exist. The table counts logical bytes per visited input position. The default inputs are 64-byte aligned. `--suite offset-sums` explicitly tests one-element offsets. Seven repetitions are randomly interleaved. The runner retries whole sweeps on excess load. Keep the scope of each filter short enough to find a quiet window.
