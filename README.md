A microarchitecture-tuned, vectorised reimplementation of selected C++ STL algorithms and data structures. Also exploring profile-guided and distribution-aware optimisations.

## Why use it

The core ideas behind the fastest parts are not ours. They come from the work [credited below](#acknowledgements). What this library adds:

- **Ease of use.** It is close to a drop-in replacement. `vibes::sort` takes the same iterators and comparisons as `std::sort`. `vibes::set` and `vibes::map` follow the C++11 rules, including stable pointers and iterators, but have no `extract` or `merge`. The `fast` containers are not drop-in: they give up some of those rules for speed.
- **Scope.** The goal is to vectorise everything in the STL that can gain from it, in one library. So far that covers sorting and the ordered sets and maps.
- **Improvements on top.** The [ordered containers](wiki/bminus.md) add erasing, iterators and any key type to the original tree. [Samplesort](bench/sort/README.md#samplesort-and-parallel-sort) finds buckets with vector instructions, where the paper uses a scalar loop.

## Acknowledgements

- **Sorting:** vqsort, from [Vectorized and performance-portable Quicksort](https://arxiv.org/abs/2205.05982) by Mark Blacher, Joachim Giesen, Peter Sanders and Jan Wassenberg. `vibes::sort` is written from the paper. The authors' own code is part of [Highway](https://github.com/google/highway/tree/master/hwy/contrib/sort).
- **Ordered sets and maps:** the [B− tree](https://en.algorithmica.org/hpc/data-structures/b-tree/) by Sergey Slotin, from his book [Algorithms for Modern Hardware](https://en.algorithmica.org/hpc/).
- **Samplesort and parallel sort:** IPS4o, from [Engineering In-place (Shared-memory) Sorting Algorithms](https://arxiv.org/abs/2009.13569) by Michael Axtmann, Sascha Witt, Daniel Ferizovic and Peter Sanders. Also written from the paper.

Thank you to all of them.

## Sorting

| Header | Contents |
| --- | --- |
| [sort.hpp](include/vibes/sort.hpp) | `vibes::sort`, a vectorised quicksort after [vqsort](https://arxiv.org/abs/2205.05982) for 16-, 32- and 64-bit integers, `float` and `double` |
| [samplesort.hpp](include/vibes/samplesort.hpp) | `vibes::samplesort`, in place, after [IPS4o](https://arxiv.org/abs/2009.13569) for 32- and 64-bit keys. On one thread `sort` is faster. |
| [parallel_sort.hpp](include/vibes/parallel_sort.hpp) | `vibes::parallel_sort`, the same on several threads. Worth it from about a million keys. |

They need C++20 and AVX-512, and take `std::less` or `std::greater`. Everything else goes to `std::sort`. Below about 16 random or 96 ordered keys `std::sort` is faster. See the [measurements](bench/sort/README.md).

```sh
cmake -S tests/sort -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```
