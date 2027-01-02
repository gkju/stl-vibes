# Sequential algorithms

Compile as C++20 with a consistent ISA across translation units. Set `VIBES_DISABLE_SIMD` for scalar code. The widest paths need AVX-512F, BW, VL and POPCNT. Some algorithms, including binary searches, also use AVX2. Input may be unaligned, and constant evaluation uses the scalar path.

```cpp
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>

std::vector<unsigned> a(4099), b(a.size());
vibes::iota(a.begin(), a.end(), 0u);
auto end = vibes::copy_if(a.begin(), a.end(), b.begin(), vibes::less_than{64u});
vibes::inclusive_scan(b.begin(), end, b.begin());
```

## Current coverage

The [inventory check](../../tests/sequence/coverage.py) compares [compiled examples](../../tests/sequence/coverage.cpp) with the live function names in [api.csv](../../conformance/api.csv). For C++20 it checks 89 classic algorithms, 14 numeric functions, 85 ranges algorithms and the 74 names with execution policies. Each example checks the result type against the host library where possible. CTest also runs differential tests over data sizes, types, alignments, ties, projections, aliasing and tails.

These counts describe public names. The [conformance tracker](../../conformance/README.md) keeps the stricter overload, complexity and exception guarantees separate. A name can still need work after a representative call passes.

### Handwritten SIMD paths

The table describes AVX-512 builds. With AVX2 only, [fewer have vector code](../levels/README.md). It covers ordinary calls without an execution policy. The inputs must be contiguous. Unless stated otherwise, input and output element types must match. Known predicates are `vibes::equal_to{value}` and `vibes::less_than{value}`. "Any predicate" includes lambdas.

| Operation | Accelerated cases |
| --- | --- |
| `find`, `count`, predicate scans, `all_of`, `any_of`, `none_of`, `is_partitioned` | 8/16/32/64-bit integers, `float` and `double`. Floating comparisons preserve equal signed zeros and unordered NaNs. `find` and `count` take keys of other arithmetic types, and `vector<bool>` with libstdc++. `find` also runs backwards on reverse iterators, which `ranges::find_last` uses. `count_if` takes any predicate on 8/16-bit elements |
| `search`, `find_end`, `search_n`, `find_first_of` | Default equality on the same types. Subsequence search screens both ends, then verifies candidates. `find_first_of` compares up to 32 needles, and tests bytes against a set of any size with VBMI |
| `mismatch`, `adjacent_find`, `is_sorted[_until]` | Integers and floating point. Sortedness checks support both directions |
| `equal` | Floating point and `vector<bool>`. Integers use the library, which calls `memcmp` |
| `min_element`, `max_element`, `minmax_element`, lexicographic comparisons | Integers and floating point, including NaN and zeros of both signs. Extrema preserve first minimum, first maximum and the last maximum for `minmax_element`. On ranges with a NaN, which the standard does not define, `min_element` and `max_element` still agree with libstdc++, but `minmax_element` may not. Unsigned bytes compare with the host's `memcmp`. `ranges::min`, `max` and `minmax` use the same code |
| `lower_bound`, `upper_bound`, `equal_range`, `binary_search`, `partition_point` | Binary search over integers and floating point. The bounds finish with a masked vector on AVX-512 and overlapping vectors on AVX2 when there are enough elements. They also take keys of other types if the order keeps its meaning. Use `vibes::less_than` for `partition_point` |
| Filtering, removal, `unique[_copy]`, `partition_copy` | Stable compression of integers and floating point under any predicate, and removal of values of other types. 8/16-bit lanes require VBMI2 |
| `partition`, `stable_partition` | Any predicate. If it throws, elements may be lost or repeated, where `std::partition` keeps them all. A two-ended partitioner works in place, and the stable version keeps the rejected stream in scratch space. Up to two vectors are partitioned in registers |
| Replacement, `fill[_n]`, `reverse[_copy]`, `swap_ranges`, `rotate` | Integer and floating-point blocks. `fill` starts at 256 bytes and leaves 8-bit elements to the host. Large rotations reuse reversal, equal halves use a swap |
| `merge`, `inplace_merge`, `includes`, sorted set operations | 32/64-bit integers and floating point, ascending and descending. Zeros of either sign go through the host, which keeps their order. Merge uses bitonic networks, and runs two or four parts of a longer merge side by side so that they do not wait for each other. Intersection, difference and inclusion can use VP2INTERSECT. Repeated keys in overlapping blocks switch to the host multiset logic. Without VP2INTERSECT, overlapping difference uses the host. Set operations also use it from the first block with NaN on, and for short floating-point inputs |
| `sort`, `stable_sort`, `nth_element`, `partial_sort[_copy]`, `is_heap[_until]` | Selection reuses [sort](../sort/README.md) partitioning with a work limit. Stable sorting accelerates integers, and floating point unless it holds zeros of both signs. Partial sort copy uses the full sort path if all keys fit. Heap checks compare 32/64-bit integer children with permuted parents |
| Unary and binary `transform` | Identity, negation, plus, minus and multiplication on integers and floating point. Also integer bitwise operations. Integer multiply needs 32-bit lanes or 64-bit lanes with DQ |
| `iota`, `accumulate`, `reduce` | Integer generation, on 32/64-bit elements from 256 bytes on, and integer sums, including widening `accumulate`. Also 32/64-bit integer AND, OR and XOR. `reduce` takes any operation on floating point |
| `inner_product`, `transform_reduce` | Integer products run in a plain loop, which the compilers vectorise. Unary reductions combine a known integer transform with sum or bitwise reduction. On floating point `transform_reduce` takes any operations. `inner_product` stays with the host |
| `partial_sum`, inclusive and exclusive scans and their transform forms, `adjacent_difference` | Sums and adjacent subtraction on all integer widths and floating point, and bitwise prefixes on 32/64-bit integers. Floating-point `partial_sum` keeps the ordered recurrence. Scans can fuse identity, negation or bitwise complement. Exact in-place operation supported |
| `uninitialized_fill[_n]`, `uninitialized_value_construct[_n]` | Include `<vibes/memory.hpp>`. Start scalar lifetimes before vector stores. The host handles copying, moving, destruction and constructor rollback for general objects |

### Dispatch and remaining work

- `vibes::ranges` accepts both range and iterator calls. Common contiguous ranges can reuse the kernels. `std::less` and `std::greater` work as in the classic sorts, searches and extremes. The host handles projections, other orders, non-common sentinels, borrowed results that need `dangling`, and algorithms without a specialisation. Result types come from `std::ranges`.
- Explicit execution policies use the host scheduler when available. The two shifts run sequentially if the library supplies only that form. Include `<vibes/algorithm.hpp>` for the policy overload of `sort`. A libstdc++ installation using TBB may need the TBB library at link time.
- The [C++23 test](../../tests/sequence/newer.cpp) covers 16 new names. Folds, last-match searches, containment and ranges iota follow the host feature macros. Prefix, suffix and ranges shifts have local fallbacks on C++23 hosts that lack them.
- A predicate runs exactly once on every element, in order except for `partition`. Its answers go to an array of flags that the compiler can fill with vector code, and the filter then has no branch on them. A predicate the compiler cannot vectorise still avoids those branches, except that GCC keeps them for floating point.
- `find_if` and the other searches that stop at a match take only the known predicates, because a lambda may not be safe to call on elements after the match. Any other predicate goes to the host's loop.
- Replacing a known value uses a kernel on 8/16-bit elements only. On wider ones a plain loop is as fast.
- The compilers already vectorise `transform`, `replace_if`, `clamp`, `reverse`, `count_if` on 32/64-bit elements and integer sums, so any lambda there runs in a plain loop.
- General iterators, most user operations, very small sizes and constant evaluation take scalar or standard-library paths. Kernels that can end on a masked vector start at eight elements if the host's loop mispredicts branches on random data, as `remove_if` does, and at 16 if it only writes one output per element, as `transform` and scans do. Binary search starts at one, `equal_range` at four. The others start at 16 to 32, because a wide load of elements stored one by one just before waits for all of the stores. The constants are in [simd.hpp](../../include/vibes/detail/simd.hpp), and [below](#elements-written-just-before) is how to measure them. Bulk copies, sampling, shuffling, heap mutation and permutations use the host. Floating-point `accumulate` and `inner_product` keep the ordered recurrence. Use strict floating-point compilation when testing those semantics.
- C++26 parallel ranges algorithms remain future work.

## Lambdas, floating point and short inputs

[wider.cpp](wider.cpp) compares those paths with `std`, with plain loops that the same compiler may vectorise, and with branch-free scalar loops where a plain loop has a branch that random data makes unpredictable. It compiles with strict floating point, unlike the runner below. Each call reads another input from a pool, so that a branch predictor cannot learn short inputs by heart. The filters run with predicates that keep half of the elements, 1% and 99%, and with one that the compiler cannot vectorise. With `BENCH_EASTL` it also times EASTL.

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude -o wider bench/sequence/wider.cpp
flock /tmp/stl-vibes-bench.lock ./wider --ops copy_if_half,lower_bound --sizes 7,16,1000 > wider.csv
```

### Results

The factors for filters, `partition` and `lower_bound` below are against loops with a branch. Branch-free loops are much faster than those on random data.

Speedup over the fastest of `std`, the plain loop and EASTL 3.27.01 on a Ryzen 9 9950X3D, as geometric means over 8-bit, 32-bit and 64-bit integers, `float` and `double` (8-bit integers, `int` and `float` in the last column). Each cell shows Clang 21.1.8 / GCC 13.2 as native Windows programs pinned to a core with the 96 MiB L3. The 32 MiB group gave nearly the same ratios. On Linux, where the core group is not known, GCC 15.2 came within 15% of the GCC 13.2 ratios or did better, in the three columns measured there. One run, medians of 9 samples (5 for the last column).

| Operation | 8 to 24 | 63 to 100 | 1,000 to 32,768 | 1 to 4 million |
| --- | --- | --- | --- | --- |
| `copy_if` keeping half | 6.7 / 6.3 | 21 / 13 | 43 / 21 | 57 / 31 |
| `copy_if` keeping 1% | 0.98 / 1.3 | 2.1 / 3.6 | 4.9 / 6.2 | 4.1 / 4.6 |
| `partition` | 4.8 / 3.2 | 11 / 7.7 | 16 / 9.2 | 13 / 10 |
| `count_if` keeping half | 0.95 / 0.98 | 0.99 / 1.2 | 1.2 / 1.4 | 1.2 / 1.7 |
| `minmax_element` | 1.5 / 1.1 | 4.0 / 3.6 | 3.8 / 3.6 | 2.3 / 2.3 |
| `mismatch` | 1.6 / 1.4 | 2.9 / 2.9 | 4.9 / 5.1 | 5.8 / 6.0 |
| `lower_bound`, random keys | 7.8 / 7.4 | 6.9 / 6.8 | 4.8 / 4.9 | 2.1 / 2.2 |
| `inclusive_scan` | 1.4 / 1.3 | 2.7 / 3.0 | 4.1 / 4.0 | 4.6 / 3.9 |
| `merge`, 32/64 bits | 2.1 / 2.2 | 2.6 / 2.1 | 6.0 / 6.0 | 7.7 / 8.0 |
| `set_union`, 32/64 bits | 1.4 / 1.4 | 4.7 / 5.7 | 6.8 / 8.8 | 9.2 / 12 |
| `reduce` with a lambda maximum, floating point | 1.0 / 1.0 | 0.92 / 0.62 | 1.8 / 2.6 | 2.4 / 3.3 |

The large factors for filters and `lower_bound` come from branches that a predictor cannot learn. Where it can, as in the row that keeps 1%, the gain is smaller. `transform`, `replace`, `reverse_copy`, `iota` and `inner_product` match the compilers' own loops on long ranges.

### Where the alternatives are faster

- **Up to 7 elements** many operations are slower, usually by less than 1 ns.
- **8 elements of 8 bits**: filters, `partition` and `minmax_element` take up to 2.3 times as long. With Clang so do `max` and `min_element` at 8 to 24 elements of some types, at up to 3.5 times.
- **`find` when the first element matches** takes 0.3 to 1.8 ns longer.
- **`count_if` on 8-bit elements with a predicate that does not vectorise**: up to 53% slower from 100 elements on.
- **`reduce` with a lambda on 63 to 100 floating-point elements**: up to twice as long with GCC.
- **`find_first_of` with 8 needles in 8 or 16 bytes**: up to 2.5 times as long.
- **Filters on floating point with a predicate that does not vectorise** are no faster than `std` with GCC 15.2.
- **`set_difference`** takes the standard path when compiled for Zen 4, so the GCC 13.2 build gains nothing.

## Binary searches followed by a load

Timing the index alone can miss a loss in a program. Several independent searches can be in flight while one waits for a load. If the index leads to a pointer and then to another load, a slow search can delay both. [bounds.cpp](bounds.cpp) measures `ranges::lower_bound` and `ranges::upper_bound` in four settings.

| Mode | Work in one call |
| --- | --- |
| `warm` | Search one array and add the index to a sum. The same array serves 100,000 calls. Whether it fits in cache depends on its size. |
| `cold` | Search a different copy each time, in shuffled order. The copies have random gaps of at least 64 bytes and are flushed before each timed loop. For random keys, shuffle the queries again each round so a predictor cannot learn a short sequence. The working set limits the number of calls, so inspect the `calls` column. |
| `serial` | As for `cold`, with an `lfence` after each search to limit overlap. The time includes the fence. |
| `follow` | Use the index to load a pointer and read through it into 64 MiB of scattered values. Change arrays after as many calls as there are elements. |

```sh
g++ -std=c++20 -O3 -march=x86-64-v3 -falign-functions=64 -falign-loops=64 -Iinclude bench/sequence/bounds.cpp -o bounds
taskset -c 2 ./bounds mixed warm random 7 65 1000 29037 50000
taskset -c 2 ./bounds mixed follow random 7 65 1000 29037 50000
taskset -c 2 ./bounds u64 cold repeat 7 65 1000 4000
taskset -c 2 ./bounds u64 serial random 7 8 9 16 17 32 33 64 65
```

The arguments are type, mode, key order, rounds and one or more lengths. Use `u32` or `u64` for unsigned numbers or `mixed` for a signed 64-bit key in unsigned 32-bit numbers. The keys are elements drawn at random (`random`), a cycle of 512 such keys (`repeat`), one fixed key (`one`) or successive elements, starting over at the end (`rising`). The two versions alternate which runs first. A warm-up round is discarded and the sums must match. Compare the median of the per-round ratios of nanoseconds per call. Collect counters in separate runs.

The cold copies together take about 128 MiB at most, with at least one full array. Flushing them uses x86 `clflush` outside the timed loop. At large sizes there may be too few calls to learn a cycle of 512 keys or even to measure a difference reliably. Use `warm random` as well for a single array much larger than the last-level cache. For the loss that led to this benchmark see [AVX2 bounds in mold](../../handover/results.md#avx2-bounds-in-mold).

## Elements written just before

A program that stores a few elements one by one and calls an algorithm at once makes a wide load wait until all of those stores are done, about 5 ns. A plain loop reads each element from its own store. So most calls use vector code only from the size at which the plain loop takes about as long. Filters with their own predicate, `minmax_element` and `lower_bound` start earlier, because random values cost the plain loop more in wrong guesses than the wait costs.

**The sizes were read from a Ryzen 9950X3D (Zen 5) and a cloud Xeon (Ice Lake).** The AVX2 binary searches were also measured on a Ryzen 9 5950X (Zen 3). Nobody has measured them on laptop processors. They change the speed only, never an answer. [written.cpp](written.cpp) measures them again:

```sh
g++ -std=c++20 -O3 -march=native -falign-loops=64 -Iinclude -o written bench/sequence/written.cpp
flock /tmp/stl-vibes-bench.lock taskset -c 8 ./written ,unique,remove_none, 8,12,16,20,24,32,48 ,u32,f64, > written.csv
```

1. Set the constant to a low number, such as 8. They end on `_start` and are in [simd.hpp](../../include/vibes/detail/simd.hpp) for AVX-512 and in [narrow_algorithms.hpp](../../include/vibes/detail/narrow_algorithms.hpp) for AVX2. Below the constant both columns are the same plain loop.
2. Compare `ours` with `std` for each size. `again` and `new` are written just before, on inputs that repeat or don't. `old` and `old_new` are the same without the writing.
3. Take the size from which the four together gain and the first two lose little.

Without aligned loops single rows move by several nanoseconds with the place of a loop alone.

The AVX2 bounds start using vectors at 32 bytes. Watch that size with repeated inputs. On the 5950X, GCC 15.2, `-O3 -march=x86-64-v3`, 64-byte function and loop alignment, `lower_bound` on four unsigned 64-bit numbers took 8.54 ns with the stores against 3.42 ns for `std` and 9.86 ns at `df64cbc`. This was a build of `written.cpp` with just the two bounds, 512 arrays repeated 30 times, best of eight (`again`). [Results with and without dependent reads](../../handover/bounds.md).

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
  --filter '^(set_intersection|merge|transform_scan_xor|search_n_miss|find_first_of_miss|inner_product_u64)/u32/.*/4096/' --out runs/seq
python3 bench/sequence/table.py runs/seq/summary.csv --n 4096
```

[Timings from this runner](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sequence/results/9950x3d.csv) cover 1 to 100,000 integers with known predicates, from before the lambda and floating-point paths. They are medians of five repetitions with GCC 15.2 and Clang 21.1.8. Their filters were compared only with loops that branch on every element, so don't read the large gains on random input as gains over the best simple code.

The runner can also configure and build both compilers if `--built` is omitted. On Windows, use an x64 Visual Studio developer environment with Ninja, Python and clang-cl. For a shared WSL host, invoke the native Python runner from WSL under the same lock. Use `--list` to see the physical L3 groups. WSL guest CPU numbers alone cannot select a physical CCD reliably.

Each compiler uses the same optimisation settings for every implementation, including autovectorisation. The primary metric is the ratio of median times against the faster of the plain loop and the standard algorithm where both exist. The table counts logical bytes per visited input position. Merge and set cases count the two input lengths and generate strictly increasing keys with independent random gaps from one to three. Use `--type f32` or `--type f64` with `table.py` for floating reductions. The default inputs are 64-byte aligned. `--suite offset-sums` explicitly tests one-element offsets. Seven repetitions are randomly interleaved. The runner retries whole sweeps on excess load. Keep the scope of each filter short enough to find a quiet window.
