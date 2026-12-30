# Handover

State of 30 December 2026. Everything needed to continue is in this repository.

**The goal:** make the parts of the STL that large C++ projects have in common faster, without changes to their code. All projects that were profiled so far may be tuned on. Once something is tuned on them, the next honest average needs projects that nobody has looked at.

| Read | For |
| --- | --- |
| [handover/targets.md](handover/targets.md) | Which STL parts are hot in more than 50 real projects, where we win, and what to tune next |
| [handover/gaps.md](handover/gaps.md) | What was never profiled or read in assembly, where the containers are bloated, and which promise costs what |
| [handover/results.md](handover/results.md) | How far to trust each result, traps when timing, ideas that were tried and dropped, known losses |
| [AGENTS.md](AGENTS.md) | How to build and test, and the rules |

## Where things are

| Folder | Contents |
| --- | --- |
| `include/vibes` | The library. `detail/bminus_*` is the tree under all ordered containers, `pinned_core` makes the compliant ones of it, `inline_core` the fast ones. `hash_table`, `multi_table` and `unordered.hpp` are the compliant hash tables, `segments` and `dense_core` the fast ones. `detail/simd`, `sort_simd` are AVX-512, `detail/narrow*` AVX2 and SSE4.2 |
| `tests` | One CMake project for each part |
| `bench` | One folder for each part, with its results. `bench/levels` compares AVX2 and SSE4.2 with `std` and is the best first run on a new machine |
| `tools` | `stl-vibes`, the command that switches a project (`switch.py` behind it), `pointers` (the checker that finds where fast types are safe), `profile` (pogo++), `drop-in` (swaps types in a build without edits) |
| `wiki` | How `std` and our versions work inside. [bminus.md](wiki/bminus.md) and [our-hash-tables.md](wiki/our-hash-tables.md) are worth reading before you change a container |
| `conformance` | What of the standard is there and what isn't |

## On an Intel laptop

1. **What does it have?** `grep -o 'avx2\|avx512[a-z_0-9]*' /proc/cpuinfo | sort -u`. Most recent Intel laptops have no AVX-512. Then `-march=native` gives the AVX2 code, which has had the least attention and probably has the most left to gain. AVX-512 code can still be compiled and tested with [Intel's SDE](https://www.intel.com/content/www/us/en/developer/articles/tool/software-development-emulator.html), as CI does, but not timed.
2. **Pin every timing** with `taskset -c N`. Laptops mix fast and small cores (`lscpu -e` shows different maximum speeds). Time both kinds separately, never let a run move between them.
3. **Heat and power change the clock.** Plug it in, let versions run in turns within each round, and compare medians of the ratio, not absolute times from different hours.
4. **First hour:** run the tests with `-DVIBES_ARCH=native`, then
   ```sh
   python3 bench/levels/run.py --work /tmp/levels --march x86-64-v3 --cpus 2 --below 0.95
   ```
   It lists every operation that loses to `std`. No Intel laptop was ever tried, so this list is new information. Then see [which constants to tune](#2-faster-without-avx-512).
5. **`perf` works there.** Most development ran in a virtual machine or in containers without counters, so much here was decided on times alone. `perf stat -e cycles,instructions,branch-misses,L1-icache-load-misses` is the first thing that this machine adds.

## The first two tasks

### 1. Faster relaxed containers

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

### 2. Faster without AVX-512

- **Goal:** with `-march=x86-64-v3` no operation loses to `std`, and the algorithms that only have AVX-512 code get AVX2 code where that wins.
- **What is there:** trees, hash tables, sorts of 4- and 8-byte numbers, searches, filters and extremes. [bench/levels](bench/levels/README.md) has the numbers and the losses. On a Zen 5, containers are at 3.1× (GCC) and 3.0× (Clang) of `std` on average over that benchmark, with no operation behind `std`, sorts at 3.5× to 23×.
- **How far to trust it:** the averages are medians of three rounds with random keys. What still loses is short algorithm calls, searches that repeat, and lookups in a regular order. The constants come from a Zen 5 and a cloud Xeon, none from a laptop. Nobody has read this code in assembly since it was written.
- **Branches:**
  - `later-starts` (PR 127, on top of PR 122): later starts for short calls on elements written just before, and shorter filters and `equal_range`. Timed on Zen 5 with AVX2 and AVX-512, one to three rounds, where rows move by about 1 ns. It adds `bench/sequence/written.cpp` and a guide in `bench/sequence/README.md` on how to choose the constants. If it isn't in `main` yet, merge it first.
  - `searches-outside-the-cache`: binary searches that compare in three places at once. Not reviewed, passes the tests. `bench/sequence/far/README.md` has the numbers.
- **Next steps, in this order:**
  1. Run `bench/levels` as above, then time the start sizes with `written.cpp`, as its guide says. They are the constants that end on `_start`, and `bounds_end`, in `detail/narrow_algorithms.hpp`. Nobody has measured them on a laptop. Any value gives right answers, so they can be changed without fear. PR 127 lists what still loses on the Zen 5: `find` of a number that is there with Clang (2 to 4 ns at 16 to 48 elements), `equal_range` of 8 elements (1.4 ns), `remove_copy` and `unique_copy` at 16 to 20 (2 ns), `minmax_element` on repeating inputs (up to 11 ns).
  2. The limit of 256 KB in `use_bound`, above which binary searches go to `std`. With the change of `searches-outside-the-cache` and no limit, 40,000 numbers took 26 instead of 98 ns with GCC in the cloud, but repeated searches 26 instead of 13.
  3. `mismatch`, `equal` and `lexicographical_compare` on 12 to 64 elements of 8 bytes outside the cache are 3 to 10 ns behind `std` (measured with AVX-512). Nobody has looked why. First guess: one wide load needs two cache lines where `std` can answer from the first.
  4. Port what has no AVX2 code: merges, set operations, prefix sums, transforms, `search`, stable partitions, partial sorts, and filters and sorts of 1- and 2-byte numbers. Start with what [real projects use](handover/targets.md).
- **Finished when:** `bench/levels --march x86-64-v3 --below 0.95` prints nothing that repeats over three runs, on the laptop's fast and small cores, and the tests pass for v2 and v3 with both compilers.

## Then

In this order, by how much we expect. The first two would help the most projects.

1. **Sorts of records with an order of their own.** They are the largest part that we don't make faster at all. See [targets](handover/targets.md#1-sorting-records).
2. **Less code for each container type.** See [gaps](handover/gaps.md#code-size). It probably explains our largest loss, SymEngine's `expand7`.
3. **Small ordered maps,** which are used in the most projects, [finds of strings, pairs and pointers in hash tables](handover/targets.md#3-finding-strings-pairs-and-pointers-in-hash-tables), and `map` with string keys that start alike (branch `strings-with-a-common-start`).
4. **The unmerged branches** below that only lack a timing.
5. A vectorised `priority_queue` (branch `priority-queue`).
6. **How memory is laid out over the banks of the DRAM.** The owner asked for this study and it was never run. `bench/allocators/memory.cpp` on the branch `allocators` measures what a processor rewards: reads in flight, page sizes, and distances between blocks. On a cloud Xeon, lines exactly 64 KB, 512 KB or 1 MB apart were read about 30% slower together, and shifting each block by 64 bytes cured it. If the laptop shows the same, try that shift for the blocks of the trees and large hash tables.
7. **Clang with libc++:** 78 of std's own tests fail there. About 50 check details of libc++, the rest look like real compile errors in allocators with their own pointer type, `ranges` algorithms and deduction guides.

## To do: consider removing

Decided on 30 December 2026: all of these stay for now. Their removal is to be considered later, and nothing goes without the owner's yes. Until then keep them working, but don't spend time on tuning them.

- [ ] **`fastfastset`, `fastfastmap`, `fastwriteset`, `fastwritemap`:** overlap with `fastset`, `fastmap` and `lazy*`. Only once `bench/relaxed/compare.sh` shows equal speed, see [task 1](#1-faster-relaxed-containers).
- [ ] **`fastbufferset`, `fastbuffermap`:** only help very large sets that mostly change. No real program we profiled needed them.
- [ ] **`samplesort` and `heap_sort` as public functions:** slower than `sort` on one thread. `parallel_sort` and `sort` use them inside, so the code stays.
- [ ] **`shim` as a tool of its own:** `tools/drop-in` does the same and more. It uses the headers in `shim`, so those have to move there first. The shim alone also works with C++11 to C++17.
- [ ] **`count_present`:** not in the standard, and no project we profiled uses it. It does save 67 to 78% of the time where many keys are looked up at once.

## Unmerged branches

"Zen 5" means timed on a Ryzen 9 9950X3D, "cloud" on a shared Xeon.

**Before you open a pull request from a branch, look at its newest commit** (`git log -1`). If the message says `[skip ci]`, GitHub runs no tests for it. That is so for six of these branches. Any new commit without those words starts them, such as the one that brings the branch up to `main`.

| Branch | What | Reviewed | Timed | Advice |
| --- | --- | --- | --- | --- |
| `short-calls-in-whole-stores` (PR 125) | Short filters write whole vectors, `remove` and `unique` write nothing while all stays | Without the last commit | Zen 5 | Merge after a review. Reading right after a `remove` still loses up to 5 ns at 12 to 32 elements, `partition` of 2 to 7 with Clang 1 to 2 ns |
| `smaller-distset` (PR 126) | `distset` objects of 120 instead of 264 bytes | Yes | Zen 5 | Merge if small ones matter: copies and loops 10 to 40% faster, finds in many small sets 5% slower, up to 17% with Clang |
| `std-ranges-too` (PR 122) | The switching tool also swaps `std::ranges` algorithms, searches in unsigned numbers take signed keys, `equal_range` searches once | Yes | Zen 5, one or two rounds | Merge. A few repeated searches in up to 8 elements take up to 2.3 ns longer |
| `copy-large-trees` (PR 124) | Large sets and maps copied leaf by leaf | Yes | Cloud: assignment 0.31 of `std`'s time | Time, then merge |
| `copy-equal-keys` | The same for `unordered_multi*` | Yes | Cloud | Time, then merge |
| `count-equal-keys` | `count(k)` in `multiset`/`multimap` looks in one leaf | No | Cloud: 0.17 to 0.94 of before | Review, time |
| `insert-hint-by-reference` | Filling a `set` or `map` from a range with Clang takes 0.4 to 0.75 of the time. Nothing changes with GCC | Yes | Cloud | Time, then merge |
| `strings-with-a-common-start` | Leaves out the first letters that all strings of a node share. Cures 1.4 to 2.5 times `std`'s time for keys that share 8 letters | Yes | Cloud: 0.15 to 0.73 of `std` | On an old `main` (4420c31), conflicts. Move it by hand. Plain strings get up to 1.8 times slower than today, and stay at half of `std` |
| `erase-without-waiting` | Erases single elements without waiting for bytes that were just written | Yes | Cloud: 0.6 to 0.8 of the time from 64 elements on | On the same old `main`, conflicts in `bminus_nodes.hpp` |
| `shorter-fast-loops` | Loops over `fastset`, and `std::prev(end())` that steps back instead of hanging | Yes | Cloud | On an old `main` (ab02785), one conflict in `inline_core.hpp` |
| `later-starts` (PR 127) | See [task 2](#2-faster-without-avx-512). Also starts AVX-512 code later. Replaces `avx2-short-calls` | In parts | Zen 5 | Merge after PR 122. Below the starts, elements written long ago are level with `std` instead of 1 to 3 ns ahead |
| `allocators` | A pool for many small containers, huge pages for large ones, picked by pogo++, and the memory probe | Yes | Cloud | On the old `main` 4420c31. Keep for the probe. The pool took up to 2.3 times the memory, and glibc's own setting gives as much as the huge pages |
| `priority-queue` | Vectorised `priority_queue`, `vibes::by` | Yes | Cloud | All or nothing. Dijkstra 2.1 to 4.6 times as fast. A queue of one element 1.8 to 2.7 times slower. `bench/queue` has the rest |
| `text-and-wrappers` | Strings, `any`, `function`, streams, number parsing | No | Cloud | Large and old. Only the string searches from 64 bytes and number parsing (1.5 to 5 times) look worth moving |
| `repeat-real-programs` | `bench/programs`: downloads, patches, builds, checks and times the 11 published projects on another PC | No record | – | Use it on the laptop for the first results on Intel and with AVX2. Building and comparing outputs were tested, the timing step never ran to the end. Don't merge it without the owner's yes: its patches for Gmsh (GPL) and GEOS (LGPL) are under those licences |
| `blind-study` | Rules, scripts, profiles, timings and the report on the projects in [targets](handover/targets.md) (`bench/blind`) | No record | Zen 5 | Keep it. On an Intel laptop, change `TARGETS`, `LINES` and `cache_group` in `study.py` first, as the report says |

Can go: `avx2-short-calls` (replaced by PR 127), `compare-only-key-directly` (PR 114, helps with exactly one element and costs four times as much when sizes 1 and 2 alternate), `quicker-small-maps` (PR 50) and `short-inputs` (PR 49), both replaced by later work, the branch of PR 53 (replaced by PR 60), `empirical-cdf-layouts`, `other-structures`, `piecewise-distributions` (layouts for pogo++ without a clear use), and all branches with nothing ahead of `main`.

## Decisions that stand

- C++20 is the oldest version. The compliant types keep every promise of the standard, faster types that don't are opt-in and have their own names.
- An ordered container is never swapped for a hash table by itself, and no average includes such a swap.
- Iterators of `fast_unordered_*` survive changes, and `*it` refers to the element.
- Programs that never use node handles pay nothing for `extract` and `merge`.
- Small containers count as much as large ones: track 1 to 32 elements, throughput and latency, and containers that grow from empty.
- pogo++ may only pick types with a worst case of O(log n), with a tree for keys that don't fit.
- Later, not started: BLAS, ports to other languages, compiler passes, AVX10.2, machine-checked proofs of the hot loops.
