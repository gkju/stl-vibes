# AVX2 bounds in mold

Our old `upper_bound` beat `std` at finding the index. It lost when mold used that index to load a pointer and read through it. Shortening the chain of dependent loads let the fragment read start earlier.

Ryzen 9 5950X under WSL2, CPU 2, GCC 15.2 and Clang 21.1.8 with libstdc++, `-O3 -march=x86-64-v3`. Old uses the search at `df64cbc`.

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

GCC now inlines the search in `get_fragment`. One branch takes the high quarter 25.45% of the time. Otherwise two independent comparisons and two `cmovae` instructions select among three ready pointers. Clang halves with one conditional move per step. Both finish with overlapping vectors.

## Gains and losses outside mold

On GCC, `std` often wins with a fixed key in a warm array, keys at or below the first element and predictable keys in cold arrays. The new code beat `std` in all 172 random cases on flushed copies. Timing cold searches individually exposed regressions against the old search too.

With one key in 33,554,437 unsigned 64-bit numbers, GCC `upper_bound` on flushed probes took 346 ns against 227 for the old search and 222 for `std` (default alignment, three orders and seeds, five rounds each). Cycling through 256 keys in 25 million 64-bit numbers took 63.5 ns against 58.5 for the old search over three seeds. Cycling through 512 won.

GCC `-O2` handles short scalar cases before vector setup. At default alignment across seven link orders and seeds, nine rounds each, GCC matched or beat the old median in all 440 short cases. Clang lost 46. Against `std` they lost 125 and 67. The text size of the GCC `arch-x86-64.cc` object grew 268 bytes at `-O2` and 336 at `-O3`.

Conditional moves alone lost on cold arrays. Remembering recent addresses lost on several warm arrays in rotation. Above 256 KiB GCC takes one uneven split before the loop to spread probes across cache sets. A second split gave no further gain over 117 cases with cycling keys.

[Both bounds](../bench/sequence/README.md#binary-searches-followed-by-a-load), random ranks, one key, a cycle of 512 and rising ranks up to 33,554,437 elements. Flushed copies have random gaps and few samples at large sizes. Fences limit overlap. Flushed probes include a clock and fence per call. Alignment is 64 bytes except in the last three rows (default, 16, 32).

Speed is the geometric mean across cases of the median paired ratio, baseline time over ours, five to nine rounds. Parentheses give all losses / losses where both baseline copies saved over 5% of the new time and over 0.25 ns in at least three quarters of rounds.

| Searches | Cases | GCC vs std | GCC vs old | Clang vs std | Clang vs old |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reused array | 1,264 | 2.03 (30/11) | 1.83 (1/0) | 1.90 (19/2) | 1.75 (0/0) |
| Reused, 64-bit key in 32-bit array | 512 | 2.09 (33/8) | 1.85 (0/0) | 1.89 (1/0) | 1.63 (12/0) |
| Varying lengths | 320 | 1.97 (8/6) | 1.36 (0/0) | 1.54 (36/6) | 1.40 (18/0) |
| Flushed copies | 688 | 1.04 (264/229) | 1.85 (0/0) | 1.99 (0/0) | 1.47 (3/0) |
| Flushed copies with fences | 152 | 0.86 (78/49) | 1.23 (25/0) | 1.14 (34/0) | 1.02 (28/1) |
| Flushed probes | 304 | 0.80 (197/136) | 1.30 (27/13) | 1.03 (117/10) | 1.02 (75/2) |
| Boundary ranks | 288 | 1.27 (103/48) | 2.16 (0/0) | 1.80 (7/2) | 1.75 (0/0) |
| Signed 32 and 64 | 768 | 2.26 (22/5) | 1.87 (3/0) | 1.99 (8/0) | 1.71 (0/0) |
| Unsigned 8 and signed 16 | 768 | 2.49 (17/2) | 2.02 (0/0) | 2.33 (0/0) | 1.80 (0/0) |
| Float and double | 768 | 2.03 (45/15) | 1.71 (0/0) | 1.80 (156/95) | 1.54 (0/0) |
| Duplicate runs and mixed keys | 912 | 1.89 (50/13) | 1.81 (2/0) | 1.85 (22/3) | 1.70 (4/0) |
| Same inputs at `-O2` | 912 | 1.53 (166/61) | 1.53 (51/0) | 1.63 (65/32) | 1.52 (64/1) |
| Descending at `-O3` | 912 | 1.86 (45/15) | 1.81 (3/0) | 1.89 (19/1) | 1.69 (1/0) |
