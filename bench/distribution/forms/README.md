# Where to keep the keys: in the buckets, or in leaves behind a table

`dist::uniform` keeps the keys in the buckets themselves. The other way is a table indexed by the first bits of the key, with a pointer to a leaf in each entry, as in a B− tree without the inner levels. This compares both on uniform 32-bit keys, with prototypes that share the leaf code. The types in the library are not changed.

| Name | Form |
|---|---|
| `tree` | `fastfastset`, for comparison |
| `inline` | Buckets of one cache line that hold the keys, the form of `dist::uniform` |
| `leaves1` to `leaves16` | A table of pointers to sorted leaves, with that many keys for each entry on average |
| `array2`, `array8` | One sorted array with a table of positions. It is rebuilt to change it, so it has no `replace` |

`g++ -std=c++20 -O3 -march=native -Iinclude bench/distribution/forms/forms.cpp`, on a Ryzen 9 9950X3D under WSL. [results.csv](results.csv) has every run. Medians of five rounds, in ns. The core group and its L3 cache are not known.

## 1,024 keys

| Operation | `tree` | `inline` | `leaves1` | `leaves2` | `leaves4` | `leaves8` | `leaves16` | `array2` | `array8` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| find, key is there | 5.03 | 1.84 | 2.73 | 3.13 | 4.15 | 6.4 | 8.14 | 1.55 | 1.49 |
| find, key is not there | 4.65 | 1.79 | 2.29 | 2.49 | 3.14 | 4.83 | 4.79 | 1.32 | 1.28 |
| find, each waiting for the last | 16.9 | 12 | 14.3 | 13.7 | 13.7 | 13.3 | 12.2 | 12.3 | 11.4 |
| lower_bound | 5 | 5.1 | 2.78 | 2.85 | 3.37 | 4.36 | 6.44 | 1.64 | 1.57 |
| lower_bound, each waiting | 23.5 | 12.8 | 15.4 | 15 | 14.7 | 15.2 | 16.8 | 12.9 | 11.9 |
| insert into an empty one | 22.6 | 15.9 | 16 | 14.7 | 14.8 | 15.1 | 16.5 | 28.1 | 25.7 |
| erase one, insert one | 24.8 | 5.27 | 15.4 | 16 | 16.9 | 17.5 | 19.6 | – | – |
| walk, per key | 0.421 | 0.473 | 0.254 | 0.264 | 0.251 | 0.251 | 0.255 | 0.0281 | 0.0325 |
| bytes per key | 8.86 | 13.6 | 12.1 | 10.1 | 9.12 | 8.62 | 8.38 | 6.15 | 4.65 |

## 65,536 keys

| Operation | `tree` | `inline` | `leaves1` | `leaves2` | `leaves4` | `leaves8` | `leaves16` | `array2` | `array8` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| find, key is there | 6.38 | 1.65 | 2.68 | 2.99 | 4.07 | 6.57 | 8.14 | 1.54 | 1.48 |
| find, key is not there | 5.93 | 1.7 | 2.25 | 2.43 | 3.06 | 4.91 | 4.58 | 1.29 | 1.27 |
| find, each waiting for the last | 20.1 | 11.8 | 13.9 | 13.2 | 13.2 | 12.7 | 11.7 | 12.1 | 11.2 |
| lower_bound | 6.41 | 4.34 | 2.73 | 2.71 | 3.36 | 4.43 | 6.5 | 1.6 | 1.54 |
| lower_bound, each waiting | 26.7 | 12.1 | 14.7 | 14.1 | 14 | 14.5 | 16.1 | 12.6 | 11.6 |
| insert into an empty one | 31.6 | 14.9 | 14.9 | 14.4 | 14.1 | 14.9 | 16.1 | 41.6 | 39.7 |
| erase one, insert one | 29.8 | 3.92 | 14.3 | 14.3 | 15.2 | 16.4 | 17.6 | – | – |
| walk, per key | 0.34 | 0.338 | 0.289 | 0.288 | 0.284 | 0.288 | 0.271 | 0.0288 | 0.0287 |
| bytes per key | 7.85 | 9.89 | 12 | 10 | 9 | 8.5 | 8.25 | 6 | 4.5 |

## 1,048,576 keys

| Operation | `tree` | `inline` | `leaves1` | `leaves2` | `leaves4` | `leaves8` | `leaves16` | `array2` | `array8` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| find, key is there | 14.9 | 3.35 | 6.71 | 5.03 | 6.15 | 8.59 | 10.2 | 3.38 | 2.85 |
| find, key is not there | 13.7 | 2.77 | 5.67 | 4.26 | 4.74 | 6.7 | 6.99 | 4.1 | 2.44 |
| find, each waiting for the last | 34.6 | 31.4 | 114 | 49.4 | 37 | 33.9 | 20 | 38.3 | 29.6 |
| lower_bound | 14.9 | 5.74 | 7.39 | 4.74 | 5.04 | 6.02 | 7.94 | 3.48 | 2.99 |
| lower_bound, each waiting | 85.6 | 53.3 | 151 | 107 | 61.2 | 47.2 | 56.9 | 40.3 | 31.9 |
| insert into an empty one | 52.3 | 15.8 | 23.1 | 18.8 | 19.4 | 19 | 20.8 | 50.8 | 48.5 |
| erase one, insert one | 64 | 8.88 | 40.1 | 26.7 | 24.2 | 26.9 | 28.9 | – | – |
| walk, per key | 1.33 | 0.348 | 4.12 | 3.59 | 3.63 | 2.21 | 1.11 | 0.0433 | 0.0472 |
| bytes per key | 8.09 | 7.93 | 12 | 10 | 9 | 8.5 | 8.25 | 6 | 4.5 |

## 16,777,216 keys

| Operation | `tree` | `inline` | `leaves1` | `leaves2` | `leaves4` | `leaves8` | `leaves16` | `array2` | `array8` |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| find, key is there | 98 | 20.4 | 37 | 38.6 | 90.3 | 71.4 | 95.8 | 42 | 58.3 |
| find, key is not there | 90.9 | 18 | 35.5 | 39.3 | 61.5 | 75.9 | 114 | 35.8 | 37.7 |
| find, each waiting for the last | 178 | 180 | 316 | 319 | 552 | 423 | 267 | 605 | 577 |
| lower_bound | 109 | 33.1 | 37.9 | 37.4 | 64.7 | 73.3 | 89.5 | 42.1 | 37.9 |
| lower_bound, each waiting | 338 | 168 | 318 | 363 | 589 | 664 | 754 | 581 | 643 |
| insert into an empty one | 147 | 40.6 | 90.8 | 86.3 | 171 | 180 | 174 | 118 | 117 |
| erase one, insert one | 201 | 28.6 | 91.5 | 90.1 | 197 | 196 | 229 | – | – |
| walk, per key | 3.9 | 0.505 | 6.15 | 7.63 | 13.3 | 15.5 | 14.8 | 0.142 | 0.368 |
| bytes per key | 8.63 | 11.8 | 12 | 10 | 9 | 8.5 | 8.25 | 6 | 4.5 |

## What it means

- **Buckets that hold the keys stay the default.** Finding a key takes 1.5 to 2.1 times as long through the table, and erasing and inserting 3 to 4 times as long, because the leaf is one more place in memory to go to. Building up a set is about equal up to 65,536 keys. After that the buckets are faster.
- **The table wins `lower_bound` when nothing waits for the answer**, by 1.2 to 1.8 times up to a million keys. With 16 million keys the buckets win that too.
- **Two keys per entry is the best fill for a table.** It is as fast as one or close to it, and takes 10 bytes a key instead of 12. The buckets take 8 to 14. Eight keys per entry save another 1.5 bytes, but finding a key takes twice as long.
- **If nothing changes after building**, use the sorted array. It takes 4.5 to 6 bytes a key and has the fastest `lower_bound` up to a million keys. Walking through it is about ten times as fast. Only sets beyond the caches find keys faster in buckets.
