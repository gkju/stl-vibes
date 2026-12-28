A microarchitecture-tuned, vectorised reimplementation of selected C++ STL algorithms and data structures. With pogo++, which picks data structures from a recorded profile of your program.

**stl-vibes is a convenient, plug-and-play package for speeding up general-purpose software, a drop-in improvement for the STL.** It packages fast techniques that are already known, so that an existing C++ program gets them by changing a type or a function name. It is not an improvement over state-of-the-art specialised algorithms, and code rewritten around the right data structure can be faster still.

Some of our benchmarks were faulty. We withdrew or relabelled the numbers that came from them, and are measuring them again. The [corrections](bench/CORRECTIONS.md) list each fault.

## Why use it

Our data structures and algorithms start from published ideas, [credited below](#acknowledgements), and build on top of them. What this library adds:

- **Ease of use.** The compliant versions target drop-in replacement of `std`. `vibes::sort` takes the same iterators and comparisons as `std::sort`. `vibes::set`, `vibes::map` and their `unordered` counterparts follow the C++11 rules, including stable pointers and iterators. The [conformance tracker](conformance/README.md) shows what is still missing. The `fast` and `fastfast` containers are opt-in, and trade parts of the interface for more speed.
- **Scope.** The goal is to vectorise everything in the STL that can gain from it, in one library. That includes integer scans and reductions, filtering, sorting, ordered sets and maps, [sets and maps that adapt to how their keys are spread](wiki/profiled-sets.md), and a first version of the hash tables.
- **Improvements on top.** The [ordered containers](wiki/bminus.md) add erasing, iterators and any key type to the original tree. [Samplesort](bench/sort/README.md#samplesort-and-parallel-sort) finds buckets with vector instructions, where the paper uses a scalar loop.

## What the fast types give up, and how we measure

Each container comes in three versions. The first keeps the guarantees of `std`, the other two drop some of them for speed:

| | Pointers and references to elements | Iterators |
| --- | --- | --- |
| `vibes::set`, `map`, `unordered_*` | Valid until the element is erased, as in `std` | As in `std` |
| `fastset`, `fastmap`, `fast_unordered_*` | Valid only until the container next changes, because elements move | They remember their key and look for it again after a change. In `fastset` and `fastmap` this works for plain keys of up to 16 bytes. With other keys, such as strings, every change ends them. A set's iterator gives a copy of the key |
| `fastfastset`, `fastfastmap`, `fastfast_unordered_*` | Valid only until the container next changes | None. `for_each` visits the elements |

The [ordered](wiki/bminus.md) and [hash](wiki/our-hash-tables.md) pages have the full rules.

Our headline numbers follow these rules:

- **Hash containers are always the ones that keep the guarantees of `std`.** Real programs use those guarantees. An LRU cache, for example, keeps pointers to its elements.
- **Ordered containers use the best of the three versions** for each container or program, because a relaxed one isn't always faster.
- **An ordered container is relaxed only where the code allows it.** A checker built on Clang reads the program and looks for pointers, references and iterators that are used after a change. We use a relaxed type only where it finds none, and only if the program's output stays the same. The checker can miss a use, for example in code that it doesn't read, so it is strong evidence but not a proof.
- **Chosen on one input, timed on another.** The choice is made on training inputs. A few programs have only one input, and those are marked in the results.
- **Both averages.** Next to the headline number we give the average with only the types that keep the guarantees of `std`.

<!-- NUMBERS: fill in before merging -->
| Average speed over all programs, relative to `std` | |
| --- | --: |
| Best version of each ordered container, hash containers that keep the guarantees of `std` | *to be added* |
| Only versions that keep the guarantees of `std` | *to be added* |

## Acknowledgements

These are the ideas we started from. Our versions differ from them already, and will move further.

- **Sorting:** vqsort, from [Vectorized and performance-portable Quicksort](https://arxiv.org/abs/2205.05982) by Mark Blacher, Joachim Giesen, Peter Sanders and Jan Wassenberg. The authors' own code is part of [Highway](https://github.com/google/highway/tree/master/hwy/contrib/sort).
- **Ordered sets and maps:** the [B− tree](https://en.algorithmica.org/hpc/data-structures/b-tree/) by Sergey Slotin, from his book [Algorithms for Modern Hardware](https://en.algorithmica.org/hpc/).
- **Sets and maps that adapt to how their keys are spread**: ideas from work on learned indexes.
  - [The Case for Learned Index Structures](https://arxiv.org/abs/1712.01208) by Tim Kraska, Alex Beutel, Ed H. Chi, Jeffrey Dean and Neoklis Polyzotis.
  - [ALEX: An Updatable Adaptive Learned Index](https://arxiv.org/abs/1905.08898) by Jialin Ding, Umar Farooq Minhas, Jia Yu, Chi Wang, Jaeyoung Do, Yinan Li, Hantian Zhang, Badrish Chandramouli, Johannes Gehrke, Donald Kossmann, David Lomet and Tim Kraska.
  - [The PGM-index: a fully-dynamic compressed learned index with provable worst-case bounds](https://doi.org/10.14778/3389133.3389135) by Paolo Ferragina and Giorgio Vinciguerra.
  - LIPP, from [Updatable Learned Index with Precise Positions](https://arxiv.org/abs/2104.05520) by Jiacheng Wu, Yong Zhang, Shimin Chen, Jin Wang, Yu Chen and Chunxiao Xing.
  - [RadixSpline: A Single-Pass Learned Index](https://arxiv.org/abs/2004.14541) by Andreas Kipf, Ryan Marcus, Alexander van Renen, Mihail Stoian, Alfons Kemper, Tim Kraska and Thomas Neumann.
  - PLEX, from [Towards Practical Learned Indexing](https://arxiv.org/abs/2108.05117) by Mihail Stoian, Andreas Kipf, Ryan Marcus and Tim Kraska.
  - [Hist-Tree: Those Who Ignore It Are Doomed to Learn](https://www.cidrdb.org/cidr2021/papers/cidr2021_paper20.pdf) by Andrew Crotty.
- **pogo++, picking containers from a profile:** others had the idea long before us.
  - [Perflint: A Context Sensitive Performance Advisor for C++ Programs](https://doi.org/10.1109/CGO.2009.36) by Lixia Liu and Silvius Rus, and libstdc++'s former [profile mode](https://gcc.gnu.org/onlinedocs/gcc-6.4.0/libstdc++/manual/manual/profile_mode.html), which came from the same work.
  - [Chameleon: Adaptive Selection of Collections](https://doi.org/10.1145/1542476.1542522) by Ohad Shacham, Martin Vechev and Eran Yahav.
  - [Brainy: Effective Selection of Data Structures](https://doi.org/10.1145/1993498.1993509) by Changhee Jung, Silvius Rus, Brian P. Railing, Nathan Clark and Santosh Pande.
  - Artemis, from [Darwinian Data Structure Selection](https://arxiv.org/abs/1706.03232) by Michail Basios, Lingbo Li, Fan Wu, Leslie Kanthan and Earl T. Barr.
  - [CollectionSwitch: A Framework for Efficient and Dynamic Collection Selection](https://doi.org/10.1145/3168825) by Diego Costa and Artur Andrzejak.
  - [Automated Profile-Guided Replacement of Data Structures to Reduce Memory Allocation](https://arxiv.org/abs/2502.20536) by Lukas Makor, Sebastian Kloibhofer, Peter Hofer, David Leopoldseder and Hanspeter Mössenböck.
  - Syndex, from [The Case for Synthesizing Dataset-Specific Indexes](https://arxiv.org/abs/2612.11649) by Geoffrey X. Yu, Ryan Marcus and Tim Kraska.
- **Samplesort and parallel sort:** IPS4o, from [Engineering In-place (Shared-memory) Sorting Algorithms](https://arxiv.org/abs/2009.13569) by Michael Axtmann, Sascha Witt, Daniel Ferizovic and Peter Sanders.
- **Hash tables:** for `unordered_*`, [Boost's `unordered_flat_map`](https://bannalia.blogspot.com/2022/11/inside-boostunorderedflatmap.html) by Joaquín M López Muñoz. For the fast ones, [extendible hashing](https://doi.org/10.1145/320083.320092) by Ronald Fagin, Jurg Nievergelt, Nicholas Pippenger and H. Raymond Strong, and the overflow counts of [F14](https://engineering.fb.com/2019/04/25/developer-tools/f14/) by Nathan Bronson and Xiao Shi.

Thank you to all of them.

## Sequences

The [sequence guide](bench/sequence/README.md) lists the accelerated operations, fallbacks and benchmark commands. The [lookup study](bench/uarch/README.md) covers the ordered and unordered containers, including the non-standard `count_present` operation on ordered containers.

| Header | Contents |
| --- | --- |
| [algorithm.hpp](include/vibes/algorithm.hpp) | Classic algorithms including search, filter, replacement, transforms and sort |
| [numeric.hpp](include/vibes/numeric.hpp) | Integer sums, dot products, scans, differences and iota |

```sh
cmake -S tests/sequence -B build-seq -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-seq && ctest --test-dir build-seq --output-on-failure
```

## Sorting

| Header | Contents |
| --- | --- |
| [sort.hpp](include/vibes/sort.hpp) | `vibes::sort`, a vectorised quicksort for 16-, 32- and 64-bit integers, `float` and `double` |
| [heap_sort.hpp](include/vibes/heap_sort.hpp) | `vibes::heap_sort`, in place and never quadratic. `sort` is faster and falls back to it. |
| [samplesort.hpp](include/vibes/samplesort.hpp) | `vibes::samplesort`, in place, for 32- and 64-bit keys. On one thread `sort` is faster. |
| [parallel_sort.hpp](include/vibes/parallel_sort.hpp) | `vibes::parallel_sort`, the same on several threads. Worth it from about a million keys. |

They need C++20 and AVX-512, and take `std::less` or `std::greater`. Everything else goes to `std::sort`. See the [measurements](bench/sort/README.md).

```sh
cmake -S tests/sort -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

## Hash tables

| Header | Contents |
| --- | --- |
| [unordered.hpp](include/vibes/unordered.hpp) | `vibes::unordered_set` and `unordered_map`, following C++11. Elements never move. No `extract` or `merge` |
| [fast_unordered.hpp](include/vibes/fast_unordered.hpp) | `vibes::fast_unordered_set` and `fast_unordered_map`, whose elements may move and whose iterators return copies. They grow piece by piece, without long pauses. `fastfast_unordered_*` have no iterators |

They need C++20, and use AVX-512 or SSE2 if there is any. See the [design](wiki/our-hash-tables.md) and the [measurements](bench/unordered/README.md), including where they are slower than `std`.

```sh
cmake -S tests/unordered -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

## pogo++ and sets that know your data

**pogo++ picks data structures from a recorded profile.** A compiler's profile-guided optimisation (PGO) arranges code by what a program did in a test run. pogo++ does that for containers: it records the calls and their keys, replays them on trees, hash tables and the sets below, and names the fastest.

| Header | Contents |
| --- | --- |
| [distset.hpp](include/vibes/distset.hpp), [distmap.hpp](include/vibes/distmap.hpp) | `vibes::distset` and `distmap`, sorted containers that compute where a key is from how the keys are spread. Keys that don't follow the pattern go to a tree inside |
| [record.hpp](include/vibes/record.hpp), [tuned.hpp](include/vibes/tuned.hpp) | A recorder for the calls a program makes, and `tuned_set` and `tuned_map`, whose type [pogo++](tools/profile/profile.cpp) picks from the recording |

They need C++20, and use AVX-512 if there is any. They are for numbers that follow a pattern, and lose to `fastset` when there is none. See the [design](wiki/profiled-sets.md) and the [measurements](bench/distribution/README.md).

```sh
cmake -S tests/distribution -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

## Licence

Copyright 2026 the stl-vibes authors. Licensed under the [Apache License 2.0](LICENSE). The library itself, in `include/`, needs only the C++ standard library. A few benchmark programs, and one test, contain code or data from elsewhere under its own terms, listed in [bench/classic/LICENSES.md](bench/classic/LICENSES.md).
