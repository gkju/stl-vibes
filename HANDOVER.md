# Handover

State of 31 December 2026, `main` at a36b443. Everything needed to continue is in this repository.

**The goal:** make the parts of the STL that large C++ projects have in common faster, without changes to their code. All projects that were profiled so far may be tuned on. Once something is tuned on them, the next honest average needs projects that nobody has looked at.

| Read | For |
| --- | --- |
| [Start here](#start-here) | The first half hour on a new machine |
| [What to do next](#what-to-do-next) | Seven tasks in order, what each rests on and where it can fail |
| [Unmerged branches](#unmerged-branches) | What is ready, and whether it still merges |
| [handover/targets.md](handover/targets.md) | Which STL parts are hot in more than 50 real projects, where we win, and what to tune |
| [handover/gaps.md](handover/gaps.md) | What was never profiled or read in assembly, where the containers are bloated, and which promise costs what |
| [handover/results.md](handover/results.md) | How far to trust each result, traps when timing, **ideas that were tried and dropped**, known losses |
| [AGENTS.md](AGENTS.md) | How to build and test, and the rules |

## Start here

Ubuntu 26.04 has all of it, also under WSL. The published numbers come from GCC 15.2 and Clang 21.

```sh
sudo apt install g++-15 clang-21 cmake ninja-build git python3
git clone https://github.com/gkju/stl-vibes && cd stl-vibes

# 1. Tests of the hash tables and algorithms. For the ordered containers use tests/ordered, the largest.
for t in unordered sequence; do
  cmake -S tests/$t -B build/$t -G Ninja -DCMAKE_BUILD_TYPE=Release -DVIBES_ARCH=native -DCMAKE_CXX_COMPILER=g++-15
  cmake --build build/$t && ctest --test-dir build/$t -j8 --output-on-failure
done

# 2. A first look, then every operation that loses to std here. The full one takes a while, so try part 1 first.
python3 bench/levels/run.py --work /tmp/levels --march x86-64-v3 --compilers g++-15 --parts 1 --cpus 2 --rounds 3 --below 0.95
python3 bench/levels/run.py --work /tmp/levels --march x86-64-v3 --compilers g++-15,clang++-21 --cpus 2 --below 0.95
```

- **Keep the output of step 2.** It is the first result on that processor, and the list to work from. Nothing was ever timed on a Zen 3 or on any Intel laptop.
- The repository uses SHA-256 commit IDs. `git` handles that, some graphical tools don't.
- Read [the traps](handover/results.md#traps-that-gave-us-wrong-results) before you time anything of your own.

## Where things are

| Folder | Contents |
| --- | --- |
| `include/vibes` | The library. `detail/bminus_*` is the tree under all ordered containers, `pinned_core` makes the compliant ones of it, `inline_core` the fast ones. `hash_table`, `multi_table` and `unordered.hpp` are the compliant hash tables, `segments` and `dense_core` the fast ones. `detail/simd`, `sort_simd` are AVX-512, `detail/narrow*` AVX2 and SSE4.2 |
| `tests` | One CMake project for each part |
| `bench` | One folder for each part, with its results. `bench/levels` compares AVX2 and SSE4.2 with `std` and is the best first run on a new machine |
| `tools` | `stl-vibes`, the command that switches a project (`switch.py` behind it), `pointers` (the checker that finds where fast types are safe), `profile` (pogo++), `drop-in` (swaps types in a build without edits) |
| `wiki` | How `std` and our versions work inside. [bminus.md](wiki/bminus.md) and [our-hash-tables.md](wiki/our-hash-tables.md) are worth reading before you change a container |
| `conformance` | What of the standard is there and what isn't |

## The machine

**Without AVX-512 the library runs its AVX2 code,** which has had the least attention. Check with `grep -o 'avx2\|avx512[a-z_0-9]*' /proc/cpuinfo | sort -u`. AVX-512 code can still be compiled there, and tested with [Intel's SDE](https://www.intel.com/content/www/us/en/developer/articles/tool/software-development-emulator.html) as CI does, but not timed.

| | Desktop with Zen 3 (Ryzen 9 5950X) | Laptop with Panther Lake (such as the Core Ultra 9 386H) | Where the numbers so far come from |
| --- | --- | --- | --- |
| Flags | `-march=znver3`: AVX2, no AVX-512 | `-march=pantherlake`: AVX2 and AVX-VNNI, no AVX-512 | Ryzen 9 9950X3D, `-march=znver5`: AVX-512 |
| Cores | 16 equal ones, in two groups of 8 with 32 MB of L3 each. 512 KB of L2 a core, half of a Zen 5's | 4 fast, 8 smaller and 4 slow low-power ones, no second thread | 16, with 96 and 32 MB of L3 |
| Good for | Decisions about AVX2. Steady clock, equal cores | Whether the same choices hold on Intel. Results of one kind of core say nothing about the others | Published numbers |
| Watch out for | A run that moves between the two groups. All limits that depend on L2, because they were set on a larger one | Heat, battery, and the move between kinds of cores. `lscpu -e` shows them by their maximum speed | – |

1. **Pin every timing** with `taskset -c N`, and use both kinds of cores on the laptop, one after the other. Under WSL, `taskset` pins only inside the virtual machine, and Windows may still move it.
2. **Let versions run in turns within each round** and compare medians of the ratio, not absolute times from different hours. Plug a laptop in.
3. **See if counters work:** `perf stat -e cycles,instructions,branch-misses true`. If they do, `L1-icache-load-misses` is the first thing to look at, because much here was decided on times alone.
4. **Don't build with `-march=native` for results you compare with others.** `x86-64-v3` gives the same code on all three machines.

## What to do next

In this order. Tasks 1 to 3 were chosen by the owner. The rest is a judgement by expected gain, so change it if the first run on the new machine says otherwise.

| # | Task | Rests on | Where it can fail |
| --: | --- | --- | --- |
| 1 | [Fewer allocations in small sets and maps](#1-small-sets-and-maps) | Exact counts. Ordered containers are used in 16 of 30 profiled projects, mostly small ones where we looked | What helps one size costs another. Every size from 1 to 32 has to be timed, also mixed |
| 2 | [Faster without AVX-512](#2-faster-without-avx-512) | Losses measured on Zen 5 with AVX2 | Constants that are right on one processor and wrong on the next |
| 3 | [Faster relaxed containers](#3-faster-relaxed-containers) | In 25 geometry, solver and build projects about 95% of all sets and maps never erase | One test fails with GCC 14.2 and AVX-512, cause unknown. Timed in the cloud only |
| 4 | [Priority queue](#4-priority-queue) | Dijkstra 2.5 times as fast on average on Zen 5 with AVX-512 | Tiny queues and a few programs lose. The AVX2 version is new, not reviewed and timed once in the cloud |
| 5 | [Sorts of records with an own order](handover/targets.md#1-sorting-records) | 5% to 27% of the time in six real projects, and we change nothing there | The key has to be known. The easy way needs a change in the program |
| 6 | Less code for each container type ([gaps](handover/gaps.md#code-size)) | A `map<int, int>` is 36 KB against 3. Probably the cause of our largest loss, SymEngine's `expand7` | A large change. Neither of the two small patches was timed |
| 7 | [Branches that only lack a timing](#unmerged-branches) | Reviewed, gains measured in the cloud | Cloud timings were wrong by a factor of 2 before |

Later: `find` of 5 to 12 elements with AVX-512 and Clang, which is about 1 ns behind `std`. With the vector search in a function of its own it took 15 to 36% less time on a cloud Xeon. With AVX2 that [cost more than it won](handover/results.md#tried-and-dropped), so time 16 to 30 elements too, on a Zen 5. Also finds of strings, pairs and pointers in hash tables ([targets](handover/targets.md#3-finding-strings-pairs-and-pointers-in-hash-tables)), how memory is laid out over the banks of the DRAM (`bench/allocators/memory.cpp` on the branch `allocators`, asked for by the owner and never run), and Clang with libc++, where a good 60 of std's own tests still fail. About 50 check details of libc++.

### 1. Small sets and maps

- **Goal:** no more allocations and bytes than needed from 1 to 16 elements, and no size slower than `std` from making to freeing.
- **What we know, exactly:** [bench/allocations](bench/allocations/README.md) counts it. Ours take 1 to 5 allocations up to 32 elements where `std` takes one for each element. But `unordered_map<int, int>` with 2 to 4 numbers takes 368 bytes against 176 to 240, `fast_unordered_map` 224 for a single one, and assigning a `fast_unordered_*` allocates every time.
- **What we know about time:** 104 of 816 cases lose to `std`, all with 49 keys or fewer. The worst is `find` in a `set` of one key with Clang and AVX2, 0.12 of `std`'s speed.
- **What the standard allows:** the compliant types can't keep elements inside the object, because references have to stay valid when it is moved or swapped. The table and links can go inside. The `fast*` types may keep elements inside.
- **Next steps:** the list in [bench/allocations](bench/allocations/README.md#what-can-go-and-what-cant). First `unordered_*` of integers without a table up to 4 or 8 keys, then assignments that keep the block.
- **Don't repeat:** a branch for exactly one key (PR 114 and a second try). It wins alone, and falls to 0.33 of `std`'s speed when sizes 1 and 2 take turns.
- **Finished when:** in `count.cpp` no type takes more bytes than `std` from 2 elements on, and assigning between equal sizes takes no allocation. SymEngine's `series` doesn't get slower, and `bench/levels` shows no new loss at 4 elements. `bench/ordered/tiny.cpp` times 1 to 8, but its keys are evenly spaced, so give it random ones first.

### 2. Faster without AVX-512

- **Goal:** with `-march=x86-64-v3` no operation loses to `std`, and the algorithms that only have AVX-512 code get AVX2 code where that wins.
- **What is there:** trees, hash tables, sorts of 4- and 8-byte numbers, searches, filters and extremes. [bench/levels](bench/levels/README.md) has the numbers and the losses. On a Zen 5, containers are at 3.1× (GCC) and 3.0× (Clang) of `std` on average over that benchmark, with no operation behind `std` when averaged over its sizes, sorts at 3.5× to 23×.
- **How far to trust it:** the averages are medians of three rounds with random keys. What still loses is short algorithm calls, searches that repeat, and lookups in a regular order. The constants come from a Zen 5 and a cloud Xeon, also a Zen 3 for binary searches. None are from a laptop. The assembly and counters cover `contains` of 64-bit keys (PR 131) and [binary searches in mold](handover/results.md#avx2-bounds-in-mold).
- **Newest change:** PR 127 lets short calls start later, for elements written just before, and has shorter filters and `equal_range`. Timed on Zen 5 with AVX2 and AVX-512, one to three rounds, where rows move by about 1 ns. Below the starts, elements written long ago are now level with `std` instead of 1 to 3 ns ahead. `bench/sequence/written.cpp` times them, and the guide in `bench/sequence/README.md` says how to choose the constants.
- **Since then:** PR 131 made `contains` of `set` and `map` with 64-bit keys 1.2 to 1.35 times as fast from 49 to 4,096 keys, by comparing all keys of a leaf at once ([results](handover/results.md)). Try the same for `find`, for 32-bit keys, and for `fastset`: they still look at 8 keys at a time.
- **Branch:** `searches-outside-the-cache`: binary searches that compare in three places at once. Overtaken by [prefetching](handover/bounds.md#the-simpler-search).
- **Next steps, in this order:**
  1. Run `bench/levels` as above, then time the start sizes with `written.cpp`, as its guide says. They are the constants that end on `_start`, and `bounds_end`, in `detail/narrow_algorithms.hpp`. Nobody has measured them on a laptop. Any value gives right answers, so they can be changed without fear. PR 127 lists what still loses on the Zen 5: `find` of a number that is there with Clang (2 to 4 ns at 16 to 48 elements), `equal_range` of 8 elements (1.4 ns), `remove_copy` and `unique_copy` at 16 to 20 (2 ns), `minmax_element` on repeating inputs (up to 11 ns).
  2. Check the [shorter binary search](handover/results.md#avx2-bounds-in-mold) on other processors. It prefetches instead of guessing. Check arrays in the cache, where that only costs time, and [predictable keys on GCC](handover/bounds.md#the-simpler-search). [Time cold copies and a read through the answer](bench/sequence/README.md#binary-searches-followed-by-a-load) too. A small array can be cold, and a warm search can still hold up a load from memory.
  3. `mismatch`, `equal` and `lexicographical_compare` on 12 to 64 elements of 8 bytes outside the cache are 3 to 10 ns behind `std` (measured with AVX-512). Nobody has looked why. First guess: one wide load needs two cache lines where `std` can answer from the first.
  4. Port what has no AVX2 code: merges, set operations, prefix sums, transforms, `search`, stable partitions, partial sorts, and filters and sorts of 1- and 2-byte numbers. Start with what [real projects use](handover/targets.md).
- **Finished when:** `bench/levels --march x86-64-v3 --below 0.95` prints nothing that repeats over three runs, on both kinds of cores of the laptop, and the tests pass for v2 and v3 with both compilers.

### 3. Faster relaxed containers

- **Goal:** containers that give up some promises and are clearly faster for it, and fewer of them. Today the relaxed types overlap.
- **Branch:** `relaxed-containers`. It adds `growset`/`growmap` (hash tables that never erase), `lazyset`/`lazymap` (cheaper changes, dearer iterators), `smallmap` (two elements inside the object), pogo++ support and `bench/relaxed`. Its `bench/relaxed/COSTS.md` says what each promise costs and where the new types lose.
- **What we know:** "any pattern of keys" is the dearest promise, erasing is nearly free, and iterators cost the `fast` types nothing, except in hash tables with long strings. In 25 geometry, solver and build projects about 95% of all sets and maps never erase.
- **How far to trust it:** times are from a shared cloud Xeon. One early state was timed on a Zen 5, the last three commits not at all. Instruction counts are exact. The first eleven commits were reviewed, the last three only read.
- **Next steps:**
  1. Find out why `grow_0` and `grow_1` in `tests/relaxed` fail with GCC 14.2 and `-march=x86-64-v4` (details in COSTS.md). It is either the compiler or undefined behaviour in our code. Don't merge before that is known.
  2. Test many old iterators of `lazyset` against `std::set` through random changes, moves and swaps, and readers under ThreadSanitizer.
  3. `bench/relaxed/compare.sh WORK CPU` times the types with and without iterators in turns, about 5 minutes. It was decided to merge the pairs if they are equally fast: `fastfastset`, `fastfastmap` into `fastset`, `fastmap`, and `fastwrite*` into `lazy*`. The one run on the Zen 5, of an older state, had `fastset` filling 1.4 times slower than `fastfastset`, so look at the `fill` and `change` rows. The branch `relaxed-containers-merged` does the merge on top. Since PR 120, `tests/ordered/tiny.cpp` has a line for `fastfastset`, which has to go then. `fastfast_unordered_*` stays.
  4. Look at `vibes::set`: filling it takes about four times as many page faults per key as `fastset`.
- **Finished when:** tests pass with GCC and Clang, with and without AVX-512 and with sanitizers, no type is slower than the one it replaces by more than 5% in the rows of `compare.sh`, and the README lists fewer relaxed types than today.

### 4. Priority queue

- **State:** the branch `priority-queue` is reviewed and merges into a36b443 without conflicts. Merge all of its commits or none. It replaces `std::priority_queue` for numbers, pointers and pairs of them, and with `vibes::by<&event::time>` for types of your own.
- **Two branches:** `priority-queue-avx2` is `priority-queue` merged with `main`, and two more commits: AVX2 code where there is no AVX-512, and another way to exchange elements of more than 64 bits, which is faster on a Zen 5. Work on this one. Its tests pass for v3 and v4 with GCC 14 and Clang 18, and for v3 with the sanitizers, but nobody has reviewed the two commits. On `priority-queue` alone the queue is `std::priority_queue` itself without AVX-512, and `variants` doesn't build there.
- **On Zen 5 with AVX-512,** GCC / Clang, times as fast as `std`, 31 December:

  | | `priority-queue` | With the new exchange |
  | --- | --: | --: |
  | Dijkstra, 8 programs | 2.30 / 2.40 | 2.54 / 2.59 |
  | A* | 1.62 / 2.35 | 2.49 / 2.89 |
  | Events as pairs, 10,000 sources | 1.81 / 2.45 | 3.68 / 4.08 |
  | Huffman, 256 symbols | 0.53 / 1.04 | 0.92 / 1.54 |
  | Huffman, 500,000 symbols | 2.42 / 3.16 | 4.76 / 5.12 |

- **With AVX2,** in the cloud, one run: Dijkstra 1.1 to 1.9 / 1.5 to 2.4 times as fast as `std`, on average 1.5 / 1.9. Running median 3.3 / 3.2. On the Zen 5 an earlier form of the code had 1.49 / 2.31 for Dijkstra, but built for `znver5`, so it says little about a Zen 3, where nothing was timed.
- **What loses:**
  - One element: about half as fast as `std` for a push and pop in a used queue, 1.5 to 3 ns, and up to 7 ns for pairs with GCC.
  - 2 million falling pushes with 10 pops: 0.59 / 0.39 with AVX-512, 0.96 / 0.56 with AVX2.
  - Rising numbers: 1.5 to 1.8 times `std`'s time with 2 and 3 elements, and with Clang 1.3 to 1.9 times up to 33.
  - **AVX2 with GCC, for `double` and pairs:** down to 0.49 for Dijkstra with 1,000 vertices and 0.27 for Huffman with 256 symbols on the Zen 5, 0.55 for Huffman and 0.67 for two pairs in the cloud.
- **How far to trust it:** two turns on the Zen 5, one core. Large factors repeated, the largest programs are noisy: `std` against itself went as far as 0.84. The cloud Xeon was 2 to 5% slower with the new exchange, so it's open if other processors should get it.
- **Next steps:**
  1. Time it on the new machine. `variants` takes about 2 minutes. Its column `few 8` is the library again and shows how much the timings vary.
     ```sh
     for p in programs operations variants; do g++-15 -std=c++20 -O3 -march=x86-64-v3 -Iinclude bench/queue/$p.cpp -o /tmp/$p; done
     taskset -c 2 /tmp/programs; taskset -c 2 /tmp/operations; taskset -c 2 /tmp/variants
     ```
  2. The losses with GCC and AVX2, Huffman and pairs first: read the loop for queues of 1 to 8 elements in assembly, and count its instructions against Clang's. Nobody has read the new exchange in assembly either.
  3. The values in `struct tuning` in `detail/run_heap.hpp` are right for the Zen 5: no other was more than 1.4% better over 36 workloads. Choose them again for AVX2. Any value gives right answers. Untried: four registers in a node only for elements of up to 64 bits.
  4. Teach `tools/pointers`, `tools/drop-in` and the conformance tracker the type. Until the losses are cured, don't let a tool swap it in by itself.
- **Finished when:** push and pop together lose at no size from 2 elements on by more than 5%, and Dijkstra gains on Zen 5 and on one processor without AVX-512.

## Before a change goes in

1. Both compilers, `VIBES_ARCH` v2, v3 and v4, for the folder in `tests` that you touched. Once with `-DVIBES_SANITIZE=ON` and Clang.
2. `tests/standard/run.py` if a container or algorithm changed. A pull request does all of this on GitHub, for free, so the PC only needs a quick check.
3. Old against new against `std`, in turns, at 1 to 32 elements and at 1,000 and 100,000, for keys that repeat and keys that don't, and for elements written just before.
4. Read the loop in assembly, and count cycles and wrong branches in a run of their own.
5. One whole program with 8 or more link orders if you claim a gain below 5%. `bench/programs` on the branch `repeat-real-programs` builds the 11 published ones.
6. Say what gets slower, in the pull request too.

## To do: consider removing

Decided on 30 December 2026: all of these stay for now. Their removal is to be considered later, and nothing goes without the owner's yes. Until then keep them working, but don't spend time on tuning them.

- [ ] **`fastfastset`, `fastfastmap`, `fastwriteset`, `fastwritemap`:** overlap with `fastset`, `fastmap` and `lazy*`. Only once `bench/relaxed/compare.sh` shows equal speed, see [task 3](#3-faster-relaxed-containers).
- [ ] **`fastbufferset`, `fastbuffermap`:** only help very large sets that mostly change. No real program we profiled needed them.
- [ ] **`samplesort` and `heap_sort` as public functions:** slower than `sort` on one thread. `parallel_sort` and `sort` use them inside, so the code stays.
- [ ] **`shim` as a tool of its own:** `tools/drop-in` does the same and more. It uses the headers in `shim`, so those have to move there first. The shim alone also works with C++11 to C++17.
- [ ] **`count_present`:** not in the standard, and no project we profiled uses it. It does save 67 to 78% of the time where many keys are looked up at once.

## Unmerged branches

"Zen 5" means timed on a Ryzen 9 9950X3D, "cloud" on a shared Xeon.

**Merging:** a branch merges into a36b443 without conflicts unless its row says otherwise. Where only `wiki/index.html` conflicts, run `python3 wiki/build.py`. Patches from before 29 December may use `calm<>`, `calm_end<>` or `busy<>` without `()`, which compiles and is always true, so search for that.

**Before you open a pull request from a branch, look at its newest commit** (`git log -1`). If the message says `[skip ci]`, GitHub runs no tests for it. That is so for six of these branches. Any new commit without those words starts them, such as the one that brings the branch up to `main`.

| Branch | What | Reviewed | Timed | Advice |
| --- | --- | --- | --- | --- |
| `relaxed-containers` | `growset`, `lazyset`, `smallmap` and the cost of each promise | All but the last three commits | Cloud, one old state on Zen 5 | See [task 3](#3-faster-relaxed-containers) |
| `relaxed-containers-merged` | The same with fewer types | Read only | Cloud | Only if the pairs are equally fast. Conflicts in `bench/ordered/writes.md` and `wiki/index.html` |
| `searches-outside-the-cache` | Binary searches that compare in three places at once | No | Cloud | See [task 2](#2-faster-without-avx-512) |
| `short-calls-in-whole-stores` (PR 125) | Short filters write whole vectors, `remove` and `unique` write nothing while all stays | Without the last commit | Zen 5 | Merge after a review. Reading right after a `remove` still loses up to 5 ns at 12 to 32 elements, `partition` of 2 to 7 with Clang 1 to 2 ns |
| `smaller-distset` (PR 126) | `distset` objects of 120 instead of 264 bytes | Yes | Zen 5 | Merge if small ones matter: copies and loops 10 to 40% faster, finds in many small sets 5% slower, up to 17% with Clang |
| `copy-equal-keys` | Large `unordered_multi*` copied and assigned faster, as PR 121 does for `unordered_*` | Yes | Cloud | Time, then merge |
| `count-equal-keys` | `count(k)` in `multiset`/`multimap` looks in one leaf | No | Cloud: 0.17 to 0.94 of before | Review, time |
| `insert-hint-by-reference` | Filling a `set` or `map` from a range with Clang takes 0.4 to 0.75 of the time. Nothing changes with GCC | Yes | Cloud | Time, then merge |
| `strings-with-a-common-start` | Leaves out the first letters that all strings of a node share. Cures 1.4 to 2.5 times `std`'s time for keys that share 8 letters | Yes | Cloud: 0.15 to 0.73 of `std` | On an old `main` (4420c31), conflicts. Move it by hand. Plain strings get up to 1.8 times slower than today, and stay at half of `std` |
| `erase-without-waiting` | Erases single elements without waiting for bytes that were just written | Yes | Cloud: 0.6 to 0.8 of the time from 64 elements on | On the same old `main`, conflicts in `bminus_nodes.hpp` |
| `shorter-fast-loops` | Loops over `fastset`, and `std::prev(end())` that steps back instead of hanging | Yes | Cloud | On an old `main` (ab02785), one conflict in `inline_core.hpp` |
| `allocators` | A pool for many small containers, huge pages for large ones, picked by pogo++, and the memory probe | Yes | Cloud | On the old `main` 4420c31, conflicts in five files. Keep for the probe. The pool took up to 2.3 times the memory, and glibc's own setting gives as much as the huge pages |
| `priority-queue` | Vectorised `priority_queue`, `vibes::by` | Yes | Zen 5, one run | See [task 4](#4-priority-queue). Its losses decide |
| `priority-queue-avx2` | The same on `main`, with AVX2 and a faster exchange of long elements | Not the two new commits | Zen 5, with AVX2 in the cloud | Review those, time it on the new machine, and merge this one instead of `priority-queue` |
| `text-and-wrappers` | Strings, `any`, `function`, streams, number parsing | No | Cloud | Large and old, conflicts in `conformance`. Only the string searches from 64 bytes and number parsing (1.5 to 5 times) look worth moving |
| `repeat-real-programs` | `bench/programs`: downloads, patches, builds, checks and times the 11 published projects on another PC | No record | – | Use it for the first results of whole programs with AVX2. Building and comparing outputs were tested, the timing step never ran to the end. Don't merge it without the owner's yes: its patches for Gmsh (GPL) and GEOS (LGPL) are under those licences |
| `blind-study` | Rules, scripts, profiles, timings and the report on the projects in [targets](handover/targets.md) (`bench/blind`) | No record | Zen 5 | Keep it. On an Intel laptop, change `TARGETS`, `LINES` and `cache_group` in `study.py` first, as the report says |

Can go: `compare-only-key-directly` (PR 114, helps with exactly one element and costs four times as much when sizes 1 and 2 alternate), `quicker-small-maps` (PR 50) and `short-inputs` (PR 49), both replaced by later work, `empirical-cdf-layouts`, `other-structures`, `piecewise-distributions` (layouts for pogo++ without a clear use), and all branches with nothing ahead of `main`.

## Decisions that stand

- C++20 is the oldest version. The compliant types keep every promise of the standard, faster types that don't are opt-in and have their own names.
- An ordered container is never swapped for a hash table by itself, and no average includes such a swap.
- Iterators of `fast_unordered_*` survive changes, and `*it` refers to the element.
- Programs that never use node handles pay nothing for `extract` and `merge`.
- Small containers count as much as large ones: track 1 to 32 elements, throughput and latency, and containers that grow from empty.
- pogo++ may only pick types with a worst case of O(log n), with a tree for keys that don't fit.
- Later, not started: BLAS, ports to other languages, compiler passes, AVX10.2, machine-checked proofs of the hot loops.
