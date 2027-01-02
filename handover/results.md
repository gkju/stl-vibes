# How far to trust the results

**In short:** nearly everything was timed on one CPU, a Ryzen 9 9950X3D (Zen 5) with AVX-512, in a virtual machine under Windows, with boost on and the clock not fixed. Ratios between two versions that ran in turns are good to 1 to 2% for whole programs and to about 5% for single operations of more than 5 ns. **No Intel laptop was ever tried, so expect other ratios there.**

| Level | Meaning |
| --- | --- |
| **A** | Several link orders or rounds on the quiet Zen 5, versions in turns. Quote it with its conditions |
| **B** | On the Zen 5, but one build or few rounds, or an older version of the library. Right about large differences |
| **C** | On a shared cloud Xeon, without counters. Says where to look. Differences under 15% mean nothing, and some rows were wrong by a factor of 2 until repeated |

## Results we keep

| Result | Level | What limits it |
| --- | --- | --- |
| 11 real programs, 1.11× on average, median 1.05× ([bench](../bench/README.md)) | A | Library 61e7db0, GCC 15.2, `-march=znver5`. The programs were picked because they use the STL a lot. One input of HiGHS carries much: without it 1.10×. Without fastBPE, SymEngine and Assimp it is 1.05×, and drawing 11 again from these 11 gives 1.05× to 1.19×. Half of the inputs vary by more than 6% between rounds. fastBPE's `learnbpe` breaks ties in table order, so 35 of its 40,000 pairs differ. To repeat it on another PC, use the branch `repeat-real-programs`. **No result for AVX2, and no run of all 11 after 61e7db0** |
| `contains` of `set` and `map` with 64-bit keys and AVX2 (PR 131) | B | Before over after: 1.2 to 1.35 at 49 to 4,096 keys, 1.1 at 65,536, level up to 32. Zen 5, GCC 15.2 and Clang 21, five link orders. GCC is behind `std` if the same largest key is asked for again and again, down to 0.55 |
| `std` over ours after PR 132: SymEngine `series` 1.51× with AVX2 and 1.50× on Zen 5, `expand6` 1.38× and 1.40×, `expand2` 1.09× and 1.08×, `expand7` **0.98× and 0.97×** | B | Nine link orders, GCC 15.2. SymEngine was tuned on. PR 130 is a fix that costs `series` about 1% on Zen 5 |
| fastBPE 1.29× to 1.30× after PR 132 | B | A short job, 3.5 s with `std`. **Not comparable with the 1.46× above,** which is another and much longer job. That job was never timed again after 61e7db0, so nobody knows if it changed |
| 23 classic programs, 1.79×, best versions 1.83× ([classic](../bench/classic/README.md)) | A | Short textbook programs that do little but use containers. One link order. The average says nothing about real software |
| 5 established projects switched by our tool, chosen by a rule: mold, vcflib, Ceres and BamTools 0.98× to 1.01× ([targets](targets.md#projects-that-were-not-published)) | A | Library 654f349, ten rounds, Zen 5 and `x86-64-v3`. The fairest test so far, and it confirms no gain. One to three small inputs each, so no average for software in general |
| Binaryen, the fifth: 1.08× to 1.12× on Zen 5 and with `x86-64-v3` | B | Repeated on 31 December on two cores with three link orders, after two controls had failed at first. One input of three, `limit-segments`, gives 83 to 89% of it. **Without that input 1.02× to 1.04×** |
| 23 popular packages at random: none spends 10% in the STL without being limited by something else | A | One workload each, some chosen by us from what the source has |
| pogo++: bedtools intersect 1.19× of the same program with the compiler's PGO | B | `intersect` is also its training input. Changed 1 of 11 programs. The published picture is of ff42d03, where Assimp had an added `reserve(64)` and OpenFst two changed `throw` statements. The same comparison of `std` and stl-vibes with PGO at 61e7db0 gives 1.118 on average, with fewer rounds and without `learnbpe` |
| Containers beside `std`, 1 to 1M elements: 91% of 5,280 cells over 10% faster, 6% over 10% slower | A | 654f349, 3 rounds, synthetic random keys. Nearly all losses have 1 to 8 elements. Copies of one element look worse than they are, because glibc gives memory back in between |
| `sort` of numbers ([sort](../bench/sort/README.md)) | B | 22 to 33 times `std::sort` on random keys from 17 to 1M, but 2 to 4 times if they are sorted except for one pair. Two rounds, AVX-512. Sorts are rarely hot on plain numbers in real programs |
| Algorithms ([sequence](../bench/sequence/README.md)) | B | Against `std`. Against a plain loop without branches much less: `copy_if` 1.5 to 4.5 times, `lower_bound` 1.1 to 1.3 with GCC (cloud, level C) |
| AVX2 and SSE4.2 ([levels](../bench/levels/README.md)) | B, C | The averages for containers, 3.1× and 3.0×, are from the Zen 5 with random keys, three rounds. 240 rows, 4 to 100,000 elements, numbers and strings, geometric mean. Single operations there still had evenly spaced keys, which flatter `std`. The table by level is from the cloud |
| Short calls on elements just written (PR 127) | B | One to three rounds, rows move by about 1 ns. Some AVX-512 rows "before" come from arrays at equal distances |
| `equal_range` and signed keys in unsigned numbers (PR 122) | B | Two rounds and one round, AVX-512 only. On random keys ahead from 4 elements on, `equal_range` on repeating keys 4 to 5 ns behind `std` |
| `unordered_*` against Boost ([unordered](../bench/unordered/README.md)) | B | An older version, three rounds |
| `distset`, `distmap` ([distribution](../bench/distribution/README.md)) | B | Keys made to fit or not to fit. How often real keys fit is known for few programs |
| `parallel_sort`, 5 to 7 times `sort` on 16 cores | B | One machine, random keys, from 16M on. At 1M only 2 to 3 times. It needs idle cores |
| Copies of large sets and maps (PR 124) | B | 14 rounds, AVX-512 only, 16 to 20,000 elements. Assigning takes 0.37 of the time before, copying about half. With 16 strings and GCC an assignment takes 1.2 to 1.4 times as long as before, still less than with `std` |
| Priority queue: Dijkstra 2.5 times as fast as `std` on average | B | AVX-512, branch `priority-queue-avx2`, two turns on one core. The first cloud numbers, 2.1 to 4.6, were too high. [Losses](../HANDOVER.md#4-priority-queue) |
| Allocations and bytes of small containers ([allocations](../bench/allocations/README.md)) | A | Counted, not timed |
| Relaxed containers, allocators | C | See each branch |
| Node handles cost nothing if unused | A | Cycles of `main` with and without, 0.99 to 1.01 |
| std's own tests | – | C++23 on `main` with PR 98: 1,090 of libstdc++'s pass with GCC, with 33 known failures, and 1,031 with Clang, with 36. Of libc++'s 1,015 and 1,008 passed on an older `main`. The workflow `Standard` repeats them on every pull request that changes the headers. With Clang on libc++ 78 more fail, about 50 of them check libc++ itself, the rest look like real compile errors. `fast*`, `dist*` and threads aren't covered |

What the word "faster" never covers here: energy, compile time, code size (see [gaps](gaps.md#code-size)), and tail latency.

Raw recordings were removed from the repository to keep it small. They are in its history, at commit [51b3846](https://github.com/gkju/stl-vibes/tree/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench).

## AVX2 bounds in mold

On a Ryzen 9 5950X under WSL2, GCC 15.2, `-O3 -march=x86-64-v3`, mold 2.40.4 linked itself on one thread with debug information. With our search and containers it went from 0.972× to 1.051× the speed of `std` (median of 16 paired rounds). The old build lost all 16. The new one won all 16 with byte-identical output.

All 20.7 million calls to `upper_bound` were below the old cutoff at 256 KiB. In 99.7% of calls the array was the same as in the previous one. Returning the index alone made our old loop look faster than `std`. Using it to fetch a pointer and read the fragment made it slower. Choosing between ready addresses and probing the quarter points together shortened the wait.

[The trace, counters and timings](bounds.md) also show losses. Of 8,568 cases per compiler, 598 on GCC and 151 on Clang repeatedly lost to `std`. Against the old code the counts were 13 and four. Nine repeatedly lost to `std` where the old median had tied or won. All nine used fixed or rising keys with cold probes timed individually. A predictable branch can start a load several levels ahead. [Time both throughput and latency](../bench/sequence/README.md#binary-searches-followed-by-a-load).

Check the callers too. With Clang 21.1.8 on the same machine and flags, `ranges::binary_search` on 64 unsigned 64-bit numbers with one fixed key took 8.79 ns. With 64-byte loop and function alignment the old code took 6.87 ns and `std` 5.77. With default alignment the old code took 8.25 ns and `std` 5.88 (four link orders, seven rounds each). The compiler added an address calculation to the count loop in `lower_bound`. At 64 elements this loop runs 16 times.

## Traps that gave us wrong results

**Inputs**
- **Keys from a formula,** such as `i * constant % n`, are evenly spaced. The branch predictor learns `std`'s binary search and `std` looks up to twice as fast. Use a random generator or splitmix. `bench/ordered/tiny.cpp` and `small.cpp` still have such keys.
- **The same inputs again and again** are learned too, up to several thousand. Even flushing the arrays leaves the branch predictor trained. On a 5950X with GCC 15.2, `-O3 -march=x86-64-v3`, search 670 copies of 50,000 unsigned 32-bit numbers for random signed 64-bit keys with `std::ranges::upper_bound`. Flush each copy between passes. From the first to the eighth pass the time fell from 349 to 106 ns per call (five runs), missed branches from 8.82 to 1.98 (three separate runs). [Shuffling the queries](../bench/sequence/README.md#binary-searches-followed-by-a-load) before each pass gave 348 and 338 ns, 8.80 and 7.56 misses. Time deliberate repetitions separately.
- **Elements written just before the call** make wide loads wait about 5 ns. Every benchmark of short calls needs a row for that.
- **Exact powers of two** as sizes or distances make cache lines collide. Sorts of few different keys depend on which keys they are, so take many arrays.
- **One size only** lets the predictor learn it. Mixed sizes can turn a gain into a loss.

**Code**
- **Where the code lies** changes times by several percent in programs and by up to 1.4 times in small loops. For small loops use `-falign-functions=64 -falign-loops=64`, for programs several link orders.
- **Time `std` against itself** before you believe that a short call loses. In `bench/levels` it lost to itself by 5% or more in all of four runs in up to 17 cases of at most 16 elements, and in 1 to 3 with aligned loops (Zen 3).
- **Several loops in one function** share registers, so a change to one alters the others. Give each its own `noinline` function.
- **The compiler removes** lookups whose result nobody uses, and `fork` or counters inside a timed loop change its code.
- **Inlining flips** at limits. Compare symbol sizes with `nm -S`, and look at `-fdump-ipa-inline` ("growth limit reached").
- GCC 13 to 15.2 miscompiles AVX-512 masks with `-fsanitize=undefined`. GCC 15.2 crashes on `_mm512_2intersect_epi64` if only the first result is used.

**Machine**
- **glibc cleans up late.** Memory freed by one container makes the next one slow. Call `free(malloc(65536))` before each timing, or use one process for each version. Below its trim threshold it also returns the top of the heap to Linux again and again.
- **The first round pays for fresh memory.** With one or two rounds of `bench/levels`, `set<int>` of 4 elements seemed to grow at 0.65 of `std`'s speed. With three it is 1.7 times as fast.
- **Warm up whole programs too.** The first mold link in a batch could take an extra 0.5 to 1 s in the kernel, more than the change under test. Discard two warm-ups per batch and run every version in each position.
- **Check how cold you made the array.** On the 5950X, reading 96 MiB before a batch still gave two copies of the same search code 56 and 69 ns per call (Clang 21, AVX2, one key, 7,000 shuffled arrays of 24 unsigned 64-bit numbers, a fence after each call, seven rounds). Flush the lines explicitly for short arrays and run a duplicate as a control.
- **Several programs at once** flatter us: by 1.2% on average with six, and one program by far more. Up to three were fine if `std` alone took the same time.
- **Two core groups:** the 9950X3D has 96 and 32 MB of L3. Which one a virtual machine gets can only be found by timing random reads.
- **The clock drifts** by up to 30% in the cloud. Run versions in turns and take the median of ratios. The minimum rewards one lucky moment.
- Sampling profilers slow a program down. Take times from plain runs, counters from separate ones.

## Tried and dropped

So that nobody tries them again without a new reason. Level B or C unless noted.

| Idea | Why not |
| --- | --- |
| Remember a recent array address to choose between branches and conditional moves | Loses on several warm arrays in rotation. On the 5950X, GCC 15.2, AVX2, random `upper_bound` in 1,024 shuffled arrays of 128 unsigned 32-bit numbers, 17.48 ns vs 11.86 before the change |
| Masking unused places of a node instead of filling them with the largest key | GCC lookups up to 30% slower |
| Joining the two compare results of a node with KUNPCK | 20 to 37% slower |
| A static top over the leaves, separate code for each height, leaves of 128 keys and more | No gain, or lookups 30 to 100% slower in the cache |
| A B-tree ordered by hash instead of a hash table | Lookups 2 to 3 times slower |
| One cache line with tags and numbers, other published hash table layouts, other string hashes (VAES, rapidhash) | None better throughout, twelve tables compared |
| Batched lookups with prefetching inside the containers | At most 1.3 times at 8M elements. `count_present` stays for callers that have a batch |
| Comparing all elements at once in `lower_bound` with AVX-512 | Slower from 24 elements |
| `is_sorted` with AVX2 on very short ranges | Won 1 ns on repeating input, lost 2.5 to 4 right after writing |
| A branch for containers with exactly one key | Faster for one, 4 times dearer when sizes 1 and 2 mix |
| Samplesort on one thread | Slower than `sort` nearly everywhere |
| Turning `contains` into one test with a branch for the largest key (AVX2) | Faster on random keys, 0.86 of the speed if the largest key is asked for often |
| A special step at the root of small AVX2 trees | `upper_bound` with one key 11% slower with Clang, building a map with one string 7% slower with GCC |
| Checking for exactly one key first | 0.33 of `std`'s speed when sizes mix |
| Priority queues with 8 children, as B-trees or like Fibonacci heaps | Slower than the heap of sorted runs on the branch `priority-queue` |
| `optional`, `variant`, `shared_ptr`, `tuple`, locks, paths | No gain. `any` and `function` trade speed for size |
| The vector search behind `find`, `find_if`, `all_of` and `is_partitioned` as a `noinline` function (Clang 21, AVX2, Zen 3) | Finding every match in ranges of 5 to 12 numbers 1.1 to 1.25 times as fast, but searches of 16 to 30 took 10 to 40% longer |
| The same only for the search inside `compact()` | With aligned loops `remove_if` of 16 to 64 numbers took 7 to 27% less time, because Clang then inlines `compact()`. Removing nothing from 12 numbers took up to 1.47 times as long and fell behind `std`. With `compact()` kept apart too, most sizes from 16 on got slower |
| Allocators of our own as a default | Up to 2.3 times the memory. glibc's own huge pages (`GLIBC_TUNABLES=glibc.malloc.hugetlb=1`) give as much |

## Ideas that looked good and aren't finished

- **Sets of 8-bit keys as a bitmap:** 40 bytes in all, inserts 10 times and more as fast. Walking and `lower_bound` of small ones get slower.
- **One flat block for up to 32 keys** in the fast types: fills twice as fast with 4 keys, 14 instead of 76 bytes a key. Lookups 1.5 times slower after the set outgrows it.
- **A table on the first bits of uniform keys** above the leaves. Must give up on other keys.
- **Leaves of 64 keys:** less memory, faster walks and erasing, slower lookups at some sizes.
- **Four aligned vectors for each branch in `find`:** 0.5 to 0.85 of the time for 1,000 to 65,536 numbers (cloud).
- **Moving blocks that lie 64 KB or 1 MB apart by 64 bytes,** so that they don't share cache sets.
- **Wider nodes for lookups that wait for each other:** another library's B+ tree is 1.26 to 1.33 times ahead of `fastmap` there.

## Known faults and limits

- `unordered_*`: an element that copy-assigns its own container from one with an unequal allocator that propagates isn't safe. The `fast*` and `dist*` types aren't safe for any element that changes its container. Comparators, hashes and `clear()`'s destructors must not either, in any type.
- Keys of a type that is still incomplete, as in `struct node { std::set<node> children; };`, don't compile. The standard doesn't require it, but every `std` takes them.
- `fast_unordered_*`: `*it` of an erased string isn't safe when threads share the iterator.
- `std::prev` and `std::advance` with a negative step hang on iterators of `fastset` and `fastmap`. Use `--it`. The checker avoids it, the branch `shorter-fast-loops` cures it.
- Sorts turn denormal floating-point numbers into zero under `-ffast-math`.
- A plugin whose types share tables with the program must not be unloaded while they are in use.
- The checker doesn't see objects that are made through `allocator_traits::construct`, nor templates from system headers that return `*c.begin()` by reference.
- Inside the library, `calm<>`, `calm_end<>` and `busy<>` need their `()`. Without it they compile and are always true.
