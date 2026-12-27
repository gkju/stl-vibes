A microarchitecture-tuned, vectorised reimplementation of selected C++ STL algorithms and data structures. Also exploring profile-guided and distribution-aware optimisations.

## First implementation

The [roadmap](ROADMAP.md) starts with single-threaded algorithms on contiguous ranges. This is a header-only C++20 library. The functions accept classic iterator pairs from `std::vector`, `vibes::vector`, arrays and spans. Use the [benchmarks](bench/README.md) to compare them against the standard library on the same inputs.

```cpp
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include <vibes/vector.hpp>

int main() {
    vibes::vector<int> input(4096);
    vibes::iota(input.begin(), input.end(), 0);

    auto hit = vibes::find(input.begin(), input.end(), 1024);
    auto small = vibes::count_if(input.begin(), input.end(), vibes::less_than{128});
    auto sum = vibes::accumulate(input.begin(), input.end(), 0LL);

    vibes::vector<int> output(input.size());
    auto end = vibes::copy_if(input.begin(), input.end(), output.begin(), vibes::less_than{128});
    output.erase(end, output.end());
    return hit == input.begin() + 1024 && small == 128 && sum == 8386560 && output.size() == 128 ? 0 : 1;
}
```

### Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVIBES_BUILD_BENCHMARKS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
python3 bench/run.py --list
python3 bench/run.py --filter '^(accumulate|count_half|mismatch_same)/u32/.*/4096/'
python3 bench/run.py --suite sum-sweep
```

Google Benchmark is optional. Omit `-DVIBES_BUILD_BENCHMARKS=ON` for just the library and tests. Link the CMake interface target `vibes::vibes`, or include headers from `include/` and set the target flags yourself.

The default GCC/Clang build uses `-march=native` with `-mprefer-vector-width=512` on x86-64. This resolves to Zen 5 on the development 9950X3D. Set `-DVIBES_ARCH=znver5` to target it explicitly or `-DVIBES_ARCH=portable` to use the compiler baseline without the intrinsic paths. With MSVC, use `-DVIBES_ARCH=AVX512` to enable the 9950X3D target. The benchmark runner selects it automatically. ISA selection happens at compile time. Use consistent flags in all translation units and run native binaries on compatible CPUs.

### Use it in existing software

The [shim](shim/README.md) swaps supported `std::` calls for these algorithms after a recompile, without source changes. It works from C++11 on and keeps the program's own compiler flags.

```sh
cmake -S project -B build -DCMAKE_PROJECT_INCLUDE=/path/to/stl-vibes/shim/inject.cmake
```

### Performance baseline

Run `python3 bench/run.py` on Linux for GCC and Clang, or `python bench/run.py` from an x64 Visual Studio developer shell for MSVC and clang-cl. The [benchmark report](bench/README.md) gives separate speedups per compiler and CPU. Every input and output starts on a verified 64-byte boundary in the default suite. For sums, scans and filters the baseline is the faster of the standard library and a plain C++ loop. Both can auto-vectorise. Fast-math is private to the integer benchmark executable.

The runner pins one CPU per visible NUMA node and L3 group. This 9950X3D exposes two L3 groups in one Windows NUMA node. WSL2 hides that distinction, so its Linux results carry no physical CCD assignment.

The [throughput and speedup tables](bench/throughput.md) compare all measured 32-bit algorithms at 4,096 and 1,048,576 elements. The [filtering experiment](bench/README.md#why-filtering-speedups-vary) isolates the effect of match order. The [sum size sweep](bench/README.md#how-the-sum-scales) shows where additional accumulators help on aligned inputs from 16 KiB to 256 MiB.

### Coverage

| Header | Current scope |
| --- | --- |
| [vector.hpp](include/vibes/vector.hpp) | Owning contiguous storage with `std::allocator<T>`, copy and move, iterators, capacity, resize, insertion, emplacement, erasure, `erase_if` and swap. Doubling growth, ordinary unpacked `bool` elements. |
| [algorithm.hpp](include/vibes/algorithm.hpp) | Search and counting, predicate checks, equality, mismatch, adjacent matches, extrema, stable filtering, removal, unique runs, replacement, copy, fill, transform and for_each. |
| [sort.hpp](include/vibes/sort.hpp) | Unstable `sort` for 16-, 32- and 64-bit integers, `float` and `double` in ascending or descending order. Other types and comparators use `std::sort`. |
| [numeric.hpp](include/vibes/numeric.hpp) | Hand-written AVX-512 integer `accumulate`, ordered generic folds, `iota` and `inner_product`. |

The [AVX-512 kernels](include/vibes/detail/simd.hpp) specialise same-type, non-volatile contiguous integers of 8, 16, 32 and 64 bits, excluding `bool`. They need AVX-512F, BW and POPCNT. Byte and word compression additionally needs VBMI2. For predicate overloads use `vibes::equal_to{value}` or `vibes::less_than{value}` with an exact element type to request a known comparison. Ordinary lambdas work through the generic path.

The [integer sum](include/vibes/detail/accumulate.hpp) accepts contiguous non-volatile integers of 8, 16, 32 or 64 bits and a same-width or wider integer accumulator up to 64 bits, excluding `bool`. Default addition, `std::plus<>` and `std::plus<T>` for accumulator type `T` use SIMD from one full 64-byte block. The input itself may be unaligned. Floating-point sums, custom operators and narrowing accumulators keep the ordered loop.

The [vectorised quicksort](include/vibes/detail/sort.hpp) follows [vqsort](https://arxiv.org/abs/2205.05982). It takes `std::less`, `std::greater` and their `std::ranges` forms. Inputs below about 16 random or 96 ordered keys are slower than `std::sort`, see the [measurements](bench/README.md#sorting). 16-bit keys need VBMI2.

Short inputs, proxies, other iterator categories and constant evaluation use generic code or standard library fallbacks. Copy uses `std::copy` for overlap-aware bulk transfers. The API is a subset. Custom allocators, packed `vector<bool>`, execution policies and ranges overloads are outside this first pass. Sets and maps are deferred for joint design.

## Implementation references

Start with the [C++11 and later standards guide](docs/README.md) for versioned drafts, cppreference and offline lookup.

- [Vectorising algorithms](docs/algorithms.md) covers SIMD eligibility, observable behaviour and tests.
- [Ordered sets and maps](docs/ordered.md) covers equivalence, complexity, iterator stability and node ownership.
- [Containers and iterators](docs/containers.md) covers sequences, hash tables, adaptors, allocators and ranges.
