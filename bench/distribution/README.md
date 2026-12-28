# Benchmark for the distribution-aware sets

How fast are `distset` and `distmap` when the keys follow a known pattern, and what do they cost when the pattern is wrong? The [wiki page](../../wiki/profiled-sets.md) explains how they work.

## Method

- **Fitted on one sample, timed on another.** Types that need numbers, such as `uniform_fit`, get them from keys drawn with another seed. The replayed programs are fitted on one input and timed on another.
- **Shapes that do not fit are included:** clustered, skewed, drifting, and `moved`, where the fit was made for keys half as large.
- `bench.cpp` times one container, shape and size per process. `run.py` runs them all, lets the types take turns, and only counts a run while the rest of the machine is quiet.
- Small sizes use many sets with 65,536 keys in total.
- `find_waiting` starts each search only when the answer of the previous one is known.
- `replace` removes the oldest key and adds a new one. `queue` removes the smallest and adds a larger one.
- `longest_insert` is the longest single insertion, in ns. It includes growing.

| Name | Container |
|---|---|
| `std`, `eastl`, `vibes`, `fast`, `fastfast` | `std::set`, `eastl::set`, `vibes::set`, `fastset`, `fastfastset` |
| `hash` | `fastfast_unordered_set`, which has no order |
| `uniform`, `quantiles`, `dense` | `distset`, which finds the numbers from its own keys |
| `uniform_fit`, `quantiles_fit` | `distset` with the numbers known from the start |

| Shape | Keys |
|---|---|
| `uniform` | Anywhere below 2^32 |
| `dense` | Whole numbers below four times the number of keys |
| `ascending` | Each a little larger than the last |
| `bell` | A normal distribution |
| `skewed` | Spread over many powers of two, most of them small |
| `clustered` | In clusters of 1,000 numbers, about 256 keys in each |
| `drifting` | Uniform in a window that keeps moving up |
| `moved` | The upper half of the range, with a fit for the lower half |

The [analysis](analysis/README.md) shows with plots when a fitted type is worth it, in five real programs and with made-up keys.

## Results

GCC, 32-bit keys, on one Ryzen 9 9950X3D under WSL. Medians of three rounds, with up to six of the other 31 hardware threads busy. The median spread between rounds was 4%, and 14% for the worst tenth. [results/gcc-u32.csv](results/gcc-u32.csv) has every number.

**Not measured yet by this benchmark:** sets of more than 1,048,576 keys, maps, and Clang. The tests cover all of these but the size.

How many times as fast as `fastset` with 65,536 keys. The bell curve uses `quantiles<>`, dense keys use `dense<>`, and the others use `uniform<>`:

| Operation | Uniform | Bell curve | Ascending | Dense | Drifting | Clustered |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 2.25× | 1.30× | 1.07× | 5.92× | 1.44× | 0.88× |
| Find a key that is there | 3.95× | 1.59× | 3.74× | 10× | 1.00× | 0.96× |
| Find another key of the same shape | 3.56× | 1.46× | – | 17× | – | 0.96× |
| Find, each waiting for the last | 1.77× | 1.10× | 1.73× | 4.55× | 1.73× | 1.00× |
| `lower_bound` | 1.97× | 1.02× | – | 5.21× | – | 0.85× |
| Search, then walk 10 keys | 1.17× | 0.86× | – | 1.68× | – | 0.95× |
| Walk through everything | 0.99× | 0.77× | 0.51× | 0.51× | 0.75× | 0.52× |
| Erase the oldest, insert a new one | 8.44× | 4.44× | 1.29× | 16× | 2.66× | 0.96× |
| Erase the smallest, insert a larger one | 0.98× | 0.74× | 1.23× | 10× | 1.22× | 0.90× |
| Memory | 0.77× | 0.68× | 0.61× | 14× | 0.73× | 1.00× |

**Withdrawn:** with ascending keys, every key that `lower_bound`, the 10-key walk and "find another key" asked for was greater than all keys in the set. So the walk visited nothing, and its 17× over `std::set` was wrong. With drifting keys, half of the searches started past the end. The gaps marked – are being measured again, see the [corrections](../CORRECTIONS.md).

The same against `std::set`:

| Operation | Uniform | Bell curve | Ascending | Dense | Drifting | Clustered |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 6.04× | 3.41× | 4.65× | 16× | 3.87× | 2.12× |
| Find a key that is there, many separate lookups | 61× | 24× | 62× | 149× | 16× | 14× |
| The same, each waiting for the last | 9.03× | 5.51× | 9.91× | 22× | 9.02× | 4.83× |
| Find another key of the same shape | 58× | 23× | – | 148× | – | 8.05× |
| `lower_bound` | 27× | 14× | – | 70× | – | 12× |
| Search, then walk 10 keys | 7.30× | 5.55× | – | 10× | – | 5.62× |
| Walk through everything | 42× | 32× | 10× | 20× | 27× | 21× |
| Erase the oldest, insert a new one | 29× | 15× | 4.12× | 49× | 8.23× | 3.00× |
| Erase the smallest, insert a larger one | 2.86× | 2.03× | 2.05× | 28× | 3.18× | 2.30× |
| Memory | 4.88× | 4.33× | 5.55× | 80× | 4.46× | 5.57× |

**The 61× and 149× hold only for many separate lookups**, which the processor can overlap when it doesn't have to guess the way. When each lookup needs the answer of the last, it is 9× and 22×. The other searches in the table are separate ones too.

64-bit whole numbers and `double`, also with 65,536 keys and against `fastset`. These are medians of seven rounds, and the median spread between rounds was 7%. [results/gcc-other.csv](results/gcc-other.csv) has every median:

| Operation | 64-bit: uniform | Bell curve | Clustered | `double`: uniform | Bell curve | Clustered |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 1.67× | 1.03× | 0.76× | 1.45× | 1.09× | 0.81× |
| Find a key that is there | 4.37× | 1.87× | 0.96× | 3.90× | 1.83× | 0.92× |
| Find, each waiting for the last | 1.71× | 1.14× | 1.02× | 1.32× | 1.08× | 1.00× |
| `lower_bound` | 2.37× | 1.29× | 0.83× | 1.65× | 1.11× | 0.77× |
| Erase the oldest, insert a new one | 6.18× | 3.18× | 0.91× | 6.33× | 3.71× | 1.03× |
| Walk through everything | 0.84× | 0.65× | 0.83× | 0.80× | 0.66× | 0.80× |
| Memory | 0.76× | 0.68× | 1.00× | 0.68× | 0.66× | 1.00× |

`float` keys, also seven rounds with 65,536 keys against `fastset`. [results/gcc-f32.csv](results/gcc-f32.csv) has every median:

| Operation | Uniform | Bell curve | Clustered |
|---|--:|--:|--:|
| Insert into an empty one | 1.76× | 1.21× | 0.71× |
| Find a key that is there | 3.14× | 1.54× | 0.94× |
| Find, each waiting for the last | 1.32× | 1.14× | 1.00× |
| `lower_bound` | 1.19× | 0.83× | 0.61× |
| Erase the oldest, insert a new one | 7.40× | 4.38× | 1.01× |
| Walk through everything | 0.86× | 0.76× | 0.51× |
| Memory | 0.69× | 0.67× | 0.99× |

These were timed after a change: a set now gives up its buckets when a quarter of the keys would not fit, and no longer half. Clustered `float` keys were between the two. Finding one took 1.9 times as long as in `fastset` before, and inserting was 4% faster instead of 41% slower.

Uniform keys in nanoseconds, with 65,536 keys:

| Operation, ns | `std` | `eastl` | `fast` | `hash` | `uniform` | `uniform_fit` | `quantiles` |
|---|--:|--:|--:|--:|--:|--:|--:|
| insert | 96.76 | 91.64 | 35.98 | 16.34 | 16.01 | 11.57 | 25.29 |
| find_hit | 96.29 | 93.2 | 6.265 | 1.57 | 1.585 | 1.567 | 3.248 |
| find_other | 96.34 | 96.45 | 5.858 | 1.247 | 1.647 | 1.626 | 3.231 |
| find_waiting | 98.97 | 96.5 | 19.38 | 9.506 | 10.96 | 11.1 | 16.75 |
| lower_bound | 96.27 | 97.46 | 6.976 | – | 3.533 | 3.795 | 5.992 |
| walk_10_keys | 198 | 209.5 | 31.62 | – | 27.14 | 29.09 | 32.77 |
| walk_all | 13.2 | 12.3 | 0.3125 | – | 0.3156 | 0.3401 | 0.4752 |
| replace | 106.3 | 103.9 | 31.32 | 3.861 | 3.71 | 9.811 | 5.959 |
| queue | 62.07 | 59.4 | 21.18 | – | 21.67 | 10.34 | 19.77 |
| bytes | 48 | 48 | 7.58 | 8.002 | 9.841 | 10.72 | 10.11 |

With 16 keys in each set:

| Operation, ns | `std` | `eastl` | `fast` | `hash` | `uniform` | `quantiles` | `dense` |
|---|--:|--:|--:|--:|--:|--:|--:|
| insert | 39.54 | 35.76 | 19.71 | 13.27 | 24.25 | 65.3 | 26.43 |
| find_hit | 23.57 | 23.5 | 2.295 | 2.042 | 2.521 | 9.601 | 3.922 |
| find_other | 23.46 | 24.02 | 2.399 | 1.524 | 2.521 | 8.509 | 4.171 |
| find_waiting | 40.93 | 39.58 | 6.181 | 12.33 | 17.88 | 57.66 | 10.36 |
| lower_bound | 23.84 | 23.41 | 2.948 | – | 6.327 | 12.96 | 9.003 |
| walk_10_keys | 62.04 | 68.1 | 15.76 | – | 39.47 | 48.43 | 32 |
| walk_all | 3.431 | 3.365 | 0.2299 | – | 1.448 | 0.9668 | 1.396 |
| replace | 28.5 | 27.1 | 15.65 | 5.735 | 4.883 | 9.741 | 16.45 |
| queue | 17.78 | 16.92 | 10.44 | – | 8.193 | 12.97 | 11.48 |
| bytes | 51 | 51 | 19 | 16 | 45.5 | 137 | 37 |

With 1,048,576 keys, relative to `fastset` again. This is a single round, so differences below 10% mean little. Dense keys were not timed at this size. [results/gcc-1m.csv](results/gcc-1m.csv) has the numbers in nanoseconds.

| Operation | Uniform | Bell curve | Drifting | Clustered |
|---|--:|--:|--:|--:|
| Insert into an empty one | 2.94× | 1.52× | 1.80× | 0.83× |
| Find a key that is there | 5.29× | 1.30× | 1.89× | 0.90× |
| Find another key of the same shape | 4.52× | 1.58× | – | 0.90× |
| Find, each waiting for the last | 1.56× | 1.06× | 2.14× | 0.98× |
| `lower_bound` | 2.79× | 1.39× | – | 0.89× |
| Search, then walk 10 keys | 1.79× | 1.16× | – | 0.94× |
| Walk through everything | 2.32× | 1.62× | 2.06× | 0.92× |
| Erase the oldest, insert a new one | 9.77× | 3.59× | 2.47× | 0.90× |
| Erase the smallest, insert a larger one | 2.34× | 1.94× | 2.49× | 0.65× |
| Memory | 1.02× | 0.82× | 0.85× | 1.00× |

**Caches.** This processor has two groups of eight cores, one with 96 MB of L3 cache and one with 32 MB. WSL does not tell which group a run was on, so it is not known here. Sets of 65,536 keys take 0.5 to 0.7 MB in our types and fit into the 1 MB L2 cache, which is the same on both. `std::set` takes 3 MB. With a million keys it takes 48 MB against our 8 to 10 MB, so there the comparison with `std::set` can depend on the group.

### Where it loses to `fastset`

- **Clustered keys.** No layout fits, so the set becomes a tree with one more check in front. Inserting takes 14% longer, `lower_bound` 18% and walking through everything 92%.
- **Tiny sets.** With 16 keys, `uniform<>` needs 2.4 times the memory, and a search that waits for the last one takes 2.9 times as long. `quantiles<>` is worse, because its table alone is over a kilobyte.
- **Uniform buckets for a bell curve.** Too many keys share the middle buckets. Inserting takes 12% longer and finding a key 12%. `quantiles<>` is the right type there.
- **Drifting keys with `quantiles<>`.** Inserting takes 33% longer, because the 32 parts are made again and again.
- **Memory.** Uniform buckets need 9.8 bytes a key, `fastset` 7.6 and a hash table 8.0.
- **Single insertions that make the set grow** take up to 0.3 ms with 65,536 keys, against 0.07 ms in `fastset`.

A hash table of ours finds uniform keys about as fast. Use that if you never need the order. pogo++ says so when a recording shows no use of it.

## Whole programs

### bedtools

[bedtools](https://github.com/arq5x/bedtools2) finds overlapping pieces of the genome. `bedtools intersect` keeps the pieces of one file in a `std::map` from a bin number to a list, and looks up several bins for each piece of the other file. A recording showed:

- More than 90% of the calls are lookups, and only one in five finds something.
- Half of the lookups go to just 7 of the bins, coarse ones that stand for long stretches of the chromosome.
- The other bins lie in three dense ranges.
- The order is never used, so a hash table would do as well here. That was not timed.

The tool picked `dense<73, 314715>` from a run on RefSeq exons and AluY repeats. Only that one map was replaced. The timing uses another input, GERP elements with simple repeats on chromosome 1, which the tool had not seen.

| `std::map`, ms | `vibes::map` | `fastmap` | `dense<73, 314715>` |
|--:|--:|--:|--:|
| 36.7 | 1.06× | 1.04× | 1.24× |

Medians of 30 runs each, in random order, from [analysis/programs.csv](analysis/programs.csv). The output was the same byte for byte.

[Infomap](https://github.com/mapequation/infomap), which finds communities in networks, was recorded on the DBLP graph as well. It makes almost no calls to ordered containers there, so there was nothing to replace.

### Classic programs

Some of the [classic programs](../classic/README.md) use a set or map of numbers. The type was picked from the small input and is timed on both. Speed relative to std, GCC / Clang, medians of seven rounds:

| Program | Type | `vibes::set` or `map` | `fastset` or `map` | Fitted | Fitted, small input |
|---|---|--:|--:|--:|--:|
| Union of intervals | `uniform<>` | 2.40× / 2.37× | 2.49× / 2.67× | **8.71× / 7.39×** | 2.05× / 1.56× |
| Median of a sliding window | `uniform<66, 999988, 126>` | 1.20× / 1.06× | 1.04× / 0.90× | **2.84× / 2.99×** | 2.44× / 2.57× |
| Longest increasing subsequence | `uniform<>` | 2.01× / 1.80× | 2.15× / 1.80× | **4.13× / 2.29×** | 2.18× / 1.46× |
| Dijkstra, a set as the queue | `uniform<>` | 2.30× / 2.30× | 2.49× / 2.45× | **2.63× / 2.77×** | 2.13× / 1.96× |
| Spanning tree by Manhattan distance | `uniform<>` | 1.36× / 1.21× | 1.28× / 1.13× | **1.43× / 1.21×** | 1.26× / 1.12× |
| Sparse polynomial product | `dense<>` | 7.10× / 4.95× | 7.87× / 5.25× | **30.32× / 11.21×** | 3.01× / 2.46× |

**The 30.32× is a fair timing of a poor choice of container.** 97% of the exponents between the smallest and the largest occur in the product, so it is hardly sparse, and a plain `std::vector` indexed by the exponent suits it better. We have not timed that rewrite yet. `dense<>` gets part of the way by changing only the type.

All versions print the same answers. All but std also use `vibes::sort`, so compare the last columns with `fastset` to see what the distribution adds. `closest_pair` cannot use a distribution, because its keys are two 64-bit numbers. Raw data is in [results/classic.csv](results/classic.csv).

## Running it

EASTL is fetched as described for the [ordered containers](../ordered/README.md).

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude \
  -isystem cache/eastl/EASTL/include -isystem cache/eastl/EABase/include/Common \
  bench/distribution/bench.cpp cache/eastl/EASTL/source/red_black_tree.cpp -o build-bench

python3 bench/distribution/run.py gcc=./build-bench --out results.csv
python3 bench/distribution/table.py results.csv --n 65536 --against fast
```

The classic programs are built with `LIBRARY` 6 to record them and 7 to use a distribution, see [containers.hpp](../classic/containers.hpp).
