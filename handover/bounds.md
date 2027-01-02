# AVX2 bounds in mold

Our old `upper_bound` beat `std` at finding the index. It lost when mold used that index to load a pointer and read through it. Shortening the chain of dependent loads let the fragment read start earlier.

Ryzen 9 5950X under WSL2, CPU 2, GCC 15.2 and Clang 21.1.8 with libstdc++, `-O3 -march=x86-64-v3`. Old uses the search at `df64cbc`, new the one of PR 164. Since then a [simpler search](#the-simpler-search) has replaced it.

## Whole links

mold 2.40.4 linked its own GCC Release objects with debug information, `--no-threads --no-fork` and `MIMALLOC_ALLOW_LARGE_OS_PAGES=0`. The search runs change one call in `src/mold.h`, rebuild four x86-64 units with `-g0` for every version and vary the link order of the linker itself. “GCC all” includes the containers and compares against the original switched linker.

Two warm-ups and four balanced rounds per batch. All outputs byte-identical. Median wall seconds and median paired speed over `std`.

| Build | Rounds | std | Old | New | Old speed | New speed | New behind std |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| GCC search | 40 | 5.052 | 5.184 | 4.801 | 0.9749× | 1.0505× | 0 |
| GCC all | 16 | 5.050 | 5.228 | 4.824 | 0.9720× | 1.0506× | 0 |
| Clang search | 24 | 5.099 | 5.133 | 4.865 | 0.9913× | 1.0462× | 0 |

A second run of the same `std` binary beat the new search once on GCC and once on Clang. Against the mean of both controls there was one loss, by 0.31% on GCC.

Two separate `perf stat` runs per GCC linker with just the search changed.

| Search | Billion instructions | Million branch misses | Billion user cycles |
| --- | ---: | ---: | ---: |
| std | 18.94 | 162.4 | 14.35–14.57 |
| Old | 20.21 | 44.0 | 15.03–15.05 |
| New | 18.93 | 70.3–70.4 | 13.47–13.66 |

## Waiting for the pointer

Two traces agreed on all 20,744,113 calls to `ranges::upper_bound` in `MergeableSection::get_fragment`. Every signed 64-bit key fit in 32 unsigned bits. The longest of 9,565 vectors held 53,959 offsets, below the old 256 KiB cutoff. Vectors over 16,384 accounted for 94.8% of calls and 96.6% of old GCC time in separate replays.

99.70% of calls reused the previous vector. Keys rose in 49.74%, fell in 48.60% and repeated in 1.36%. Only 2.24% of answers were within eight slots of the last. The preceding offset matched the key in all but 27 calls. It was first in 0.30% and last in 0.31%.

Replay in call order, preserving shared fragments and offsets within pages. Each row adds loads. Median ns per call, five shuffled rounds, 64-byte loop and function alignment.

| Read | GCC std | Old | New | Clang std | Old | New |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Index | 45.10 | 27.78 | 18.63 | 28.14 | 24.16 | 13.49 |
| + pointer and offset | 46.13 | 32.06 | 20.88 | 29.89 | 28.61 | 17.31 |
| + fragment | 56.70 | 61.41 | 38.29 | 53.79 | 55.61 | 39.07 |
| + section | 56.96 | 61.41 | 39.28 | 54.45 | 56.55 | 39.16 |

Adding the fragment raised the old loop's L2 misses from 0.17 to 1.88 per call on GCC (three separate `perf stat` runs).

GCC inlined `std` in `apply_reloc_nonalloc`. Our old `bound` averaged 12 dependent probes, each with `setae`, zero extension, negation, AND and addition before the next load. With a one-vector finish, the first five million indices took 25.90 ns each inlined with masking, 13.90 with conditional moves, 13.82 without size and key checks and 14.18 in a separate call with both checks.

## The simpler search

PR 164 had branches for GCC, chosen on mold and on repeated keys, and a switch at 256 KiB. On random keys in large arrays they made it little faster than `std`. Now both compilers run the same loop. It halves with one conditional move per step and prefetches the possible middles two steps ahead. Above 32 KiB the first step is uneven, because in a power of two all middles fall into the same cache sets. Two overlapping vectors finish. The separate count for 17 to 64 elements is gone, the loop is about as fast.

mold links at 1.04× `std` with it and at 1.06× with PR 164 (GCC, 8 rounds, same output).

Speed over `std`, geometric means over unsigned 32- and 64-bit `lower_bound`. "Alone" sums up independent searches. In "next", the result chooses the next query. Cold means a random one of many arrays of 12 to 100,000 elements, 256 or 512 MiB in all. Medians of three rounds with new random keys.

| | GCC PR 164 | GCC now | Clang PR 164 | Clang now |
| --- | ---: | ---: | ---: | ---: |
| Random keys, L1, alone | 6.59 | 6.56 | 2.49 | 2.01 |
| L2, alone | 2.08 | 3.90 | 2.18 | 1.72 |
| L3, alone | 1.23 | 2.72 | 1.30 | 2.05 |
| RAM, alone | 1.15 | 1.79 | 1.21 | 2.25 |
| RAM, next | 1.02 | 1.34 | 0.91 | 1.94 |
| Cold, alone | 1.42 | 1.39 | 1.77 | 2.11 |
| Cold, next | 0.85 | 0.94 | 1.04 | 1.38 |
| One key, L2, alone | 1.30 | 0.67 | 1.68 | 1.18 |
| One key, RAM, alone | 1.83 | 0.36 | 1.98 | 1.19 |
| One key, cold, alone | 0.92 | 0.71 | 1.65 | 1.89 |

What loses:

- **One key again and again, with GCC.** `std` guesses the whole path. Conditional moves can't, and a branch that could costs random keys more.
- **Cold arrays of up to 64 elements, with GCC, if the next search needs the result.** `std` guesses and goes on, ours waits for the one cache miss: 102 against 72 ns with 12 elements of 64 bits. From 200 elements on, ours is at most 10% behind, and ahead from 4,096.
- **Arrays in the L1 and L2 cache with Clang**, against PR 164 only. Clang no longer inlines the search, and prefetching costs about 1 ns per step there.

On six other types, both bounds and both orders with random keys, at `-O2` and `-O3` and sizes not used before, 2 of 416 cases fell more than 5% behind `std`, both with at most 15 elements.

Tried and dropped: prefetching one step ahead (faster in the cache, 0.9× `std` in cold arrays if the next search needs the result), quarter steps with and without prefetching, and a branch in large arrays.
