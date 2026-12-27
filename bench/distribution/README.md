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

## Results

RESULTS

## A real program

[bedtools](https://github.com/arq5x/bedtools2) finds overlapping pieces of the genome. `bedtools intersect` keeps the pieces of one file in a `std::map` from a bin number to a list, and looks up several bins for each piece of the other file.

BEDTOOLS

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
