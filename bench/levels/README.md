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
| `find`, `find_if` and its relatives, `mismatch`, `adjacent_find` | Integers and floating point, from 16 elements, or about 32 of 1 byte, with the known predicates `vibes::equal_to` and `vibes::less_than` |
| `is_sorted`, `is_sorted_until` | Integers and floating point, from 20 elements, or 33 of 1 byte |
| `count`, `count_if`, `replace`, `replace_if` | Elements of 1 and 2 bytes. Compilers do as well on wider ones |
| `min_element`, `max_element` | Integers and floating point, from 24 elements, or 32 of 1 byte. 64-bit integers from 128 |
| `minmax_element` | Integers and floating point, from 12 elements, or 16 of 2 or 8 bytes and 32 of 1 byte |
| `remove`, `remove_if`, `unique` | Elements of 4 and 8 bytes. The known predicates, `remove` and `unique` from 16 elements, others from 8 |
| `copy_if`, `remove_copy_if`, `remove_copy` | Any predicate, from 24 elements of 4 bytes and 1000 of 8. The known predicates and `remove_copy` from 16 of 4 bytes |
| `unique_copy` | Elements of 4 bytes, from 16 |
| `partition` | Any predicate, from 16 elements of 4 bytes and 64 of 8 |
| `lower_bound`, `upper_bound`, `binary_search` | Integers and floating point. Larger ranges also use the vector finish. See [warm and cold searches](../sequence/README.md#binary-searches-followed-by-a-load) |
| `equal_range` | 8 to 64 elements of 4 bytes, 8 to 32 of 8 bytes |
| `sort`, `nth_element` | Integers and floating point of 4 and 8 bytes |

Everything else goes to the standard library or a plain loop.

The limits of the filters that copy and of `partition` come from a Ryzen 9950X3D. Below them `std` was faster on inputs that repeat, whose branches the processor learns. On random ones vector code gains earlier. The averages for `copy_if` below are from before these limits.

The limits of `find`, `mismatch`, `adjacent_find`, `is_sorted`, `min_element` and the filters in place are for elements that the program has just written one by one. A vector load waits there until all of them are stored, about 5 ns, and `std` reads each one at once. On elements written earlier vector code often gains from 8 to 12 on.

## Results

These are preliminary: a shared cloud machine with an Ice Lake Xeon, GCC 15.2 and Clang 21.1, `-O3`, no cycle counts. Rows of a few nanoseconds move by 10% and more between runs. The numbers are the time of `std` over ours, so above 1 is faster. All are medians of four runs, except the classic programs.

Averages over all sizes, 4 to 100,000 elements, GCC / Clang:

| | v2 before | v2 now | v3 before | v3 now | v4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Operations on containers | 1.9 / 2.2 | 2.3 / 2.5 | 1.9 / 2.1 | 2.8 / 2.8 | 3.3 / 3.0 |
| Algorithms | 1.0 / 1.0 | 1.0 / 1.0 | 1.0 / 1.0 | 1.7 / 1.7 | 2.2 / 2.3 |
| [Classic programs](../classic/README.md), `vibes::`, GCC only | 1.48 | 1.56 | 1.48 | 1.75 | 1.79 |
| The same with the fast containers | 1.51 | 1.57 | 1.52 | 1.75 | 1.85 |

"Before" is the same library without the code for AVX2 and SSE4.2. So most of what AVX-512 gives the classic programs is there with AVX2 too. With v3 no classic program is slower than `std` by more than 1% with `vibes::`. With v2 `k_nucleotide` on its large input is (0.93, 0.88 before) and `inversions` measured 0.95, though it sorts with `std` there. With the fast containers small `intervals` lose at every level (0.77 to 0.82).

Single operations with v3, again averages over all sizes:

| Operation | GCC before | GCC now | Clang before | Clang now |
| --- | ---: | ---: | ---: | ---: |
| `set<int>` lookup | 1.9 | 7.1 | 2.2 | 5.0 |
| `map<int64_t, …>` lookup | 1.8 | 5.8 | 2.0 | 2.9 |
| `unordered_set<int>` lookup | 2.2 | 4.7 | 3.3 | 9.1 |
| `unordered_map<int64_t, …>` lookup | 3.6 | 4.8 | 2.6 | 6.2 |
| The same, each lookup waiting for the one before | 1.2 | 1.8 | 1.6 | 2.5 |
| `sort` of random `int` / `double` | 1.0 | 8.2 / 4.1 | 1.0 | 7.8 / 4.7 |
| `nth_element` of random `int` / `double` | 1.0 | 8.0 / 4.4 | 1.0 | 7.3 / 4.9 |
| `copy_if` of `int` / `double` | 1.0 | 5.7 / 4.7 | 1.0 | 6.0 / 5.2 |
| `min_element` of `int` / `double` | 1.0 | 2.2 / 2.2 | 1.0 | 2.1 / 2.0 |
| `find` of an absent `int` / `double` | 1.0 | 1.4 / 1.4 | 1.0 | 2.4 / 1.8 |
| `lower_bound` in `int` / `double` | 1.0 | 2.9 / 2.4 | 1.0 | 1.3 / 2.6 |

### On a Zen 5

A Ryzen 9 9950X3D with the same compilers and `-march=x86-64-v3`, medians of three rounds. The averages cover finding, growing, replacing and searching in 12 containers of numbers and strings, from 4 to 100,000 elements. "Before" is as above.

| | GCC | Clang |
| --- | ---: | ---: |
| Operations on containers, `std` over ours | 3.1 | 3.0 |
| The same, before | 1.9 | 2.2 |
| `sort` of random numbers of 4 and 8 bytes, `std` over ours | 4.5 to 23 | 3.5 to 20 |
| `find` of numbers in `unordered_*`, before over now | 1.8 to 3.8 | 1.6 to 2.5 |
| Random lookups in `set` and `map` of 8-byte numbers, from 100 elements, before over now | 1.3 to 7.5 | 1.04 to 2.1 |

The first two rows are averages of 240 operations and sizes, and in none of them `std` is faster. An earlier version of this table had 2.8 / 2.6 and 1.5 / 1.8. It used evenly spaced keys, whose order the processor learns, and `std` gained more from that.

A `std` that branches is slow on random values. Against a loop without branches the filters and `lower_bound` gain less.

## What loses

With v3:

- **Very short ranges.** With about five elements `find`, `find_if`, `mismatch` and `min_element` pay up to 1.5 ns for the question which code to use (0.7 to 0.9). `find` for a byte that is there gives 0.7 to 0.9 with v2 too, where it is `std::find`.
- **Keys that are already sorted or nearly so.** Up to about 50 elements of 8 bytes `sort` takes 0.5 to 0.9 of `std`'s speed, at most some 40 ns. `nth_element` of up to about 1,000 elements of 8 bytes loses on such keys too, by up to about 3 times, because it no longer hands them to `std`. In return it gains on sorted pieces.

On the Zen 5, with v3:

- **Lookups in `set` and `map` in a regular order, each waiting for the one before.** The processor learns the branches of a binary search, and vector code has none to learn. With GCC and 100 keys they take 12.5 ns, 8.4 before, and about 2 with `std`. With 4 keys it is 4.3 ns with both compilers, about 1 before. `std` takes 0.7 there with GCC and 5.2 with Clang. In random order the same lookups gain.
- **`lower_bound` with GCC on searches that repeat**, up to 3 times the time of `std` (11.3 against 3.8 ns in 1,000 numbers of 8 bytes). On searches that don't repeat it is mostly ahead or level.
- **`nth_element`** of 12 to 64 elements of 8 bytes, 1.2 to 2.3 times.
- **`minmax_element` and `remove_if` of up to about 24 elements on inputs that repeat**, by 2 to 7 ns, and up to 11 for `minmax_element` of 64-bit integers with GCC. On random inputs they gain more than that from the start on.
- **Elements written just before**, with `find` of a value that is there and Clang: 2 to 6 ns up to 64 elements.
- **Some operations on trees are ahead of `std` but slower than before.** With Clang, `lower_bound` in a `fastmap<int64_t, …>`, each waiting for the one before, takes 20 to 31% longer from 100 elements on (16.4 ns in 2,000 elements, 12.5 before, 34.4 with `std`). With 4 elements a few operations take 1 to 3 ns longer, such as `find` in a `map<string, …>` with GCC (8.3 ns, 6.1 before, 23.0 with `std`).

With v2 nothing new loses beyond the noise. Dependent lookups in hash tables with four 64-bit keys, 0.8 to 0.9 before, are at about 0.9.

With AVX-512 and GCC those dependent lookups still lose: about 0.8 with 4 keys, and 0.6 to 0.8 with 100,000.

What has AVX-512 code but none for AVX2: merges and set operations, prefix sums, transforms, `search` and `find_end`, stable partitions, partial sorts, and filters and sorts of 1- and 2-byte elements.

## Running it

```sh
python3 bench/levels/run.py --work /tmp/levels --march x86-64-v2,x86-64-v3 --cpus 8
```

This builds `levels.cpp`, checks nothing but speed, and prints a table. `--include new=include,old=/other/include` compares two versions of the library, and `--below 0.95` shows only what loses. Name one CPU, or several that share nothing you measure. On Linux it counts cycles too where the system allows it.
