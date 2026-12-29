# Sequential algorithms

Compile as C++20 with a consistent ISA across translation units. Set `VIBES_DISABLE_SIMD` for scalar code. The SIMD path needs AVX-512F, BW, VL and POPCNT. Input may be unaligned, and constant evaluation uses the scalar path.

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

The table describes ordinary calls without an execution policy. The inputs must be contiguous. Unless stated otherwise, input and output element types must match. Known predicates are `vibes::equal_to{value}` and `vibes::less_than{value}`. "Any predicate" includes lambdas.

| Operation | Accelerated cases |
| --- | --- |
| `find`, `count`, predicate scans, `all_of`, `any_of`, `none_of`, `is_partitioned` | 8/16/32/64-bit integers, `float` and `double`. Floating comparisons preserve equal signed zeros and unordered NaNs. `find` and `count` take keys of other arithmetic types, and `vector<bool>` with libstdc++. `find` also runs backwards on reverse iterators, which `ranges::find_last` uses. `count_if` takes any predicate on 8/16-bit elements |
| `search`, `find_end`, `search_n`, `find_first_of` | Default equality on the same types. Subsequence search screens both ends, then verifies candidates. `find_first_of` compares up to 32 needles, and tests bytes against a set of any size with VBMI |
| `mismatch`, `adjacent_find`, `is_sorted[_until]` | Integers and floating point. Sortedness checks support both directions |
| `equal` | Floating point and `vector<bool>`. Integers use the library, which calls `memcmp` |
| `min_element`, `max_element`, `minmax_element`, lexicographic comparisons | Integers and floating point, including NaN and zeros of both signs. Extrema preserve first minimum, first maximum and the last maximum for `minmax_element`. On ranges with a NaN, which the standard does not define, `min_element` and `max_element` still agree with libstdc++, but `minmax_element` may not. Unsigned bytes compare with the host's `memcmp`. `ranges::min`, `max` and `minmax` use the same code |
| `lower_bound`, `upper_bound`, `equal_range`, `binary_search`, `partition_point` | Branch-free binary search over integers and floating point, ending in a masked vector. The bounds also take keys of other types if the order keeps its meaning. Use `vibes::less_than` for `partition_point` |
| Filtering, removal, `unique[_copy]`, `partition_copy` | Stable compression of integers and floating point under any predicate, and removal of values of other types. 8/16-bit lanes require VBMI2 |
| `partition`, `stable_partition` | Any predicate. If it throws, elements may be lost or repeated, where `std::partition` keeps them all. A two-ended partitioner works in place, and the stable version keeps the rejected stream in scratch space. Up to two vectors are partitioned in registers |
| Replacement, `fill[_n]`, `reverse[_copy]`, `swap_ranges`, `rotate` | Integer and floating-point blocks. Large rotations reuse reversal, equal halves use a swap |
| `merge`, `inplace_merge`, `includes`, sorted set operations | 32/64-bit integers and floating point, ascending and descending. Zeros of either sign go through the host, which keeps their order. Merge uses bitonic networks, and runs two or four parts of a longer merge side by side so that they do not wait for each other. Intersection, difference and inclusion can use VP2INTERSECT. Repeated keys in overlapping blocks switch to the host multiset logic. Without VP2INTERSECT, overlapping difference uses the host |
| `sort`, `stable_sort`, `nth_element`, `partial_sort[_copy]`, `is_heap[_until]` | Selection reuses [sort](../sort/README.md) partitioning with a work limit. Stable sorting accelerates integers, and floating point unless it holds zeros of both signs. Partial sort copy uses the full sort path if all keys fit. Heap checks compare 32/64-bit integer children with permuted parents |
| Unary and binary `transform` | Identity, negation, plus, minus and multiplication on integers and floating point. Also integer bitwise operations. Integer multiply needs 32-bit lanes or 64-bit lanes with DQ |
| `iota`, `accumulate`, `reduce` | Integer generation and sums, including widening `accumulate`. Also 32/64-bit integer AND, OR and XOR. `reduce` takes any operation on floating point |
| `inner_product`, `transform_reduce` | Integer products run in a plain loop, which the compilers vectorise. Unary reductions combine a known integer transform with sum or bitwise reduction. On floating point `transform_reduce` takes any operations. `inner_product` stays with the host |
| `partial_sum`, inclusive and exclusive scans and their transform forms, `adjacent_difference` | Sums and adjacent subtraction on all integer widths and floating point, and bitwise prefixes on 32/64-bit integers. Floating-point `partial_sum` keeps the ordered recurrence. Scans can fuse identity, negation or bitwise complement. Exact in-place operation supported |
| `uninitialized_fill[_n]`, `uninitialized_value_construct[_n]` | Include `<vibes/memory.hpp>`. Start scalar lifetimes before vector stores. The host handles copying, moving, destruction and constructor rollback for general objects |

### Dispatch and remaining work

- `vibes::ranges` accepts both range and iterator calls. Common contiguous ranges can reuse the kernels. The host handles projections, non-common sentinels, borrowed results that need `dangling`, and algorithms without a specialisation. Result types come from `std::ranges`.
- Explicit execution policies use the host scheduler when available. The two shifts run sequentially if the library supplies only that form. Include `<vibes/algorithm.hpp>` for the policy overload of `sort`. A libstdc++ installation using TBB may need the TBB library at link time.
- The [C++23 test](../../tests/sequence/newer.cpp) covers 16 new names. Folds, last-match searches, containment and ranges iota follow the host feature macros. Prefix, suffix and ranges shifts have local fallbacks on C++23 hosts that lack them.
- A predicate runs exactly once on every element, in order except for `partition`. Its answers go to an array of flags that the compiler can fill with vector code, and the filter then has no branch on them. A predicate the compiler cannot vectorise still avoids those branches, except that GCC keeps them for floating point.
- `find_if` and the other searches that stop at a match take only the known predicates, because a lambda may not be safe to call on elements after the match.
- Replacing a known value uses a kernel on 8/16-bit elements only. On wider ones a plain loop is as fast.
- The compilers already vectorise `transform`, `replace_if`, `clamp`, `reverse`, `count_if` on 32/64-bit elements and integer sums, so any lambda there runs in a plain loop.
- General iterators, most user operations, very small sizes and constant evaluation take scalar or standard-library paths. Kernels that can end on a masked vector start at eight elements, and binary search at one. Bulk copies, sampling, shuffling, heap mutation and permutations use the host. Floating-point `accumulate` and `inner_product` keep the ordered recurrence. Use strict floating-point compilation when testing those semantics.
- C++26 parallel ranges algorithms remain future work.

## Lambdas, floating point and short inputs

[wider.cpp](wider.cpp) compares those paths with `std`, with plain loops that the same compiler may vectorise, and with branch-free scalar loops where a plain loop has a branch that random data makes unpredictable. It compiles with strict floating point, unlike the runner below. Each call reads another input from a pool, so that a branch predictor cannot learn short inputs by heart. The filters run with predicates that keep half of the elements, 1% and 99%, and with one that the compiler cannot vectorise. With `BENCH_EASTL` it also times EASTL.

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude -o wider bench/sequence/wider.cpp
flock /tmp/stl-vibes-bench.lock ./wider --ops copy_if_half,lower_bound --sizes 7,16,1000 > wider.csv
```

### Results

The factors for filters, `partition` and `lower_bound` below are against loops with a branch. Branch-free loops are much faster than those on random data.

Speedup over the fastest of `std`, the plain loop and EASTL 3.27.01 on a Ryzen 9 9950X3D, as geometric means over 8-bit, 32-bit and 64-bit integers, `float` and `double` (8-bit integers, `int` and `float` in the last column). Each cell shows Clang 21.1.8 / GCC 13.2 as native Windows programs pinned to a core with the 96 MiB L3. The 32 MiB group gave nearly the same ratios. On Linux, where the core group is not known, GCC 15.2 came within 15% of the GCC 13.2 ratios or did better, in the three columns measured there. One run, medians of 9 samples (5 for the last column). The first two columns are from before short inputs were sped up.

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

### Short inputs

[These timings](results/9950x3d-short.csv) cover 52 operations on 1 to 100 elements of six types, 5,225 cases with each compiler, before and after the short paths were sped up. We count a case as slower than `std` if it takes over 10% and over 0.15 ns longer in both runs.

| | GCC 15.2 | Clang 21.1.8 |
| --- | --- | --- |
| Slower than `std`, before | 421 | 553 |
| Slower than `std`, after | 339 | 460 |
| Mean speedup over `std`, before | 1.63 | 1.75 |
| Mean speedup over `std`, after | 1.70 | 1.83 |

Each number in the file is the better of two runs, and each run is a median of 5 samples of 0.1 ms. The means are geometric, over all cases. The program ran in WSL on one core, probably of the group with the 32 MiB L3, while other programs used two to four of the 32 threads. Single cases still vary by up to 2 times where a branch on random data decides.

### Where the alternatives are faster

Up to 100 elements, from the [short-input timings](results/9950x3d-short.csv):

- **Up to 7 elements** many operations are slower, mostly by less than 1 ns. Filters whose predicate keeps about half of the elements can take 2 to 5 times as long there.
- **Filters on 8 to 17 elements of 8 or 16 bits**, where a branch is easy to predict: up to 1.7 times as long.
- **Filters on bytes with a predicate that does not vectorise**: up to 3 times as long at 8 to 24 elements with GCC. With a range check on bytes the same code is up to 8 times as fast as before.
- **`find` when the first element matches** takes up to 0.9 ns longer.
- **`find_first_of` with 8 needles in up to 9 bytes**: up to 4.5 times as long with Clang.
- **`count_if` on 8-bit and 16-bit elements with a predicate that does not vectorise**: up to 1.5 times as long.
- **`rotate`**: up to 1.7 ns longer below 16 elements, mostly with Clang, and up to 3.6 ns at 24 and 48 elements of some types with GCC.

And on longer ones:

- **Filters on floating point with a predicate that does not vectorise** are no faster than `std` with GCC 15.2.
- **`set_difference`** takes the standard path when compiled for Zen 4, so the GCC 13.2 build gains nothing.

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

[Timings from this runner](results/9950x3d.csv) cover 1 to 100,000 integers with known predicates, from before the lambda and floating-point paths. They are medians of five repetitions with GCC 15.2 and Clang 21.1.8. Their filters were compared only with loops that branch on every element, so don't read the large gains on random input as gains over the best simple code.

The runner can also configure and build both compilers if `--built` is omitted. On Windows, use an x64 Visual Studio developer environment with Ninja, Python and clang-cl. For a shared WSL host, invoke the native Python runner from WSL under the same lock. Use `--list` to see the physical L3 groups. WSL guest CPU numbers alone cannot select a physical CCD reliably.

Each compiler uses the same optimisation settings for every implementation, including autovectorisation. The primary metric is the ratio of median times against the faster of the plain loop and the standard algorithm where both exist. The table counts logical bytes per visited input position. Merge and set cases count the two input lengths and generate strictly increasing keys with independent random gaps from one to three. Use `--type f32` or `--type f64` with `table.py` for floating reductions. The default inputs are 64-byte aligned. `--suite offset-sums` explicitly tests one-element offsets. Seven repetitions are randomly interleaved. The runner retries whole sweeps on excess load. Keep the scope of each filter short enough to find a quiet window.
