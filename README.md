# stl-vibes

[![Tests](https://github.com/gkju/stl-vibes/actions/workflows/tests.yml/badge.svg?branch=main)](https://github.com/gkju/stl-vibes/actions/workflows/tests.yml?query=branch%3Amain)

**A faster STL for C++.** Drop-in `map`, `set`, `unordered_map`, `sort` and algorithms, built for the vector units of modern CPUs. Change a name, or let one command switch your whole project.

![Run time compared with std. 11 open-source projects are 1.11 times as fast on average, 23 classic algorithms 1.83 times](bench/images/speedup.png)

Timed against GCC's standard library on one Zen 5 core, the projects as whole programs. Some inputs get slower, down to 0.96×. We looked for projects that use the STL heavily, so they aren't a random sample. [Every input is below](#results).

- **Drop-in.** `vibes::map` and `vibes::set` keep the rules of C++11: elements never move, and pointers and iterators stay valid.
- **Automatic.** One command checks a project, switches it, and tests it again. It is a fixed set of rules: no LLM, no tokens, and the same input always gives the same result.
- **Broad.** The goal is to vectorise everything in the STL that can gain from it, in one library of plain headers.
- **It learns from your program.** [pogo++](#pogo-pgo-for-data-structures) records a run and picks the data structures that suit your keys.

C++20 · headers only · nothing to install · Apache 2.0 · **[experimental](#status)**

## Try it

### Speed up a whole project

```sh
# Ubuntu 26.04. On 24.04, 18 instead of 21
sudo apt install git pipx cmake ninja-build g++ clang-21 libclang-21-dev llvm-21-dev
pipx install git+https://github.com/gkju/stl-vibes
pipx ensurepath    # once, and then open a new terminal

cd path/to/project
stl-vibes check    # shows what would change, and changes nothing
stl-vibes switch   # changes the containers and sorts in your source
stl-vibes undo     # puts the original files back
```

On [bedtools](https://github.com/arq5x/bedtools2), `check` ends like this:

```
Can switch 62 of 62 containers and 21 algorithm calls, in 35 files

    56 fast        51 fastmap, 5 fastset
     6 standard    4 map, 2 multimap  (elements stay in place, as in std)
     0 left in std

Why these are not fast
  Two lookups with [] in one expression
    chromToId                                         bedpeToBam.cpp:168
  …

Nothing was changed.
```

`stl-vibes why chromToId` then shows the lines of code behind it.

`switch` builds the project and runs its tests before and after the change. If the new version doesn't build, or a test fails that passed before, the original files come back by themselves. It works with CMake, Makefiles and Ninja. The first run also builds the checker, which takes about a minute. [All commands](tools/README.md)

The checker is built on Clang and follows every pointer, reference and iterator to an element. Where none is used after the container may have changed, the container gets a `fast` type. Where it isn't sure, elements stay in place as in `std`, or `std` stays. It can miss a use, so run your own tests afterwards.

<details>
<summary>Without touching the source, for one build</summary>

This makes `std::map`, `std::set`, `std::sort` and others ours in one build folder:

```sh
stl-vibes wrap cmake -S . -B build-vibes
cmake --build build-vibes
```

It works with CMake, Ninja and Make, and only uses types that keep elements in place. It refuses to link a program if it finds a library that was built with the original containers and may exchange them. [How it works and what it can't do](tools/drop-in/README.md)

</details>

### Use it in your code

Clone this repository, point the compiler at its `include` folder, and change the names:

```diff
-#include <algorithm>
-#include <map>
+#include <vibes/map.hpp>
+#include <vibes/sort.hpp>

-std::map<std::string, int> stock;
+vibes::map<std::string, int> stock;

-std::sort(prices.begin(), prices.end());
+vibes::sort(prices.begin(), prices.end());
```

```sh
git clone https://github.com/gkju/stl-vibes
g++ -std=c++20 -O3 -march=native -Istl-vibes/include app.cpp -o app
```

### See it on your machine

This counts the words of a generated text and sorts them by frequency, first with `std::unordered_map` and `std::sort`, then with ours, and prints the seconds each one takes. On a Ryzen 9 9950X3D (Zen 5) with GCC 15.2, ours is about 1.8× as fast.

```sh
for lib in 0 2; do   # 0 is std, 2 is stl-vibes
  g++ -std=c++20 -O3 -march=native -Istl-vibes/include -DLIBRARY=$lib \
    stl-vibes/bench/classic/word_frequency.cpp -o words$lib
  ./words$lib 2000000 1
done
```

## What's inside

| Instead of | Use | What makes it faster |
| --- | --- | --- |
| `std::set`, `map`, `multiset`, `multimap` | `vibes::set`, … | [A B-tree with wide nodes](wiki/bminus.md) instead of one node per element. With 32-bit numbers, two AVX-512 comparisons check all 31 keys of a node |
| `std::unordered_set`, `unordered_map` | `vibes::unordered_set`, … | [One flat table](wiki/our-hash-tables.md) instead of linked lists. One instruction checks a group of up to 15 keys |
| `std::sort` | `vibes::sort` | [A vectorised quicksort](bench/sort/README.md) for integers of 16 to 64 bits, `float` and `double` |
| `std::find`, `count`, `copy_if`, `merge`, `inclusive_scan`, … | `vibes::find`, … | [AVX-512 versions](bench/sequence/README.md) for numbers in contiguous memory |
| A set or map of numbers that follow a pattern | `vibes::distset`, `distmap` | [Computes where a key is](wiki/profiled-sets.md) instead of searching for it. pogo++ finds the pattern |

What has no fast version, such as `vibes::sort` with your own comparison, goes to the standard library. The [conformance tracker](conformance/README.md) lists what is still missing, and the [illustrated wiki](wiki/README.md) explains how `std` and our versions work inside.

### Three levels of speed

Sets and maps come in two versions and hash tables in three, so you decide what to give up:

| | Pointers and references to elements | Iterators |
| --- | --- | --- |
| `vibes::set`, `map`, `unordered_*` | Valid until the element is erased, as in `std` | As in `std` |
| `fastset`, `fastmap`, `fast_unordered_*` | Valid only until the container next changes, because elements move | Find their element again after a change. Not in `fastset` and `fastmap` with keys that aren't plain data of up to 16 bytes, such as strings |
| `fastfast_unordered_*` | Valid only until the container next changes | None. `for_each` visits the elements. Faster than `fast_unordered_*` with long strings as keys, which its iterators copy |

Three more types give up something else, and win only where that fits. Their names are the opt-in, and [the benchmark page](bench/relaxed/README.md) says when to use which:

- `growset` and `growmap` can't erase, and take only numbers, pointers, and pairs, arrays or structs of them as keys. Keys that are close stay close in memory.
- `lazyset` and `lazymap` keep the order, but sort a part of it only when something walks there. For large sets that change more often than they are walked.
- `smallmap` keeps its first two elements in the object itself, for programs with very many tiny maps.

The iterators of the `fast` types differ from those of `std` in other ways too. The [ordered](wiki/bminus.md) and [hash](wiki/our-hash-tables.md) pages have the full rules. A relaxed type isn't always faster, so time both.

## pogo++: PGO for data structures

A compiler's profile-guided optimisation arranges code by what a program did in a test run. pogo++ does that for containers. It records the calls and their keys, replays them on trees, hash tables and sets that fit how the keys are spread, and names the fastest.

![bedtools intersect takes 32.2 ms with std and PGO, 32.7 ms with stl-vibes and PGO, and 26.9 ms with pogo++](bench/images/pogo.png)

In `bedtools intersect` it replaced one map by a bitset for the hot keys, with a tree for the rest. All three builds use the compiler's PGO. So does the average of 1.11× in the picture, which compares `std` with PGO and stl-vibes with PGO. These timings are from an older run, at commit ff42d03, where the average without PGO was 1.12×. pogo++ found something to change in 1 of our 11 projects, so expect it to help where numbers follow a pattern, and not elsewhere. It never swaps an ordered container for a hash table by itself.

One command records a run of your program, picks the types and switches the project:

```sh
stl-vibes pogo -- myprogram typical-input.txt
```

[What it does](tools/README.md#pogo-types-made-for-your-data), and [how to choose types by hand](wiki/profiled-sets.md#how-to-use-it)

## Results

![Speedup for all 49 inputs of the 11 projects, from 0.96 to 1.80 times](bench/images/inputs.png)

| Average speed relative to `std` | 11 real programs | 23 classic programs |
| --- | --: | --: |
| Only versions that keep the guarantees of `std` | 1.11× | 1.79× |
| Best version of the ordered containers for each program, as in the pictures | 1.11× | 1.83× |

- **What to expect:** the median project gains 1.05×. The three best, fastBPE, SymEngine and Assimp, carry the average, and without them it is also 1.05×. We looked for projects that use the STL heavily, so typical software gains less.
- **One input stands out:** HiGHS gains 1.80× on `large-int-bounds`, from one loop over a `std::multimap`. Without that input HiGHS is at 1.02×, and the average of all projects at 1.10×.
- **How the best version is chosen:** only where our checker finds it safe, on training inputs, and then timed on others. Hash containers always keep the guarantees of `std`, and an ordered container stays ordered. In this run all 11 projects use the versions with the guarantees of `std`, so both rows are the same for them.
- **What gains most:** the [classic programs](bench/classic/README.md) are short textbook ones that spend most of their time in containers and sorts. They range from 0.99× to 5.22×. Without the two that gain most, their averages are 1.63× and 1.67×. Dijkstra's algorithm uses a set in both versions, though a `priority_queue` is the usual choice. Without it the averages are 1.81× and 1.86×.
- **What loses most:** SymEngine's `expand7` runs at 0.96×. The other losses are 1% or less.
- **The one command** makes its own choices, so its results differ. On inputs of bedtools, HiGHS and Ninja it ran between 0.96× (`bedtools merge`) and 1.80× (`large-int-bounds`).
- **Conditions:** one core of a Ryzen 9 9950X3D, GCC 15.2, `-O3 -march=znver5`, the library at commit 61e7db0. Boost was on and the clock wasn't fixed. [How we measure](bench/README.md)

This is a drop-in improvement for the STL, not for state-of-the-art specialised libraries. Those may be as fast or faster, and so may code rewritten around the right data structure.

## Status

**Experimental.** The library is young, its interfaces may still change, and it may have bugs. Test your program with it before you rely on it. It has been tested and timed under Linux with GCC 15 and Clang 21, on an AMD Zen 5.

**AVX-512 is where the speed is today.** The compiler flags decide what is used, for example `-march=native`:

| Your processor has | What you get |
| --- | --- |
| AVX-512 F, BW and VL | All vector code. DQ, VBMI, VBMI2 and VP2INTERSECT are used too where they help |
| AVX2, as in `-march=x86-64-v3` | Vector code for trees, hash tables, sorts, searches and filters, with smaller gains than AVX-512. The other algorithms go to the standard library or plain loops. [Which ones, and what loses](bench/levels/README.md) |
| SSE4.2, as in `-march=x86-64-v2`, or less | Correct answers, but **not the speedups above**. Trees and hash tables have some vector code. Sorts and algorithms go to the standard library or plain loops |

For questions and bug reports, open an issue or write to root@gkju.dev.

## What's next

- **More processors:** the rest of the vector code for AVX2, AVX10.2, and the AVX-512 extensions of Zen 5 that we don't use yet.
- **More of the STL:** a vectorised `priority_queue` comes first.
- **Into the compilers:** we want to add vectorisation passes to Clang and GCC, and to turn our gains into reusable optimisation and rewrite rules. Ordinary code could then gain without switching to our types. [What we have in mind](ROADMAP.md#beyond-the-standard-library)
- **Later:** dense linear algebra such as BLAS, and ports to Rust, Node.js and Go.

The [roadmap](ROADMAP.md) has the details.

## Reference

<details>
<summary>All headers</summary>

| Header | Contents |
| --- | --- |
| [set.hpp](include/vibes/set.hpp), [map.hpp](include/vibes/map.hpp) | `vibes::set`, `multiset`, `map` and `multimap`, following C++23 |
| [fastset.hpp](include/vibes/fastset.hpp), [fastmap.hpp](include/vibes/fastmap.hpp), [fastbuffer.hpp](include/vibes/fastbuffer.hpp) | `fastset` and `fastmap`, and [versions for sets that mostly change](wiki/bminus.md), such as `lazyset` |
| [unordered.hpp](include/vibes/unordered.hpp) | `vibes::unordered_set`, `unordered_multiset`, `unordered_map` and `unordered_multimap`, following C++23 |
| [fast_unordered.hpp](include/vibes/fast_unordered.hpp) | `fast_unordered_*` and `fastfast_unordered_*`. They grow piece by piece, without long pauses. [Where they are slower than `std`](bench/unordered/README.md) |
| [grow.hpp](include/vibes/grow.hpp), [small.hpp](include/vibes/small.hpp) | `growset` and `growmap`, which only grow, and `smallmap` for very many tiny maps. [When to use them](bench/relaxed/README.md) |
| [distset.hpp](include/vibes/distset.hpp), [distmap.hpp](include/vibes/distmap.hpp) | Sorted containers for numbers that follow a pattern. Keys that don't follow it go to a tree inside. [Measurements](bench/distribution/README.md) |
| [record.hpp](include/vibes/record.hpp), [tuned.hpp](include/vibes/tuned.hpp) | A recorder for the calls a program makes, and `tuned_set` and `tuned_map`, whose type [pogo++](tools/profile/profile.cpp) picks from the recording |
| [algorithm.hpp](include/vibes/algorithm.hpp) | Search, filters, replacement, transforms, merges and sort. [What is vectorised](bench/sequence/README.md#current-coverage) |
| [numeric.hpp](include/vibes/numeric.hpp), [memory.hpp](include/vibes/memory.hpp) | Sums, dot products, scans, differences and `iota`. Filling raw storage |
| [sort.hpp](include/vibes/sort.hpp) | `vibes::sort`, for `std::less` or `std::greater`. Everything else goes to `std::sort` |
| [heap_sort.hpp](include/vibes/heap_sort.hpp) | `vibes::heap_sort`, in place and never quadratic. `sort` is faster, and uses it for small ranges when its pivots are bad |
| [samplesort.hpp](include/vibes/samplesort.hpp) | `vibes::samplesort`, in place, for 32- and 64-bit keys. On one thread `sort` is faster |
| [parallel_sort.hpp](include/vibes/parallel_sort.hpp) | `vibes::parallel_sort`, the same on several threads. Worth it from about a million keys |

Ordered containers, `unordered_set` and `unordered_map` also have `count_present`, which looks up many keys at once. See the [lookup study](bench/uarch/README.md).

</details>

<details>
<summary>The checker by itself, and coding agents</summary>

[element-pointers](tools/pointers/README.md) is the checker behind the one command. You can also run it by itself:

```sh
cmake -S stl-vibes/tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers
build/pointers/element-pointers -p <folder with compile_commands.json>             # what can change
build/pointers/element-pointers --rewrite -p <folder with compile_commands.json>   # a patch. --apply changes the files
```

For coding agents there is a [skill](skills/stl-vibes/SKILL.md) that explains the library and this tool.

</details>

<details>
<summary>Running the tests</summary>

Each folder in [tests](tests) is a CMake project of its own, such as `sequence`, `sort`, `ordered`, `unordered` and `distribution`:

```sh
cmake -S tests/sort -B build/sort -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/sort && ctest --test-dir build/sort -j8 --output-on-failure
```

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

## Licence

Copyright 2026 the stl-vibes authors. Licensed under the [Apache License 2.0](LICENSE). The library itself, in `include/`, needs only the C++ standard library. A few benchmark programs, and one test, contain code or data from elsewhere under its own terms, listed in [bench/classic/LICENSES.md](bench/classic/LICENSES.md).
