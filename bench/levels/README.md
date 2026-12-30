# Without AVX-512

Our code has three sets of vector instructions to choose from, and the compiler's flags decide which. This folder compares ours with `std` for each of them, both built with the same flags.

| Flags | What has vector code of ours |
| --- | --- |
| `-march=x86-64-v4` and newer | Everything in the [sequence guide](../sequence/README.md), the sorts, trees and hash tables |
| `-march=x86-64-v3` (AVX2) | See below |
| `-march=x86-64-v2` (SSE4.2 and POPCNT) | Lookups in trees and hash tables with keys of 4 and 8 bytes, and the tags of the hash tables |
| None | The tags of the hash tables (SSE2) |

With AVX2:

| Operation | Accelerated cases |
| --- | --- |
| `set`, `map`, their multi and fast versions | Search in a node, and moving 4- and 8-byte cells, for numbers of 4 and 8 bytes |
| `unordered_*` | Comparing a group of 4- or 8-byte integer keys at once |
| `find`, `find_if` and its relatives, `mismatch`, `adjacent_find`, `is_sorted[_until]` | Integers and floating point, with the known predicates `vibes::equal_to` and `vibes::less_than` |
| `count`, `count_if`, `replace`, `replace_if` | Elements of 1 and 2 bytes. Compilers do as well on wider ones |
| `min_element`, `max_element`, `minmax_element` | Integers and floating point, from 16 elements. 64-bit integers from 128 |
| `remove_if` | Elements of 4 and 8 bytes under any predicate but the known ones, from 8 elements |
| `copy_if`, `remove_copy_if` | The same from 40 elements of 4 bytes and 1000 of 8. The known predicates and `remove_copy` only with 4 bytes |
| `unique`, `unique_copy` | `unique` from 1000 elements of 4 or 8 bytes, `unique_copy` from 64 of 4 bytes |
| `partition` | Any predicate, from 16 elements of 4 bytes and 64 of 8 |
| `lower_bound`, `upper_bound`, `binary_search` | Integers and floating point, up to 256 KB. Larger ranges go to `std`, whose guesses load memory early |
| `sort`, `nth_element` | Integers and floating point of 4 and 8 bytes |

Everything else goes to the standard library or a plain loop, as `remove` and `equal_range` do.

The limits of the filters come from a Ryzen 9950X3D. Below them `std` was faster on inputs that repeat, whose branches the processor learns. On random ones vector code gains earlier. The averages for `copy_if` below are from before these limits.

## Results

These are preliminary: a shared cloud machine with an Ice Lake Xeon, GCC 15.2 and Clang 21.1, `-O3`, no cycle counts. Rows of a few nanoseconds move by 10% and more between runs. The numbers are the time of `std` over ours, so above 1 is faster. The single operations under "now" are medians of four runs.

Averages over all sizes, 4 to 100,000 elements, GCC / Clang:

| | v2 before | v2 now | v3 before | v3 now | v4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Operations on containers | 1.73 / 1.75 | 2.04 / 1.95 | 1.71 / 1.75 | 2.36 / 2.20 | 2.84 / 2.36 |
| Algorithms | 1.0 / 1.0 | 1.0 / 1.0 | 1.0 / 1.0 | 2.0 / 2.2 | 2.2 / 2.2 |
| [Classic programs](../classic/README.md), `vibes::`, GCC only | 1.48 | 1.56 | 1.48 | 1.75 | 1.79 |
| The same with the fast containers | 1.51 | 1.57 | 1.52 | 1.75 | 1.85 |

"Before" is the same library without the code for AVX2 and SSE4.2. So most of what AVX-512 gives the classic programs is there with AVX2 too. With v3 no classic program is slower than `std` by more than 1% with `vibes::`. With v2 `k_nucleotide` on its large input is (0.93, 0.88 before) and `inversions` measured 0.95, though it sorts with `std` there. With the fast containers small `intervals` lose at every level (0.77 to 0.82).

Single operations with v3, again averages over all sizes:

| Operation | GCC before | GCC now | Clang before | Clang now |
| --- | ---: | ---: | ---: | ---: |
| `set<int>` lookup | 1.8 | 5.4 | 1.8 | 4.0 |
| `map<int64_t, …>` lookup | 1.7 | 2.8 | 1.9 | 2.2 |
| `unordered_set<int>` lookup | 1.7 | 5.4 | 2.6 | 5.5 |
| `unordered_map<int64_t, …>` lookup | 2.6 | 5.4 | 2.5 | 5.6 |
| The same, each lookup waiting for the one before | 1.0 | 1.5 | 1.2 | 2.0 |
| `sort` of random `int` / `double` | 1.0 | 9.2 / 4.9 | 1.0 | 9.3 / 4.9 |
| `nth_element` of random `int` / `double` | 1.0 | 9.0 / 4.8 | 1.0 | 8.7 / 4.7 |
| `copy_if` of `int` / `double` | 1.0 | 5.7 / 4.7 | 1.0 | 6.0 / 5.2 |
| `min_element` of `int` / `double` | 1.0 | 2.2 / 2.1 | 1.0 | 2.5 / 2.2 |
| `find` of an absent `int` / `double` | 1.0 | 1.4 / 1.3 | 1.1 | 2.5 / 2.1 |
| `lower_bound` in `int` / `double` | 1.0 | 2.7 / 2.4 | 1.0 / 1.1 | 1.5 / 2.7 |

A `std` that branches is slow on random values. Against a loop without branches the filters and `lower_bound` gain less.

## What loses

With v3:

- **Very short ranges.** With about five elements `find`, `find_if`, `mismatch`, `is_sorted` and `min_element` pay up to 1.5 ns for the question which code to use (0.7 to 0.9). `find` for a byte that is there gives 0.7 to 0.9 with v2 too, where it is `std::find`.
- **Keys that are already sorted.** Up to about 50 elements of 8 bytes `sort` takes 0.5 to 0.9 of `std`'s speed, at most some 40 ns. `nth_element` does up to about 100 elements, and 0.85 to 1.0 above. Mostly sorted 8-byte keys sort at 0.9 to 1.0.
- **`lower_bound` in 100,000 bytes with Clang**, 0.7. So many bytes have few distinct values.

No container operation loses with v3. With v2 nothing new loses beyond the noise. Dependent lookups in hash tables with four 64-bit keys, 0.8 to 0.9 before, are at about 0.9.

With AVX-512 and GCC those dependent lookups still lose: about 0.8 with 4 keys, and 0.6 to 0.8 with 100,000.

What has AVX-512 code but none for AVX2: merges and set operations, prefix sums, transforms, `search` and `find_end`, stable partitions, partial sorts, and filters and sorts of 1- and 2-byte elements.

## Running it

```sh
python3 bench/levels/run.py --work /tmp/levels --march x86-64-v2,x86-64-v3 --cpus 8
```

This builds `levels.cpp`, checks nothing but speed, and prints a table. `--include new=include,old=/other/include` compares two versions of the library, and `--below 0.95` shows only what loses. Name one CPU, or several that share nothing you measure. On Linux it counts cycles too where the system allows it.
