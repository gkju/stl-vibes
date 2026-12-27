A microarchitecture-tuned, vectorised reimplementation of selected C++ STL algorithms and data structures. Also exploring profile-guided and distribution-aware optimisations.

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
