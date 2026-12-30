# Unordered container benchmarks

**The aim is an easy, all-inclusive package that improves on the STL**, not a contest with state-of-the-art specialised libraries. Those may be as fast or faster. The comparisons with Boost below show where that is so for hash tables.

`vibes::unordered_*`, `fast_unordered_*` and `fastfast_unordered_*` against `std::unordered_set` and `std::unordered_map` (libstdc++ 15.2) and `eastl::hash_set` and `eastl::hash_map` (EASTL 3.27.01). The [wiki page](../../wiki/our-hash-tables.md) explains the designs and discusses the results. [The recording](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/unordered/9950x3d.csv) has every median and its spread, with `vibes::unordered_*` in the column `vibes`.

**The columns `fast` and `fastfast` are from the first version of their table.** They have a new one since. [Elements of different sizes](#elements-of-different-sizes) compares the two, and also Boost.

## Method

- One Ryzen 9 9950X3D under WSL2, GCC 15.2 and Clang 21.1.8, `-O3 -march=znver5`. Clang also uses libstdc++. WSL does not show which cores have the larger L3 cache, so we do not know which kind the timings used.
- Every timing is its own process, pinned to one CPU. The table has the median of three rounds, and the implementations take turns. A run is repeated if other programs kept more than half a CPU busy.
- Every container is given `std::hash`. Values are 64-bit integers. For strings, ours replace it with their own hash
  (`detail/text_hash.hpp`), so part of the difference there comes from the hash and not from the table.
- Sizes are 16, 256, 3,000, 65,536, 1,048,576 and 1,600,000 elements. For small sizes there are many containers, with 65,536 elements in total. 3,000 and 1,600,000 nearly fill our tables for 64-bit keys, which is their worst case for searching.
- Lookups use random keys.
- Of the 5148 medians, 675 come from rounds that were more than 30% apart. Small differences in single rows mean little.

## Average speedup

Geometric means over all keys, sizes and both compilers. Below 1 we are slower, or need more memory. Destroying a container is left out, because it costs nothing at all for some of ours and would distort the averages. It is in the CSV.

| Operation | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 1.54× | 1.31× | 1.87× | 1.60× | 1.93× | 1.65× |
| Find and read | 1.10× | 0.80× | 1.58× | 1.15× | 2.00× | 1.46× |
| Check a key that is there | 2.00× | 1.96× | 2.28× | 2.23× | 2.28× | 2.23× |
| Check a key that isn't | 2.85× | 2.07× | 3.02× | 2.19× | 3.02× | 2.18× |
| `++m[key]` | 0.79× | 0.75× | 1.18× | 1.13× | 1.20× | 1.15× |
| Iterate | 5.33× | 5.34× | 1.29× | 1.29× | 4.03× | 4.04× |
| Copy | 1.53× | 1.45× | 3.68× | 3.49× | 3.72× | 3.53× |
| Erase one, insert one | 1.42× | 1.00× | 2.57× | 1.82× | 2.68× | 1.90× |
| Find after replacing everything | 1.14× | 0.83× | 1.52× | 1.10× | 2.02× | 1.47× |
| Iterate after replacing everything | 10.19× | 5.47× | 2.10× | 1.13× | 6.00× | 3.22× |
| Erase by key | 2.73× | 2.07× | 5.43× | 4.12× | 5.77× | 4.38× |
| Read through an old iterator | 0.64× | 0.82× | 0.39× | 0.51× | – | – |
| Memory | 0.94× | 0.89× | 1.98× | 1.89× | 1.98× | 1.89× |

The averages by kind of key below leave out the lookups that each wait for the last. In that loop, `find_dependent`, every second lookup in maps and about every fourth in sets asks for the same key as the one before, so its rows in the CSV file show less than the cost of a real chain.

| Container and keys | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| `set`, random 32-bit | 3.37× | 2.86× | 5.56× | 4.73× | 7.14× | 6.07× |
| `set`, random 64-bit | 2.78× | 2.40× | 3.63× | 3.12× | 4.39× | 3.78× |
| `set`, 12 characters | 2.48× | 1.79× | 1.81× | 1.31× | 2.50× | 1.81× |
| `map`, random 64-bit | 2.39× | 2.05× | 2.68× | 2.30× | 3.37× | 2.90× |
| `map`, 0, 1, 2, … | 1.19× | 0.77× | 1.39× | 0.91× | 1.70× | 1.11× |
| `map`, 29 characters | 1.63× | 1.36× | 1.02× | 0.85× | 1.59× | 1.32× |

## In nanoseconds

GCC, `map` with random 64-bit keys, 3,000 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 35.0 | 29.8 | 24.0 | 16.2 | 15.9 |
| Find and read | 10.8 | 10.9 | 9.3 | 6.9 | 6.4 |
| Check a key that is there | 10.8 | 15.1 | 4.8 | 4.9 | 4.9 |
| Check a key that isn't | 15.5 | 13.8 | 3.5 | 3.4 | 3.5 |
| `++m[key]` | 10.8 | 10.9 | 9.0 | 6.8 | 6.9 |
| Iterate | 3.0 | 5.7 | 0.7 | 2.3 | 0.7 |
| Copy | 22.3 | 24.9 | 16.9 | 6.0 | 5.7 |
| Destroy | 7.9 | 12.7 | 2.4 | 1.1 | 1.1 |
| Erase one, insert one | 53.5 | 39.6 | 41.0 | 23.9 | 23.5 |
| Find after replacing everything | 11.2 | 10.7 | 7.6 | 5.2 | 4.3 |
| Iterate after replacing everything | 4.6 | 5.8 | 0.7 | 3.8 | 2.0 |
| Erase by key | 38.5 | 31.4 | 9.8 | 4.9 | 4.8 |
| Read through an old iterator | 1.1 | 1.4 | 1.6 | 4.0 | – |
| Memory, bytes per element | 45.6 | 42.0 | 47.6 | 21.9 | 21.9 |

GCC, `map` with random 64-bit keys, 1,048,576 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 128 | 75.9 | 59.8 | 43.8 | 47.0 |
| Find and read | 52.8 | 35.9 | 57.4 | 33.8 | 29.7 |
| Check a key that is there | 49.4 | 47.8 | 20.2 | 19.7 | 21.2 |
| Check a key that isn't | 50.6 | 33.8 | 21.3 | 21.5 | 22.1 |
| `++m[key]` | 49.7 | 55.5 | 59.2 | 32.8 | 31.7 |
| Iterate | 39.7 | 13.1 | 0.8 | 3.6 | 1.8 |
| Copy | 80.8 | 63.4 | 30.8 | 10.1 | 10.0 |
| Destroy | 8.2 | 12.5 | 2.4 | 1.9 | 1.8 |
| Erase one, insert one | 336 | 185 | 196 | 86.5 | 85.7 |
| Find after replacing everything | 52.3 | 36.9 | 67.0 | 33.1 | 31.4 |
| Iterate after replacing everything | 77.9 | 13.3 | 0.8 | 3.5 | 1.8 |
| Erase by key | 258 | 177 | 78.0 | 30.1 | 29.9 |
| Read through an old iterator | 7.7 | 10.9 | 13.6 | 34.3 | – |
| Memory, bytes per element | 43.0 | 40.1 | 57.3 | 32.0 | 32.0 |

## Elements of different sizes

`fastfast_unordered_map` with its current table against its first one and `boost::unordered_flat_map` 1.86, for nine kinds of elements of 8 to 264 bytes, and strings. **Less than 1 means that ours takes less time or memory.** Each cell is the geometric mean over the kinds of elements, then the worst kind. [The recording](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/unordered/sizes-9950x3d.csv) has the nanoseconds.

| Against Boost, GCC | About 1,000 elements | About 25,000 | About 240,000 | 2 to 2.8 million |
|---|--:|--:|--:|--:|
| Fill an empty map | 0.95, 1.26 | 0.98, 1.18 | 0.78, 0.95 | 0.98, 1.28 |
| Find a key that is there | 0.99, 1.07 | 1.01, 1.15 | 1.10, 1.22 | 1.17, 1.31 |
| Find a key that isn't | 1.08, 1.30 | 1.02, 1.13 | 1.44, 2.22 | 2.15, 2.94 |
| Check for a key that is there half the time | 0.60, 1.09 | 0.64, 1.15 | 0.73, 1.23 | 1.13, 1.24 |
| Find, each waiting for the last | 1.13, 1.23 | 1.18, 1.34 | 1.24, 1.63 | 1.29, 1.43 |
| Erase one, insert one | 0.92, 1.05 | 0.61, 0.84 | 1.02, 1.27 | 1.33, 1.68 |
| Iterate | 0.67, 0.99 | 0.80, 1.03 | 0.95, 1.47 | 1.04, 1.52 |
| Memory | 1.05, 1.26 | 1.21, 1.29 | 1.04, 1.26 | 1.09, 1.41 |

- **Boost is ahead in finding, and more so the larger the table.** Missing keys among millions take 1.5 to 2.9 times as long with ours. We are ahead when hits and misses are mixed, for integer keys, and in erasing and inserting up to some ten thousand elements.
- **Against our first table** the current one takes 0.77 to 0.88 of the time to fill, 0.78 to 0.93 to find a key that is there, and 0.99 to 1.14 for one that isn't.
- **How far to trust it:** the best of two passes on one CPU, and only one pass above a million elements and for Clang, whose numbers looked alike. Each column has three sizes within one doubling, because a table that has just grown is half empty and fast. Copies are left out, because at 30,000 elements they differed by up to 20 times in both directions with the state of the allocator. The library has changed since.

The longest single insertion while filling a map with 300,000 elements:

| | Boost | First version | Now |
|---|--:|--:|--:|
| `int4` | 2.09 ms | 1.94 ms | 0.87 ms |
| `int8` | 3.16 ms | 2.94 ms | 0.56 ms |
| `int64` | 13.20 ms | 14.15 ms | 0.40 ms |
| `int256` | 41.44 ms | 44.14 ms | 0.37 ms |
| `pair16` | 4.27 ms | 4.63 ms | 0.41 ms |
| `key64` | 13.53 ms | 14.38 ms | 0.27 ms |
| `key256` | 45.20 ms | 47.90 ms | 0.47 ms |
| `text` | 7.05 ms | 7.69 ms | 0.32 ms |
| `long_text` | 13.23 ms | 15.94 ms | 0.67 ms |

Elements of up to 256 bytes are in the table. An earlier version kept everything above 64 bytes outside. That filled maps with 256-byte values 2 to 15 times as fast as now, but finding them took 19 to 43% longer than in the first version.

Smaller segments shorten this further, to about 0.07 ms with 64 KB. But then more tables have a directory, and searching for integers at 30,000 elements took 10 to 30% longer.

## Things that went wrong

- **One size favoured one table.** Right after growing, a table is half empty. Tables grow at different sizes, so a single size mostly shows which one has just grown.
- **One big function favoured one table too.** With all operations inlined into one function, GCC ran out of registers in some loops, and the same lookup took up to 50% longer. Each operation is now a function of its own.

- **Clang removed lookups.** A set's `*find(k)` equals `k`, so Clang used `k` and dropped the search in `std` and EASTL. The benchmark now reads through a pointer that the compiler knows nothing about.
- **Copying a `vibes::unordered_map` waited for one cache miss at a time** in code from Clang. Requesting the groups for a whole block of elements first cut it from about 80 to 22 ns per element at a million elements, and from about 32 to 23 with GCC. Growing uses the same loop for keys that are not plain integers.

## Running it

EASTL is not part of this repository. Fetch it next to the sources:

```sh
git clone --depth 1 -b 3.27.01 https://github.com/electronicarts/EASTL cache/eastl/EASTL
git clone https://github.com/electronicarts/EABase cache/eastl/EABase
git -C cache/eastl/EABase checkout 0699a15efdfd20b6cecf02153bfa5663decb653c

for c in g++ clang++; do
  $c -std=c++20 -O3 -DNDEBUG -march=native -Iinclude \
    -isystem cache/eastl/EASTL/include -isystem cache/eastl/EABase/include/Common \
    bench/unordered/bench.cpp cache/eastl/EASTL/source/{hashtable,allocator_eastl,assert}.cpp -o build-bench-$c
done

python3 bench/unordered/run.py gcc=./build-bench-g++ clang=./build-bench-clang++ --cpu 12 --out results.csv
```

The full run takes about 17 minutes. `--cases`, `--sizes` and `--rounds` make it shorter.

For elements of different sizes, build `sizes.cpp` once for each version of the library to compare. It includes Boost if the compiler finds it.

```sh
g++ -std=c++20 -O3 -DNDEBUG -march=native -Iinclude bench/unordered/sizes.cpp -o build-sizes
python3 bench/unordered/sizes.py ours=./build-sizes:fastfast boost=./build-sizes:boost --cpu 12 --out sizes.csv
```

`loops.cpp` times loops, searches, insertions and erasures that go through iterators, in `std`, `vibes` and fast containers with 1 to 100,000 elements. The comment at its top says how to build and run it.

`changes.cpp` times everything that adds, copies or erases elements of `unordered_map` and `unordered_set`, for numbers, strings, smart pointers and the user's own types.

`few_strings.py` compares maps with 1 to 100 strings between commits and with `std`. It builds each commit's headers with both compilers and three alignments of the code, and runs every container in a process of its own, because in a shared one the memory that one container has freed slows down the next. `few_strings.py --help` has more. **With `--own` the keys are of an own type** with an own hash and `==`. Run that too after a change to small maps, because such keys take other paths: finding one among 2 to 4 was once several times slower than with `std`, and only the timings with standard strings were being watched.

```sh
python3 bench/unordered/few_strings.py build before=main after=HEAD
python3 bench/unordered/few_strings.py time before:unordered,fast,fastfast after:unordered,fast,fastfast --cpu 12
python3 bench/unordered/few_strings.py time before:unordered after:unordered --own --kinds 4-12:0 --out few-own.csv --cpu 12
```
