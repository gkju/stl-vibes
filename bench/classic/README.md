# Classic algorithms on STL containers

Twenty-four well-known algorithms, each written once with ordinary STL containers. They show whether our sort, sets and maps help code that was not written with them in mind. The programs, inputs and sizes were fixed before any of our containers were timed on them. `dijkstra_queue` came later, together with `vibes::priority_queue`, and is not in the results yet.

## Rules

- **Only the library changes.** The programs name `dsa::set`, `dsa::map`, `dsa::unordered_set`, `dsa::unordered_map`, `dsa::priority_queue` and `dsa::sort`. [containers.hpp](containers.hpp) decides what those are. No program gets another algorithm, layout or loop for one library.
- **The STL version is a fair one.** It avoids repeated lookups and reserves the table in `hash_join` and `lru_cache`, whose sizes are known. Changes to a published source are listed at the top of its file.
- **Every program stays in the results**, including those that gain nothing or lose.
- **A type that cannot run a program unchanged is reported as such.** The program is not rewritten for it.
- [sizes.csv](sizes.csv) sets a small and a large input for each program. Small runs solve many different inputs, so the branch predictor cannot learn one.

## Results

These results are from an older run, published on 27 December 2026 with commit b9f0e72, while the averages in the [main README](../../README.md#results) come from a newer one, at commit 61e7db0.

Speed relative to std, large inputs first, then small. Above 1 is faster. Each cell is GCC / Clang.

| Program | std ms | EASTL | vibes | fast | std ms, small | EASTL | vibes | fast |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| sparse_poly | 407 / 289 | – | 7.13 / 4.70 | 7.64 / 4.96 | 92 / 89 | – | 2.88 / 2.55 | 2.70 / 2.33 |
| kolmogorov_smirnov | 406 / 386 | 1.05 / 1.04 | 4.64 / 5.48 | – | 71 / 64 | 1.10 / 1.09 | 3.68 / 4.64 | – |
| lzw | 1520 / 1560 | 1.49 / 1.46 | 2.37 / 2.18 | 6.30 / 5.80 | 15 / 16 | 0.96 / 0.98 | 2.33 / 1.91 | 2.56 / 2.34 |
| intervals | 1040 / 1120 | 0.85 / 0.91 | 2.24 / 2.17 | 2.21 / 2.32 | 40 / 39 | 0.75 / 0.75 | 1.24 / 0.99 | 0.82 / 0.72 |
| spelling | 1800 / 1820 | 1.14 / 1.10 | 2.18 / 2.08 | 2.15 / 2.03 | 99 / 100 | 0.99 / 0.95 | 1.60 / 1.51 | 1.56 / 1.46 |
| longest_increasing | 223 / 203 | 1.00 / 0.83 | 2.03 / 1.67 | 2.14 / 1.53 | 20 / 21 | 0.93 / 0.89 | 1.29 / 1.18 | 1.38 / 1.14 |
| word_index | 111 / 153 | – | 1.89 / 2.24 | 1.70 / 2.17 | 51 / 56 | – | 1.66 / 1.67 | 1.17 / 1.13 |
| hash_join | 379 / 403 | 1.13 / 1.23 | 1.87 / 1.98 | 4.88 / 4.81 | 22 / 22 | 1.10 / 1.06 | 2.32 / 2.17 | 2.34 / 2.13 |
| eight_puzzle | 107 / 105 | 1.28 / 1.26 | 1.78 / 1.72 | 1.27 / 1.21 | 40 / 40 | 1.24 / 1.23 | 1.84 / 1.81 | 1.44 / 1.26 |
| life | 201 / 199 | 1.14 / 1.15 | 1.77 / 1.75 | 1.70 / 1.62 | 186 / 191 | 1.16 / 1.18 | 2.39 / 2.42 | 2.35 / 2.30 |
| lru_cache | 58 / 64 | 1.23 / 1.26 | 1.75 / 1.52 | 2.36 / 2.02 | 13 / 14 | 1.17 / 1.13 | 2.01 / 1.90 | 2.15 / 2.04 |
| dijkstra | 244 / 228 | 0.97 / 0.93 | 1.68 / 1.62 | 1.73 / 1.80 | 47 / 46 | 0.99 / 1.02 | 1.16 / 1.07 | 1.16 / 1.11 |
| discrete_log | 33 / 34 | 0.88 / 0.87 | 1.43 / 1.38 | 1.60 / 1.53 | 3.9 / 4.0 | 0.82 / 0.82 | 2.39 / 2.24 | 2.56 / 2.54 |
| anagrams | 321 / 347 | 1.23 / 1.31 | 1.41 / 1.47 | 1.36 / 1.36 | 48 / 50 | 0.96 / 0.96 | 1.13 / 1.11 | 0.98 / 0.97 |
| word_frequency | 48 / 50 | – | 1.35 / 1.30 | 1.31 / 1.28 | 35 / 35 | – | 1.24 / 1.20 | 1.02 / 0.99 |
| inversions | 380 / 371 | 1.03 / 1.02 | 1.33 / 1.28 | – | 63 / 63 | 1.05 / 1.03 | 1.58 / 1.55 | – |
| manhattan_mst | 261 / 248 | 0.98 / 0.87 | 1.33 / 1.24 | 1.25 / 1.12 | 93 / 98 | 0.95 / 0.93 | 1.22 / 1.24 | 1.18 / 1.15 |
| window_median | 113 / 119 | 1.02 / 1.05 | 1.18 / 1.06 | 0.70 / 0.67 | 44 / 47 | 1.06 / 1.05 | 1.32 / 1.12 | 0.75 / 0.69 |
| k_nucleotide | 186 / 242 | – | 1.12 / 1.08 | 1.28 / 1.52 | 24 / 28 | – | 1.68 / 1.63 | 1.79 / 1.76 |
| closest_pair | 80 / 81 | 1.02 / 1.03 | 1.03 / 0.99 | 1.05 / 0.97 | 24 / 25 | 1.03 / 1.06 | 1.04 / 0.99 | 1.10 / 0.98 |
| suffix_array | 96 / 89 | 1.11 / 1.12 | 1.02 / 1.00 | – | 19 / 19 | 1.16 / 1.20 | 1.01 / 0.99 | – |
| convex_hull | 141 / 156 | 1.01 / 0.98 | 1.00 / 1.00 | – | 35 / 40 | 1.03 / 1.02 | 1.00 / 1.00 | – |
| kruskal | 241 / 262 | 1.02 / 1.03 | 1.00 / 1.00 | – | 65 / 72 | 1.06 / 1.06 | 1.01 / 1.00 | – |

- `vibes` is `vibes::set`, `map`, `unordered_set`, `unordered_map` and `sort`. `fast` is the `fast` containers with the same sort, so programs that only sort have no entry.
- EASTL cannot run the four programs marked – in its columns. They build a `std::vector<std::pair>` from a map, and `eastl::pair` does not convert to `std::pair`.
- **No program is more than 2% slower with `vibes`.** The geometric mean over programs and sizes is 1.63 with GCC and 1.56 with Clang. Without the two that gain most, `sparse_poly` and `kolmogorov_smirnov`, it is 1.49 and 1.43.
- **`fast` is slower than std in some programs.** `window_median` runs at 0.67 to 0.75 of std's speed and small `intervals` at 0.72 to 0.82. Small `anagrams`, and `closest_pair` with Clang, lose 2 to 3%.
- **`sparse_poly` is not sparse for long.** In the large input, 97% of the exponents between the smallest and the largest occur in the product. A `std::vector` indexed by the exponent suits that better than any map, but it is another program.
- **EASTL's sort beats ours** in `suffix_array` and small `kruskal`, where ours hands the work to `std::sort`.
- `fastfast` runs only `discrete_log` (2.5 to 2.6 small, 1.5 to 1.6 large). It cannot run `closest_pair`, which steps from the element that `lower_bound` finds to the next one. That needs an iterator.

All libraries and both compilers printed the same answers. [The recording](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/classic/results/9950x3d.csv) has every median with its 95% interval.

Measured on a Ryzen 9 9950X3D with GCC 15.2, Clang 21.1.8 and libstdc++, EASTL 3.27.01, and `-O3 -march=native -mprefer-vector-width=512`. Medians of 9 rounds on one pinned core. Libraries took turns in random order, and a run was repeated if other programs used more than half a CPU.

## Where the gains come from

Cycles were sampled and summed per source line of each program, with everything the line calls. The figures are for GCC and large inputs, in million cycles, std then `vibes`. A line can also be charged for a cache miss that its neighbour caused.

| Cause | Where | Before, after |
| --- | --- | ---: |
| Vectorised sort of plain numbers | `kolmogorov_smirnov`, both sorts | 1,900, 163 |
| | `inversions`, the sort. The rest is binary search, so the total gains less | 507, 24 |
| Wide tree nodes searched with vector instructions, so fewer cache misses and mispredicted branches | `sparse_poly`, `product[key] +=`. Branch misses fall from 37 to 0.5 million, cache misses from 58 to 10 million | 1,893, 273 |
| | `intervals`, `lower_bound` | 3,548, 1,319 |
| | `longest_increasing`, `lower_bound` and `insert`. Branch misses fall from 26 to 6 million | 893, 367 |
| | `dijkstra`, `insert` and `erase` | 1,089, 585 |
| | `manhattan_mst`, `sweep[key] =` | 214, 102 |
| Hash lookups that check a group of keys at once, so fewer cache misses | `lzw`, `find`. Cache misses fall from 59 to 31 million | 6,369, 1,964 |
| | `hash_join`, `find` | 1,388, 249 |
| | `spelling`, `find`, mostly for absent words. Branch misses fall from 54 to 6 million | 5,848, 1,813 |
| | `eight_puzzle`, `insert` | 423, 252 |
| | `life`, `++neighbours[cell]` | 514, 404 |
| | `anagrams`, `groups[key]` | 976, 536 |
| | `lru_cache`, `find` | 103, 36 |
| Destroying the container, which has few blocks to free | `lzw` | 634, 1 |
| | `intervals` | 401, 1 |
| | `life`, two containers per generation | 311, 3 |
| | `discrete_log` | 46, 0 |

What limits or reverses the gain:

- **The value is behind a pointer in `vibes::unordered_map`.** Reading it after `find` is a second cache miss: 1,023 million cycles in `lzw` and 724 in `hash_join`. `fast` keeps values in the table and needs 114 and 76. This is why `fast` is far ahead in those two.
- **Iterators of `fast` find their key again after a change.** In small `intervals`, inserting at a saved position takes 102 million cycles instead of 41, and the four lines that erase, step back or read a saved iterator take 32 instead of 8. In `window_median`, stepping and reading the saved median takes 411 instead of 45.
- **`fast` hashes strings again and moves them whole**, where `vibes` keeps each string's hash and points to the string. It is behind `vibes` in all five programs with string keys. In `eight_puzzle`, `insert` takes 360 against 252, mostly because `fast` hashes every key again each time the table grows: 2.10 million hash calls instead of 1.45. In small `word_index`, `index[word]` takes 141 against 77, mostly because adding a word moves the strings after it in its node.
- **Sorts with their own comparison or of structs gain nothing.** `convex_hull`, `kruskal`, `suffix_array`, `closest_pair` and `manhattan_mst` spend 42 to 90% of their cycles there, and `vibes::sort` hands all of it to `std::sort`. With std containers and only the sort swapped, the five programs that use both stay within 2% of std.
- **`++table[key]` in large `k_nucleotide` only falls from 914 to 854.** Cache misses barely change (18 to 16 million) and it runs 47% more instructions.

## Programs

Peak is the most elements held in containers at once, small then large input. It is what the algorithm needs, so some stay small even on millions of inputs.

| Program | Uses | Peak | Source |
| --- | --- | ---: | --- |
| [closest_pair](closest_pair.cpp) | `set`, `sort` | 20, 104 | KACTL |
| [intervals](intervals.cpp) | `set` | 438, 805,817 | KACTL, changed |
| [longest_increasing](longest_increasing.cpp) | `set` | 68, 3,429 | TheAlgorithms |
| [dijkstra](dijkstra.cpp) | `set` in both versions. A `priority_queue` is the usual choice, as in the next one | 643, 184,591 | Wikipedia description |
| [dijkstra_queue](dijkstra_queue.cpp) | `priority_queue` | | Wikipedia description |
| [window_median](window_median.cpp) | `set` | 126, 1,002 | TheAlgorithms, changed |
| [manhattan_mst](manhattan_mst.cpp) | `map`, `sort` | 76, 1,027 | KACTL |
| [word_index](word_index.cpp) | `map` | 401, 35,331 | Textbook exercise |
| [sparse_poly](sparse_poly.cpp) | `map` | 2,053, 200,443 | Textbook method |
| [word_frequency](word_frequency.cpp) | `unordered_map`, `sort` | 401, 50,265 | Programming Pearls |
| [discrete_log](discrete_log.cpp) | `unordered_map` | 317, 44,708 | KACTL |
| [lru_cache](lru_cache.cpp) | `unordered_map` | 51, 100,001 | TheAlgorithms, changed |
| [lzw](lzw.cpp) | `unordered_map` | 734, 1,545,073 | Wikipedia description |
| [hash_join](hash_join.cpp) | `unordered_map` | 1,000, 1,000,000 | Wikipedia description |
| [k_nucleotide](k_nucleotide.cpp) | `unordered_map`, `sort` | 4,988, 139,882 | Benchmarks Game rules |
| [spelling](spelling.cpp) | `unordered_map` | 398, 14,676 | Norvig's essay |
| [anagrams](anagrams.cpp) | `unordered_map`, `sort` | 327, 236,933 | Programming Pearls |
| [life](life.cpp) | `unordered_set`, `unordered_map` | 659, 91,716 | Wikipedia description |
| [eight_puzzle](eight_puzzle.cpp) | `unordered_set` | 181,440 | Textbook exercise |
| [convex_hull](convex_hull.cpp) | `sort` | | KACTL |
| [kruskal](kruskal.cpp) | `sort` | | Wikipedia description |
| [inversions](inversions.cpp) | `sort` | | Textbook method, tree from KACTL |
| [suffix_array](suffix_array.cpp) | `sort` | | Wikipedia description |
| [kolmogorov_smirnov](kolmogorov_smirnov.cpp) | `sort` | | Wikipedia description |

"Description" means the code was written here from the method, not copied. [LICENSES.md](LICENSES.md) covers the copied parts.

Only `inversions`, `kolmogorov_smirnov` and `anagrams` sort plain numbers or characters. The other sorts use structs, pairs or a comparison of their own, which a SIMD sort may have to hand to its general path. `anagrams` sorts at most 11 letters at a time.

A `set` is not always the best tool. A `priority_queue` is usually faster than a `set` for Dijkstra, and a sorted `vector` for the longest increasing subsequence. Both `set` versions are in common use, so they stay. `dijkstra_queue` solves the same graphs as `dijkstra` and is the fairer baseline for shortest paths.

## What each program asks of a container

This decides which of our types can run it without changes. Each also needs the basics: `insert`, `erase` by key, `size`, `empty`.

| Needs | Programs |
| --- | --- |
| An iterator that survives changes to other elements | `window_median` keeps one for the whole run. `manhattan_mst` erases one element while holding an iterator to the next. |
| `lower_bound`, `begin`, or erasing at an iterator | `closest_pair`, `intervals`, `longest_increasing`, `dijkstra` |
| A reference from `map[key]`, used at once | `word_index`, `sparse_poly`, `word_frequency`, `discrete_log`, `lru_cache`, `k_nucleotide`, `life`, `spelling`, `anagrams` |
| `find` compared with `end` | `lru_cache`, `lzw`, `hash_join`, `k_nucleotide`, `spelling` |
| Iteration over all elements, often to build a `vector` from `begin()` and `end()` | `intervals`, `word_index`, `sparse_poly`, `word_frequency`, `k_nucleotide`, `life`, `anagrams` |
| The `bool` returned by `insert` | `eight_puzzle` |

- **Standard-conforming types** can run all of them.
- **Types with lazy iterators** can run `window_median` and `manhattan_mst` because an iterator finds its element again after the container changes. The rest never use an iterator or reference after a change that could break it.
- **Types without iterators** can run `discrete_log`, and `eight_puzzle` if `insert` reports whether the element was new. Everything else needs an iterator.

No program takes the address of an element or binds a reference to `*it`, so iterators may return values. Programs write `(*it).second`, not `it->second`, for the same reason.

## Run

EASTL is not part of this repository. [bench/ordered](../ordered/README.md) says how to fetch it. From the root of the repository:

```sh
mkdir -p build-classic
flags="-std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude"
flags="$flags -isystem cache/eastl/EASTL/include -isystem cache/eastl/EABase/include/Common"
for c in g++ clang++; do
  for p in $(tail -n +2 bench/classic/sizes.csv | cut -d, -f1); do
    for l in 0 1 2 3 4 5; do
      eastl=; [ $l = 1 ] && eastl=$(echo cache/eastl/EASTL/source/{red_black_tree,hashtable}.cpp)
      $c $flags -DLIBRARY=$l bench/classic/$p.cpp $eastl -o build-classic/$p.$c.$l
    done
  done
done
python3 bench/classic/run.py --bin build-classic --sizes bench/classic/sizes.csv --skip closest_pair.4 --out runs.csv
python3 bench/classic/table.py runs.csv
```

The programs that a library cannot run fail to compile, and the rest are timed. A program takes the size and the number of inputs, for example `intervals.g++.2 1000 500`. Standard output has a digest of each answer. Standard error has the seconds spent solving, without generating the input. Containers are destroyed inside the timed part.

[tests/classic](../../tests/classic/classic.cpp) checks every program against brute force or a published answer, with std, `vibes` and `fast`:

```sh
cmake -S tests/classic -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```
