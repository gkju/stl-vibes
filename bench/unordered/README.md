# Unordered container benchmarks

**The aim is an easy, all-inclusive package that improves on the STL**, not a contest with state-of-the-art specialised libraries. Those may be as fast or faster. The comparisons with Boost below show where that is so for hash tables.

`vibes::unordered_*`, `fast_unordered_*` and `fastfast_unordered_*` against `std::unordered_set` and `std::unordered_map` (libstdc++ 15.2) and `eastl::hash_set` and `eastl::hash_map` (EASTL 3.27.01). The [wiki page](../../wiki/our-hash-tables.md) explains the designs and discusses the results. [9950x3d.csv](9950x3d.csv) has every median and its spread, with `vibes::unordered_*` in the column `vibes`.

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

GCC, `map` with the keys 0, 1, 2 and so on, 1,048,576 elements:

| ns per operation | std | EASTL | unordered | fast | fastfast |
|---|--:|--:|--:|--:|--:|
| Insert into an empty one | 26.7 | 20.7 | 57.6 | 45.0 | 47.2 |
| Find and read | 37.5 | 23.1 | 58.2 | 33.7 | 27.9 |
| Check a key that is there | 33.9 | 24.0 | 21.2 | 19.9 | 19.8 |
| Check a key that isn't | 30.4 | 23.9 | 22.5 | 21.6 | 21.8 |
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

## Elements of different sizes

`fastfast_unordered_map` with its current table, its first one, and `boost::unordered_flat_map` 1.86. The numbers are its times relative to the other two, so **less than 1 means that the current one is faster**, or less memory. [sizes-9950x3d.csv](sizes-9950x3d.csv) has the nanoseconds.

- `int8`, `int64` and `int256` are 64-bit keys with values of that many bytes. `int4` is a 32-bit key and value. `pair16`, `key64` and `key256` are structs of that size as keys, with 8-byte values. `text` is a 12-character string, and `long_text` a 29-character one that needs its own memory.
- Each band has three sizes within one doubling, because a table that has just grown is half empty and fast. The best of two passes counts, each on one CPU with GCC and `-O3 -march=native`.
- "Each waiting for the last" makes the next key depend on the last result, so the CPU cannot overlap them. This is another program than the one above, and no lookup asks for the same key as the one before.
- "Check for a key that is there half the time" is `contains` with a mix of keys that nobody can guess. The other finds are `get`.
- Copies at around 30,000 elements differ by up to 20 times in both directions. Either table is at a size there where the allocator probably gets new memory from the system each time, so don't read much into them.

Around 700 to 1,150 elements, against the first version:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.67 | 0.88 | 1.13 | 1.34 | 0.71 | 0.86 | 1.10 | 0.79 | 0.68 |
| Find a key that is there | 0.71 | 0.65 | 0.72 | 0.76 | 0.66 | 0.85 | 0.89 | 0.89 | 0.97 |
| Find a key that isn't | 1.17 | 1.07 | 1.09 | 1.20 | 0.85 | 0.92 | 0.96 | 0.85 | 0.90 |
| Check for a key that is there half the time | 0.28 | 0.27 | 0.29 | 0.33 | 0.86 | 0.93 | 1.00 | 0.99 | 0.95 |
| Find, each waiting for the last | 0.93 | 0.93 | 0.96 | 0.96 | 1.02 | 1.06 | 1.00 | 1.08 | 1.06 |
| Put erased keys back | 0.77 | 0.66 | 0.58 | 0.60 | 0.66 | 0.81 | 0.84 | 0.82 | 0.88 |
| Erase one, insert one | 0.71 | 0.58 | 0.74 | 0.74 | 0.79 | 0.92 | 0.77 | 0.89 | 0.90 |
| Find after replacing everything | 1.12 | 0.88 | 0.88 | 0.80 | 0.75 | 0.88 | 0.72 | 0.91 | 0.86 |
| Find a missing key, after that | 1.59 | 1.18 | 1.17 | 1.14 | 1.01 | 1.01 | 0.95 | 0.94 | 0.82 |
| Iterate | 0.87 | 0.86 | 0.67 | 0.75 | 0.50 | 0.53 | 0.52 | 0.67 | 0.65 |
| Copy | 0.97 | 1.23 | 1.28 | 1.21 | 1.02 | 0.98 | 0.94 | 0.76 | 0.80 |
| Memory | 1.00 | 1.26 | 1.26 | 1.26 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |
| Memory after replacing everything | 0.80 | 1.00 | 1.00 | 1.00 | 0.81 | 0.77 | 0.75 | 0.78 | 0.86 |

Around 700 to 1,150 elements, against Boost:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.62 | 0.89 | 1.05 | 1.26 | 0.84 | 1.00 | 1.19 | 0.95 | 0.91 |
| Find a key that is there | 0.81 | 0.96 | 0.98 | 1.02 | 1.02 | 1.05 | 0.99 | 1.07 | 1.06 |
| Find a key that isn't | 0.97 | 1.00 | 1.11 | 1.30 | 1.11 | 1.08 | 1.06 | 1.01 | 1.13 |
| Check for a key that is there half the time | 0.28 | 0.30 | 0.31 | 0.35 | 0.95 | 0.98 | 1.01 | 1.07 | 1.09 |
| Find, each waiting for the last | 1.15 | 1.23 | 1.21 | 1.20 | 1.08 | 1.08 | 1.03 | 1.14 | 1.10 |
| Put erased keys back | 0.82 | 0.79 | 0.70 | 0.70 | 0.82 | 1.03 | 0.98 | 1.10 | 1.16 |
| Erase one, insert one | 0.92 | 0.85 | 0.83 | 0.82 | 0.91 | 1.00 | 0.95 | 1.00 | 1.05 |
| Find after replacing everything | 1.05 | 1.19 | 1.13 | 1.11 | 1.02 | 1.03 | 0.94 | 1.06 | 1.05 |
| Find a missing key, after that | 0.88 | 0.81 | 0.90 | 1.07 | 0.97 | 1.03 | 1.03 | 0.99 | 1.04 |
| Iterate | 0.68 | 0.99 | 0.82 | 0.88 | 0.53 | 0.54 | 0.60 | 0.55 | 0.56 |
| Copy | 0.92 | 1.27 | 1.17 | 1.19 | 1.00 | 0.97 | 0.95 | 1.01 | 1.00 |
| Memory | 0.95 | 1.26 | 1.18 | 1.18 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |
| Memory after replacing everything | 0.95 | 1.26 | 1.18 | 1.18 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |

Around 20,000 to 33,000 elements, against the first version:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.89 | 0.89 | 0.81 | 0.62 | 0.97 | 0.95 | 0.70 | 0.90 | 0.70 |
| Find a key that is there | 0.62 | 0.70 | 0.81 | 0.81 | 0.80 | 0.92 | 1.01 | 0.97 | 1.01 |
| Find a key that isn't | 0.98 | 1.14 | 1.16 | 1.19 | 0.90 | 0.94 | 0.98 | 0.89 | 0.89 |
| Check for a key that is there half the time | 0.34 | 0.35 | 0.39 | 0.39 | 0.77 | 0.87 | 1.05 | 1.06 | 1.05 |
| Find, each waiting for the last | 0.93 | 0.95 | 0.94 | 0.98 | 1.18 | 1.13 | 1.09 | 1.17 | 1.13 |
| Put erased keys back | 0.63 | 0.80 | 0.99 | 0.90 | 0.65 | 0.71 | 0.77 | 0.75 | 0.98 |
| Erase one, insert one | 0.64 | 0.80 | 1.03 | 1.03 | 0.81 | 0.98 | 1.04 | 0.94 | 1.01 |
| Find after replacing everything | 0.81 | 1.21 | 1.11 | 0.72 | 0.79 | 0.93 | 0.92 | 0.94 | 0.86 |
| Find a missing key, after that | 1.19 | 1.38 | 1.34 | 1.32 | 0.96 | 1.01 | 0.99 | 0.92 | 0.86 |
| Iterate | 1.10 | 0.75 | 0.54 | 0.55 | 0.58 | 0.61 | 0.78 | 0.76 | 0.78 |
| Copy | 0.44 | 0.05 | 0.64 | 0.91 | 1.30 | 1.03 | 6.86 | 0.93 | 0.47 |
| Memory | 1.26 | 1.00 | 1.00 | 1.00 | 1.29 | 1.21 | 1.19 | 1.24 | 1.14 |
| Memory after replacing everything | 1.00 | 0.79 | 0.79 | 0.79 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |

Around 20,000 to 33,000 elements, against Boost:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.89 | 1.15 | 1.00 | 0.98 | 1.18 | 1.16 | 0.86 | 1.10 | 0.67 |
| Find a key that is there | 0.68 | 0.85 | 1.06 | 1.02 | 1.13 | 1.11 | 1.14 | 1.15 | 1.08 |
| Find a key that isn't | 0.79 | 0.95 | 1.13 | 1.12 | 1.13 | 1.10 | 1.09 | 1.05 | 0.91 |
| Check for a key that is there half the time | 0.30 | 0.36 | 0.42 | 0.38 | 0.84 | 0.94 | 1.07 | 1.15 | 1.03 |
| Find, each waiting for the last | 1.08 | 1.14 | 1.34 | 1.26 | 1.22 | 1.14 | 1.13 | 1.21 | 1.12 |
| Put erased keys back | 0.57 | 0.56 | 0.50 | 0.42 | 0.66 | 0.72 | 0.77 | 0.81 | 1.10 |
| Erase one, insert one | 0.45 | 0.60 | 0.64 | 0.40 | 0.61 | 0.72 | 0.64 | 0.74 | 0.84 |
| Find after replacing everything | 0.70 | 1.22 | 1.31 | 1.08 | 0.97 | 1.06 | 0.75 | 1.08 | 0.90 |
| Find a missing key, after that | 0.58 | 0.84 | 0.95 | 0.99 | 0.82 | 0.94 | 1.05 | 0.96 | 0.81 |
| Iterate | 0.89 | 1.03 | 0.87 | 0.84 | 0.64 | 0.66 | 0.97 | 0.68 | 0.70 |
| Copy | 0.41 | 0.07 | 0.81 | 5.89 | 1.31 | 1.03 | 7.49 | 1.36 | 0.55 |
| Memory | 1.19 | 1.26 | 1.18 | 1.18 | 1.29 | 1.21 | 1.19 | 1.24 | 1.14 |
| Memory after replacing everything | 1.19 | 1.26 | 1.18 | 1.18 | 1.29 | 1.21 | 1.19 | 1.24 | 1.14 |

Around 180,000 to 300,000 elements, against the first version:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 1.07 | 1.10 | 0.66 | 0.64 | 0.89 | 0.62 | 0.68 | 0.68 | 0.77 |
| Find a key that is there | 0.86 | 0.77 | 0.83 | 0.88 | 0.90 | 1.02 | 1.08 | 1.08 | 0.99 |
| Find a key that isn't | 1.23 | 1.34 | 0.84 | 1.28 | 1.09 | 0.98 | 0.97 | 0.95 | 0.92 |
| Check for a key that is there half the time | 0.40 | 0.40 | 0.44 | 0.67 | 1.03 | 1.20 | 1.09 | 1.06 | 1.01 |
| Find, each waiting for the last | 1.04 | 1.06 | 0.97 | 1.02 | 1.26 | 1.31 | 1.11 | 1.14 | 1.10 |
| Put erased keys back | 0.78 | 0.73 | 0.65 | 0.60 | 0.91 | 1.11 | 1.14 | 0.94 | 1.08 |
| Erase one, insert one | 0.89 | 0.71 | 0.45 | 0.57 | 0.89 | 0.80 | 1.19 | 0.67 | 1.00 |
| Find after replacing everything | 1.14 | 0.90 | 0.65 | 0.86 | 0.82 | 0.87 | 1.11 | 0.73 | 0.95 |
| Find a missing key, after that | 1.58 | 1.38 | 0.51 | 1.21 | 1.17 | 0.98 | 1.03 | 0.91 | 0.92 |
| Iterate | 0.84 | 1.15 | 1.28 | 0.88 | 0.58 | 0.70 | 0.60 | 0.74 | 0.83 |
| Copy | 0.67 | 1.07 | 1.95 | 1.14 | 1.01 | 0.91 | 0.87 | 0.80 | 0.90 |
| Memory | 1.00 | 1.26 | 1.26 | 1.26 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |
| Memory after replacing everything | 0.79 | 1.00 | 1.00 | 1.00 | 0.81 | 0.76 | 0.75 | 0.78 | 0.86 |

Around 180,000 to 300,000 elements, against Boost:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.89 | 0.95 | 0.71 | 0.70 | 0.80 | 0.71 | 0.71 | 0.78 | 0.77 |
| Find a key that is there | 0.93 | 0.93 | 1.21 | 1.11 | 1.22 | 1.18 | 1.10 | 1.21 | 1.09 |
| Find a key that isn't | 1.30 | 1.40 | 2.13 | 2.22 | 1.33 | 1.42 | 1.31 | 1.30 | 0.97 |
| Check for a key that is there half the time | 0.40 | 0.42 | 0.49 | 0.51 | 1.09 | 1.23 | 0.86 | 1.16 | 1.06 |
| Find, each waiting for the last | 1.13 | 1.15 | 1.63 | 1.33 | 1.24 | 1.38 | 1.10 | 1.24 | 1.09 |
| Put erased keys back | 1.01 | 1.20 | 0.81 | 0.81 | 1.24 | 1.20 | 1.14 | 1.58 | 1.32 |
| Erase one, insert one | 1.14 | 1.08 | 0.69 | 0.87 | 1.15 | 0.93 | 1.15 | 1.27 | 1.00 |
| Find after replacing everything | 1.16 | 1.10 | 1.02 | 1.03 | 1.07 | 1.09 | 1.13 | 0.83 | 1.10 |
| Find a missing key, after that | 1.39 | 1.30 | 1.63 | 1.83 | 1.30 | 1.40 | 1.33 | 1.27 | 0.98 |
| Iterate | 0.71 | 1.37 | 1.08 | 1.02 | 0.62 | 0.80 | 0.73 | 1.08 | 1.47 |
| Copy | 0.66 | 1.07 | 1.05 | 1.08 | 0.98 | 0.87 | 0.88 | 2.02 | 1.31 |
| Memory | 0.94 | 1.26 | 1.18 | 1.17 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |
| Memory after replacing everything | 0.94 | 1.26 | 1.18 | 1.18 | 1.02 | 0.96 | 0.94 | 0.99 | 0.99 |

At 2 and 2.8 million elements, one pass, against the first version:

| | `int4` | `int8` | `int64` | `pair16` | `key64` | `text` |
|---|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 0.94 | 0.94 | 0.71 | 0.73 | 0.73 | 0.61 |
| Find a key that is there | 0.81 | 0.74 | 0.80 | 0.98 | 1.05 | 1.18 |
| Find a key that isn't | 0.91 | 1.15 | 1.14 | 1.16 | 1.25 | 1.27 |
| Check for a key that is there half the time | 0.71 | 0.94 | 0.95 | 1.13 | 1.19 | 1.23 |
| Find, each waiting for the last | 0.97 | 0.97 | 1.06 | 1.42 | 1.40 | 1.38 |
| Put erased keys back | 0.86 | 0.76 | 0.65 | 0.98 | 1.25 | 1.21 |
| Erase one, insert one | 0.70 | 0.83 | 0.97 | 0.91 | 1.19 | 1.04 |
| Find after replacing everything | 0.84 | 0.80 | 0.85 | 0.95 | 0.98 | 1.15 |
| Find a missing key, after that | 0.89 | 1.14 | 1.10 | 1.10 | 1.06 | 1.15 |
| Iterate | 0.86 | 1.32 | 1.64 | 0.90 | 0.55 | 0.87 |
| Copy | 0.92 | 1.32 | 1.28 | 0.93 | 0.84 | 0.85 |
| Memory | 1.00 | 1.41 | 1.40 | 1.02 | 0.96 | 0.99 |
| Memory after replacing everything | 0.71 | 1.00 | 1.00 | 0.72 | 0.68 | 0.70 |

At 2 and 2.8 million elements, one pass, against Boost:

| | `int4` | `int8` | `int64` | `pair16` | `key64` | `text` |
|---|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 1.10 | 1.28 | 0.89 | 0.90 | 0.82 | 0.93 |
| Find a key that is there | 0.98 | 0.97 | 1.24 | 1.31 | 1.28 | 1.28 |
| Find a key that isn't | 2.27 | 2.94 | 2.90 | 1.53 | 1.85 | 1.81 |
| Check for a key that is there half the time | 0.81 | 1.16 | 1.17 | 1.22 | 1.23 | 1.24 |
| Find, each waiting for the last | 1.07 | 1.09 | 1.43 | 1.42 | 1.41 | 1.39 |
| Put erased keys back | 1.12 | 1.16 | 0.93 | 1.33 | 1.30 | 1.89 |
| Erase one, insert one | 1.15 | 1.30 | 1.19 | 1.34 | 1.37 | 1.68 |
| Find after replacing everything | 1.05 | 1.01 | 1.26 | 1.32 | 1.29 | 1.30 |
| Find a missing key, after that | 2.01 | 2.38 | 2.35 | 1.46 | 1.61 | 1.79 |
| Iterate | 0.73 | 1.51 | 1.11 | 1.05 | 0.66 | 1.52 |
| Copy | 0.89 | 1.33 | 1.20 | 0.92 | 0.87 | 1.10 |
| Memory | 0.94 | 1.41 | 1.30 | 1.02 | 0.96 | 0.99 |
| Memory after replacing everything | 0.94 | 1.41 | 1.32 | 1.02 | 0.96 | 0.99 |

With Clang and one pass, averaged over the two smaller bands:

| | `int4` | `int8` | `int64` | `int256` | `pair16` | `key64` | `key256` | `text` | `long_text` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map, against the first version | 0.81 | 0.88 | 0.92 | 0.85 | 0.90 | 0.96 | 0.76 | 0.88 | 0.76 |
| Fill an empty map, against Boost | 0.73 | 0.97 | 0.99 | 1.06 | 0.86 | 0.90 | 0.80 | 0.94 | 0.72 |
| Find a key that is there, against the first version | 1.02 | 1.01 | 0.96 | 0.99 | 0.88 | 0.88 | 0.97 | 1.04 | 1.05 |
| Find a key that is there, against Boost | 1.00 | 1.13 | 1.06 | 1.05 | 1.01 | 1.00 | 1.08 | 1.14 | 1.08 |
| Find a key that isn't, against the first version | 1.19 | 1.24 | 1.10 | 1.20 | 0.92 | 0.97 | 0.94 | 0.96 | 0.94 |
| Find a key that isn't, against Boost | 0.94 | 1.04 | 1.06 | 1.21 | 1.03 | 1.07 | 1.05 | 1.05 | 1.03 |
| Check for a key that is there half the time, against the first version | 0.31 | 0.29 | 0.35 | 0.36 | 0.88 | 0.94 | 0.98 | 1.04 | 1.02 |
| Check for a key that is there half the time, against Boost | 0.28 | 0.31 | 0.35 | 0.36 | 0.91 | 0.97 | 1.02 | 1.07 | 1.03 |
| Find, each waiting for the last, against the first version | 0.92 | 0.94 | 0.96 | 0.97 | 1.08 | 1.07 | 1.05 | 1.11 | 1.10 |
| Find, each waiting for the last, against Boost | 1.03 | 1.11 | 1.24 | 1.20 | 1.09 | 1.07 | 1.05 | 1.11 | 1.09 |
| Put erased keys back, against the first version | 0.92 | 0.84 | 0.77 | 0.76 | 0.60 | 0.78 | 0.82 | 0.84 | 0.97 |
| Put erased keys back, against Boost | 0.63 | 0.62 | 0.62 | 0.62 | 0.76 | 0.83 | 0.86 | 0.92 | 1.07 |
| Erase one, insert one, against the first version | 0.87 | 0.85 | 0.85 | 0.69 | 0.92 | 1.08 | 0.89 | 0.99 | 0.95 |
| Erase one, insert one, against Boost | 0.51 | 0.60 | 0.69 | 0.53 | 0.70 | 0.78 | 0.72 | 0.83 | 0.85 |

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
