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

For questions and bug reports, open an issue or write to root@gkju.dev.

## Switch a whole project

```sh
sudo apt install cmake ninja-build g++ clang-18 libclang-18-dev llvm-18-dev   # Ubuntu 24.04. On 26.04, 21 instead of 18
python3 stl-vibes/tools/switch.py path/to/project
```

This builds a CMake or Ninja project, checks every `std` container in it, changes the source in place, builds it again and runs its tests before and after. It needs no LLM and no tokens. Where it finds no pointer, reference or iterator that is used after the container may have changed, it picks a `fast` type. It can miss a use, so run your program's tests afterwards. Where it isn't sure, it picks a type that keeps elements in place, as `std` does, or leaves `std` there. If the build or a test fails, the original files come back, and `--undo` brings them back at any time. [How to use it](tools/README.md)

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
| `fastset`, `fastmap`, `fast_unordered_*` | Valid only until the container next changes, because elements move | They remember their key and look for it again after a change. In `fastset` and `fastmap` this works for plain keys of up to 16 bytes. With other keys, such as strings, every change ends them. Those of `fastset` give a copy of such a key. The others refer to the element until the next change, those of maps as a pair of references |
| `fastfastset`, `fastfastmap`, `fastfast_unordered_*` | Valid only until the container next changes | None. `for_each` visits the elements |

The [ordered](wiki/bminus.md) and [hash](wiki/our-hash-tables.md) pages have the full rules.

Our headline numbers follow these rules:

- **Hash containers are always the ones that keep the guarantees of `std`.** Real programs use those guarantees. An LRU cache, for example, keeps pointers to its elements.
- **Ordered containers use the best of the three versions** for each program, because a relaxed one isn't always faster.
- **An ordered container stays ordered.** Where a program never uses the order, a hash table can be faster, but swapping one in would compare two different things. No headline number does that.
- **An ordered container is relaxed only where the code allows it.** A [checker](tools/README.md) built on Clang reads the program and looks for pointers, references and iterators that are used after a change. We use a relaxed type only where it finds none, and only if the program's output stays the same. The checker can miss a use, for example in code that it doesn't read, so it is strong evidence but not a proof.
- **Chosen on one input, timed on another.** The choice is made on training inputs, and stays fixed when we time.
- **Both averages.** Next to the headline number we give the average with only the types that keep the guarantees of `std`.
- **The [one command](#switch-a-whole-project) is not what the table shows.** It also picks relaxed hash tables where it finds them safe. We timed its result separately on inputs of bedtools, HiGHS and Ninja, with one link order. It ran between 0.93× (Ninja's manifest parser) and 1.79× (one HiGHS input).

| Speed relative to `std`, higher is better | 11 real programs | 23 classic programs |
| --- | --: | --: |
| Only versions that keep the guarantees of `std` | 1.13× | 1.76× |
| Best version of the ordered containers for each program, hash containers that keep the guarantees of `std` | 1.12× | 1.81× |

The real programs are open-source ones such as Assimp and HiGHS, timed as a whole. The [classic programs](bench/classic/README.md) are short textbook ones that spend most of their time in containers and sorts, so they gain more. They range from 1.00× to 5.20×. Without the two that gain most, their averages are 1.60× and 1.65×.

For the real programs, the two rows differ only in bedtools. The relaxed type was faster there on the training inputs, but slightly slower on average on the timed ones.

<details>
<summary>Each real program, and how we timed them</summary>

With only the versions that keep the guarantees of `std`:

| Program | Speed relative to `std` | Lowest and highest input |
| --- | --: | --: |
| fastBPE | 1.54× | 1.54× to 1.54× |
| SymEngine | 1.25× | 0.98× to 1.48× |
| Assimp | 1.24× | 1.23× to 1.25× |
| HiGHS | 1.14× | 1.00× to 1.81× |
| OpenFst | 1.11× | 1.08× to 1.18× |
| Draco | 1.09× | 1.01× to 1.17× |
| Cppcheck | 1.04× | one input |
| Gmsh | 1.03× | 1.00× to 1.08× |
| GEOS | 1.03× | 0.99× to 1.15× |
| bedtools | 1.01× | 0.95× to 1.07× |
| Clipper2 | 1.00× | one input |

- **Between sessions, a program's result moves by 1 to 2%.** We timed Assimp and OpenFst again on another occasion, and the same builds gave 1.23× and 1.10×.
- **Largest loss:** `bedtools merge` runs at 0.95×, and at 0.94× with the relaxed type.
- **Averages:** the geometric mean over the inputs of a program, then over the programs, so every program counts the same.
- **Small differences can come from code layout.** Where the linker puts a function can change the time by several percent. So we take the median of five link orders for eight of the real programs. fastBPE, OpenFst, Clipper2 and the classic programs have one, so differences of a few percent there may mean nothing.
- **Machine:** one core of a Ryzen 9 9950X3D with 32 MB of L3 cache, under WSL, with GCC 15.2 and `-O3 -march=znver5`. Gmsh also has `-ffp-contract=off`, in both versions.
- **Version:** the library at commit ff42d03. Changes merged after it are not in these numbers.
- **Only the types change, with three exceptions.** The first two are no longer needed:
  - Assimp got one `reserve(64)`. It has an equality that calls some vertices equal although their hashes differ, which the standard forbids. Without the `reserve`, our smallest tables found one more match than `std` at that commit, and the output had one vertex fewer in 435,698. They now compare the hashes as well. At 34270aa Assimp runs unchanged, gives the same vertices as with `std`, and is 1.23× as fast.
  - OpenFst is built without exceptions, so two `throw` statements in our library were changed to call the function that `std` calls there. At 34270aa the library needs no change for it. The output is the same byte for byte, and OpenFst is 1.10× as fast.
  - Gmsh keeps the hash containers of `std`, because its mesh depends on the order in which they are walked.

</details>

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
- **Hash tables:** for `unordered_*`, [Boost's `unordered_flat_map`](https://bannalia.blogspot.com/2022/11/inside-boostunorderedflatmap.html) by Joaquín M López Muñoz. For the fast ones, [extendible hashing](https://doi.org/10.1145/320083.320092) by Ronald Fagin, Jurg Nievergelt, Nicholas Pippenger and H. Raymond Strong, and the overflow counts of [F14](https://engineering.fb.com/2019/04/25/developer-tools/f14/) by Nathan Bronson and Xiao Shi. Strings are hashed by folding 128-bit products, as in [wyhash](https://github.com/wangyi-fudan/wyhash) by Wang Yi.

Thank you to all of them.

## Without editing code

An experimental command makes `std::map`, `std::set`, `std::sort` and others ours for one build of an existing project:

```sh
python3 stl-vibes/tools/drop-in/drop_in.py cmake -S project -B build-vibes
cmake --build build-vibes
```

It works with CMake, Ninja and Make, and refuses to link a program if it finds a library that was built with the original containers and may exchange them. See [how it works and what it can't do](tools/drop-in/README.md).

## Sequences

The [sequence guide](bench/sequence/README.md) lists the classic and ranges algorithms, numeric and raw-storage operations, SIMD paths, fallbacks and benchmark commands. The [lookup study](bench/uarch/README.md) covers the ordered and unordered containers, including the non-standard `count_present` operation on ordered containers, `unordered_set` and `unordered_map`.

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
| [fast_unordered.hpp](include/vibes/fast_unordered.hpp) | `vibes::fast_unordered_set` and `fast_unordered_map`, whose elements may move and whose iterators find theirs again. They grow piece by piece, without long pauses. `fastfast_unordered_*` have no iterators |

They need C++20, and use AVX-512 or SSE2 if there is any. See the [design](wiki/our-hash-tables.md) and the [measurements](bench/unordered/README.md), including where they are slower than `std`.

```sh
cmake -S tests/unordered -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

## pogo++ and sets that know your data

**pogo++ picks data structures from a recorded profile.** A compiler's profile-guided optimisation (PGO) arranges code by what a program did in a test run. pogo++ does that for containers: it records the calls and their keys, replays them on trees, hash tables and the sets below, and names the fastest. It never swaps an ordered container for a hash table by itself.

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

## Future work

None of this is started. The [roadmap](ROADMAP.md) has the details, and what comes before it.

- **Dense linear algebra:** the BLAS routines and similar libraries.
- **Other languages:** ports to Rust, Node.js and Go.

## Licence

Copyright 2026 the stl-vibes authors. Licensed under the [Apache License 2.0](LICENSE). The library itself, in `include/`, needs only the C++ standard library. A few benchmark programs, and one test, contain code or data from elsewhere under its own terms, listed in [bench/classic/LICENSES.md](bench/classic/LICENSES.md).
