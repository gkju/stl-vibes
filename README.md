A microarchitecture-tuned, vectorised reimplementation of selected C++ STL algorithms and data structures. With pogo++, which picks data structures from a recorded profile of your program.

**stl-vibes is a deterministic and general way to speed up a lot of C++ software.** The goal is that programs adopt it automatically, without an LLM, and that the same input always gives the same result. The effort goes into the library and its tools once, not into rewriting each program. [One command](#switch-a-whole-project) switches a CMake or Ninja project. You can also replace a single type or function by changing its name.

It is a convenient, plug-and-play package, meant as a drop-in improvement for the STL. It brings together known techniques from published work and adds some improvements of its own. It is not an improvement over state-of-the-art specialised algorithms. Those may be as fast or faster, and so may code rewritten around the right data structure.

**Experimental.** The library is young, its interfaces may still change, and it may have bugs. Test your program with it before you rely on it. So far it has been tested and timed on one kind of processor, an AMD Zen 5 with AVX-512, under Linux with GCC 15 and Clang 21. We have hardly any timings without AVX-512.

```cpp
#include <vibes/map.hpp>
#include <vibes/sort.hpp>
#include <iostream>
#include <string>
#include <vector>

int main() {
    std::vector<int> numbers = {5, 3, 8, 1};
    vibes::sort(numbers.begin(), numbers.end()); // Was std::sort.

    vibes::map<std::string, int> stock; // Was std::map.
    stock["pears"] = 4;
    stock["apples"] = numbers.front();
    for (const auto& [fruit, count] : stock) std::cout << fruit << ' ' << count << '\n';
}
```

There is nothing to install. The library is only headers, so point the compiler at `include`:

```sh
git clone https://github.com/gkju/stl-vibes
g++ -std=c++20 -O3 -march=native -Istl-vibes/include example.cpp -o example
```

Some of our benchmarks were faulty. We withdrew or relabelled the numbers that came from them, and are measuring them again. The [corrections](bench/CORRECTIONS.md) list each fault.

For questions and bug reports, open an issue or write to root@gkju.dev.

## Switch a whole project

```sh
sudo apt install cmake ninja-build g++ clang-18 libclang-18-dev llvm-18-dev   # Ubuntu 24.04. On 26.04, 21 instead of 18
python3 stl-vibes/tools/switch.py path/to/project
```

This builds a CMake or Ninja project, checks every `std` container in it, changes the source in place, builds it again and runs its tests before and after. It needs no LLM and no tokens. Where it can prove that no pointer to an element is used after the container may have changed, it picks a `fast` type. Where it isn't sure, it picks a type that keeps elements in place, as `std` does, or leaves `std` there. If the build or a test fails, the original files come back, and `--undo` brings them back at any time. [How to use it](tools/README.md)

## Why use it

Our data structures and algorithms start from published ideas, [credited below](#acknowledgements), and build on top of them. What this library adds:

- **Ease of use.** The compliant versions target drop-in replacement of `std`. `vibes::sort` takes the same iterators and comparisons as `std::sort`. `vibes::set`, `vibes::map` and their `unordered` counterparts follow the C++11 rules, including stable pointers and iterators. The [conformance tracker](conformance/README.md) shows what is still missing. The `fast` and `fastfast` containers are opt-in, and trade parts of the interface for more speed.
- **Scope.** The goal is to vectorise everything in the STL that can gain from it, in one library. That includes integer scans and reductions, filtering, sorting, ordered sets and maps, [sets and maps that adapt to how their keys are spread](wiki/profiled-sets.md), and a first version of the hash tables.
- **Improvements on top.** The [ordered containers](wiki/bminus.md) add erasing, iterators and any key type to the original tree. [Samplesort](bench/sort/README.md#samplesort-and-parallel-sort) finds buckets with vector instructions, where the paper uses a scalar loop.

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
- **Samplesort and parallel sort:** IPS4o, from [Engineering In-place (Shared-memory) Sorting Algorithms](https://arxiv.org/abs/2009.13569) by Michael Axtmann, Sascha Witt, Daniel Ferizovic and Peter Sanders.
- **Hash tables:** for `unordered_*`, [Boost's `unordered_flat_map`](https://bannalia.blogspot.com/2022/11/inside-boostunorderedflatmap.html) by Joaquín M López Muñoz. For the fast ones, [extendible hashing](https://doi.org/10.1145/320083.320092) by Ronald Fagin, Jurg Nievergelt, Nicholas Pippenger and H. Raymond Strong, and the overflow counts of [F14](https://engineering.fb.com/2019/04/25/developer-tools/f14/) by Nathan Bronson and Xiao Shi.

Thank you to all of them.

## Sequences

The [sequence guide](bench/sequence/README.md) lists the classic and ranges algorithms, numeric and raw-storage operations, SIMD paths, fallbacks and benchmark commands. The [lookup study](bench/uarch/README.md) covers the ordered and unordered containers, including the non-standard `count_present` operation on ordered containers.

| Header | Contents |
| --- | --- |
| [algorithm.hpp](include/vibes/algorithm.hpp) | Classic algorithms including search, filter, replacement, transforms and sort |
| [numeric.hpp](include/vibes/numeric.hpp) | Sums, dot products, scans, differences and iota |

```sh
cmake -S tests/sequence -B build-seq -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-seq && ctest --test-dir build-seq --output-on-failure
```

## Sorting

| Header | Contents |
| --- | --- |
| [sort.hpp](include/vibes/sort.hpp) | `vibes::sort`, a vectorised quicksort for 16-, 32- and 64-bit integers, `float` and `double` |
| [heap_sort.hpp](include/vibes/heap_sort.hpp) | `vibes::heap_sort`, in place and never quadratic. `sort` is faster, and uses it for small ranges when its pivots are bad. |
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

## The tool that checks and switches

The [one command](tools/README.md) above uses [element-pointers](tools/pointers/README.md), which you can also run by itself. It replaces `std` containers and sorts by ours. The `fast` containers move their elements, so it first follows every pointer, reference and iterator to an element, and only uses a `fast` type if none is used after the container may have changed. The others get the types that follow the standard. It then compiles the result and takes back what does not compile. It is built on Clang.

```sh
cmake -S tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers
build/pointers/element-pointers -p <folder with compile_commands.json>             # what can change
build/pointers/element-pointers --rewrite -p <folder with compile_commands.json>   # a patch. --apply changes the files
```

For coding agents there is a [skill](skills/stl-vibes/SKILL.md) that explains the library and this tool.

## Licence

Copyright 2026 the stl-vibes authors. Licensed under the [Apache License 2.0](LICENSE). The library itself, in `include/`, needs only the C++ standard library. A few benchmark programs, and one test, contain code or data from elsewhere under its own terms, listed in [bench/classic/LICENSES.md](bench/classic/LICENSES.md).
