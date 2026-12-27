# Unordered container benchmarks

`vibes::unordered_*`, `fast_unordered_*` and `fastfast_unordered_*` against `std::unordered_set` and `std::unordered_map` (libstdc++ 15.2) and `eastl::hash_set` and `eastl::hash_map` (EASTL 3.27.01). The [wiki page](../../wiki/our-hash-tables.md) explains the designs and discusses the results. [9950x3d.csv](9950x3d.csv) has every median and its spread, with `vibes::unordered_*` in the column `vibes`.

## Method

- One Ryzen 9 9950X3D under WSL2, GCC 15.2 and Clang 21.1.8, `-O3 -march=znver5`. Clang also uses libstdc++. WSL does not show which cores have the larger L3 cache, so we do not know which kind the timings used.
- Every timing is its own process, pinned to one CPU. The table has the median of three rounds, and the implementations take turns. A run is repeated if other programs kept more than half a CPU busy.
- Every container uses the same `std::hash`. Values are 64-bit integers.
- Sizes are 16, 256, 3,000, 65,536, 1,048,576 and 1,600,000 elements. For small sizes there are many containers, with 65,536 elements in total. 3,000 and 1,600,000 nearly fill our tables for 64-bit keys, which is their worst case for searching.
- Lookups use random keys. "Each waiting for the last" makes the next key depend on the last result, so the CPU cannot overlap them.
- Of the 5148 medians, 675 come from rounds that were more than 30% apart. Small differences in single rows mean little.

## Average speedup

Geometric means over all keys, sizes and both compilers. Below 1 we are slower, or need more memory. Destroying a container is left out, because it costs nothing at all for some of ours and would distort the averages. It is in the CSV.

| Operation | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 1.54× | 1.31× | 1.87× | 1.60× | 1.93× | 1.65× |
| Find and read | 1.10× | 0.80× | 1.58× | 1.15× | 2.00× | 1.46× |
| Check a key that is there | 2.00× | 1.96× | 2.28× | 2.23× | 2.28× | 2.23× |
| Check a key that isn't | 2.85× | 2.07× | 3.02× | 2.19× | 3.02× | 2.18× |
| Find, each waiting for the last | 1.14× | 0.93× | 1.79× | 1.45× | 1.93× | 1.57× |
| `++m[key]` | 0.79× | 0.75× | 1.18× | 1.13× | 1.20× | 1.15× |
| Iterate | 5.33× | 5.34× | 1.29× | 1.29× | 4.03× | 4.04× |
| Copy | 1.53× | 1.45× | 3.68× | 3.49× | 3.72× | 3.53× |
| Erase one, insert one | 1.42× | 1.00× | 2.57× | 1.82× | 2.68× | 1.90× |
| Find after replacing everything | 1.14× | 0.83× | 1.52× | 1.10× | 2.02× | 1.47× |
| Iterate after replacing everything | 10.19× | 5.47× | 2.10× | 1.13× | 6.00× | 3.22× |
| Erase by key | 2.73× | 2.07× | 5.43× | 4.12× | 5.77× | 4.38× |
| Read through an old iterator | 0.64× | 0.82× | 0.39× | 0.51× | – | – |
| Memory | 0.94× | 0.89× | 1.98× | 1.89× | 1.98× | 1.89× |

| Container and keys | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| `set`, random 32-bit | 3.10× | 2.61× | 5.34× | 4.51× | 6.73× | 5.67× |
| `set`, random 64-bit | 2.58× | 2.20× | 3.48× | 2.97× | 4.16× | 3.55× |
| `set`, 12 characters | 2.36× | 1.71× | 1.81× | 1.31× | 2.42× | 1.76× |
| `map`, random 64-bit | 2.24× | 1.91× | 2.58× | 2.20× | 3.19× | 2.72× |
| `map`, 0, 1, 2, … | 1.15× | 0.77× | 1.38× | 0.92× | 1.66× | 1.11× |
| `map`, 29 characters | 1.57× | 1.31× | 1.03× | 0.86× | 1.57× | 1.32× |

## In nanoseconds

GCC, `map` with random 64-bit keys, 3,000 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 35.0 | 29.8 | 24.0 | 16.2 | 15.9 |
| Find and read | 10.8 | 10.9 | 9.3 | 6.9 | 6.4 |
| Check a key that is there | 10.8 | 15.1 | 4.8 | 4.9 | 4.9 |
| Check a key that isn't | 15.5 | 13.8 | 3.5 | 3.4 | 3.5 |
| Find, each waiting for the last | 26.0 | 21.7 | 25.2 | 18.3 | 16.7 |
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
| Find, each waiting for the last | 198 | 144 | 153 | 90.1 | 80.5 |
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

GCC, `map` with the keys 0, 1, 2 and so on, 1,048,576 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 26.7 | 20.7 | 57.6 | 45.0 | 47.2 |
| Find and read | 37.5 | 23.1 | 58.2 | 33.7 | 27.9 |
| Check a key that is there | 33.9 | 24.0 | 21.2 | 19.9 | 19.8 |
| Check a key that isn't | 30.4 | 23.9 | 22.5 | 21.6 | 21.8 |
| Find, each waiting for the last | 128 | 108 | 156 | 88.3 | 87.6 |
| `++m[key]` | 35.5 | 36.4 | 65.9 | 33.4 | 31.6 |
| Iterate | 0.9 | 0.9 | 0.8 | 3.5 | 1.7 |
| Copy | 18.1 | 16.5 | 30.0 | 10.3 | 10.1 |
| Destroy | 8.0 | 8.3 | 2.4 | 2.2 | 2.1 |
| Erase one, insert one | 248 | 160 | 202 | 90.2 | 89.5 |
| Find after replacing everything | 44.7 | 22.2 | 65.0 | 39.3 | 29.7 |
| Iterate after replacing everything | 54.9 | 0.8 | 0.8 | 3.5 | 1.7 |
| Erase by key | 222 | 160 | 77.6 | 34.2 | 30.5 |
| Read through an old iterator | 7.6 | 10.5 | 14.5 | 32.4 | – |
| Memory, bytes per element | 43.0 | 40.1 | 57.3 | 32.0 | 32.0 |

GCC, `map` with 29-character strings, 1,048,576 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 375 | 272 | 99.6 | 262 | 216 |
| Find and read | 256 | 223 | 271 | 301 | 231 |
| Check a key that is there | 248 | 244 | 238 | 200 | 203 |
| Check a key that isn't | 240 | 201 | 134 | 134 | 131 |
| Find, each waiting for the last | 335 | 282 | 269 | 269 | 208 |
| `++m[key]` | 251 | 225 | 260 | 254 | 244 |
| Iterate | 77.2 | 19.3 | 5.8 | 61.5 | 14.5 |
| Copy | 151 | 162 | 63.6 | 150 | 151 |
| Destroy | 18.2 | 22.9 | 18.0 | 18.9 | 19.0 |
| Erase one, insert one | 849 | 654 | 629 | 540 | 534 |
| Find after replacing everything | 260 | 224 | 264 | 311 | 235 |
| Iterate after replacing everything | 113 | 19.0 | 5.6 | 60.8 | 13.9 |
| Erase by key | 735 | 582 | 465 | 365 | 380 |
| Read through an old iterator | 8.4 | 11.0 | 13.8 | 83.2 | – |
| Memory, bytes per element | 75.0 | 72.1 | 74.2 | 77.0 | 77.0 |

## Things that went wrong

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
