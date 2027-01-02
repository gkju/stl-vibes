# Sorting benchmarks

**The aim is an easy, all-inclusive package that improves on the STL**, not a contest with state-of-the-art specialised libraries. Those may be as fast or faster. This page compares with `std::sort` and EASTL, and has no timings of the authors' own vqsort. In the CSV files, `vqsort` stands for `vibes::sort`.

`vibes::sort` is a vectorised quicksort, `vibes::samplesort` splits into up to 256 buckets at once, and `vibes::parallel_sort` does that on several threads. `vibes::heap_sort` is a part of what `vibes::sort` falls back to when its pivots are bad. All timings are from a Ryzen 9 9950X3D under WSL2, with GCC 15.2.0 and Clang 21.1.8.

**The samplesort timings predate two changes in `vibes::sort`**, which it uses for its buckets. One makes short and ordered inputs faster, as described below. The other is a fix: equal keys took about 40 times as long if the array ended right before an unmapped page. In a short check the fix changed the time for random keys by between 5% less and 9% more.

## `vibes::sort` against `std::sort`

[`vibes::sort`](../../include/vibes/detail/sort.hpp) starts from the ideas of [vqsort](https://arxiv.org/abs/2205.05982). The paper sorts anything up to 256 keys as a matrix of 16 rows, padded if there are fewer keys. That made 2 keys as slow as 16, about 75 ns. Short inputs now have their own code:

- **Up to 8 keys** are loaded one by one into small registers and go through a network of min and max instructions. The number of keys causes no branch, because lengths tend to vary and a wrong guess costs more than the sort. Five to eight keys leave before the network if they are in order. For fewer keys that check would cost as much as the network. If the compiler knows the length, as in `sort(a, a + 3)`, only the network for that length runs.
- **Up to 16 keys** (32 for 16-bit keys) are loaded in small pieces. If they were just copied into place, one wide load would wait for the copy to reach the cache.
- **Longer inputs** use one vector, or a matrix with 2, 4 or 8 rows. From 9 to 16 vectors, two halves are sorted and merged.
- **Ordered input** is found on the way. The sort stops if the keys are already ascending, and reverses them if they are descending.
- **Nearly ordered input**, such as a sorted array with new keys at its end or a few out of place, doesn't go through quicksort. One pass takes out the keys that break the order, and those are sorted and merged in again ([mend.hpp](../../include/vibes/detail/mend.hpp)). If too many had to go, it stops and quicksort takes over. This is newer than the timings below.
- **Nothing outside the keys is touched**, not even by a masked load or store. Those took up to 215 ns next to a page that was never used.

[short.cpp](short.cpp) times it against `std::sort` for eight key types, with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. Each array gets new keys, so the branch predictor cannot learn them.

[Every case](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-short.csv) is recorded for two rounds. Above 1,000 keys these are `i16`, `i32`, `i64` and `f64` only. Keys of 8 bits go to `std::sort`, so they are neither faster nor slower. A random read in 48 MiB took 95 to 101 ns before and after each run, so they ran on the cores with 32 MB of L3. At least 38 GB of memory were free, nothing was swapped, and 3 to 6 other cores were busy.

Each cell gives the geometric mean speedup over `std::sort`, GCC then Clang:

| Keys | Random | Few distinct | All equal | Ascending | Descending | One pair swapped |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2–4 | 7.01 / 8.15 | 6.07 / 7.01 | 2.14 / 2.27 | 2.15 / 2.28 | 3.33 / 4.03 | 5.83 / 6.58 |
| 5–8 | 8.96 / 9.77 | 7.56 / 8.02 | 2.70 / 2.79 | 2.72 / 2.75 | 4.25 / 4.65 | 2.77 / 2.88 |
| 9–16 | 13.7 / 13.0 | 12.4 / 11.9 | 4.46 / 5.28 | 4.31 / 4.55 | 9.82 / 12.1 | 2.47 / 2.33 |
| 17–64 | 24.6 / 22.4 | 18.2 / 16.9 | 11.0 / 14.2 | 13.5 / 16.9 | 8.22 / 5.99 | 2.98 / 2.69 |
| 65–256 | 32.8 / 30.4 | 17.2 / 16.3 | 30.8 / 37.7 | 39.0 / 43.3 | 20.7 / 8.77 | 3.88 / 3.20 |
| 257–1,000 | 25.7 / 25.0 | 13.8 / 15.3 | 44.3 / 61.8 | 62.2 / 70.0 | 29.0 / 10.2 | 3.23 / 2.95 |
| 2,048–1,048,576 | 21.8 / 21.8 | 18.0 / 25.6 | 68.0 / 76.5 | 104 / 106 | 45.2 / 18.2 | 2.85 / 2.77 |

Nanoseconds per call for 32-bit integers with GCC, for `std::sort`, the version before the latest change, and now. The version from the paper took about 75 ns for up to 16 keys.

| Keys | Random order | Ascending |
| --- | ---: | ---: |
| 2 | 6.3 / 2.1 / 1.9 | 2.4 / 1.5 / 1.3 |
| 3 or 4, mixed | 15.4 / 1.5 / 1.3 | 5.7 / 1.5 / 1.3 |
| 6 | 28.0 / 2.9 / 3.0 | 4.3 / 3.0 / 1.6 |
| 2 to 8, mixed | 26.0 / 5.0 / 4.6 | 8.3 / 4.6 / 3.6 |
| 2 to 16, mixed | 56.5 / 6.7 / 6.6 | 11.8 / 4.1 / 3.1 |
| 2 to 64, mixed | 406 / 14.5 / 14.4 | 50.7 / 3.1 / 2.7 |
| 256 | 4,734 / 100 / 99 | 438 / 9.2 / 8.0 |
| 3, known when compiling | 7.4 / 0.8 / 0.5 | 1.4 / 0.8 / 0.7 |
| 6, known when compiling | 27.2 / 1.5 / 1.8 | 3.9 / 1.9 / 1.6 |

Whole runs of the mesh generator Gmsh, which sorts 3 or 4 integers at a time. They are from before the latest change, so "before" is the version from the paper here. Median seconds of 3 to 11 runs with GCC, all with the same mesh. [9950x3d-gmsh.csv](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-gmsh.csv) also has the fastest and slowest run, but not every single one:

| Model | `std::sort` | Before | Now | Now against `std::sort` |
| --- | ---: | ---: | ---: | ---: |
| lam3d_shell2_indxz | 0.635 | 0.990 | 0.623 | 1.02× |
| eddyblade3d-1 | 0.688 | 0.801 | 0.671 | 1.02× |
| vulp5 | 1.218 | 1.271 | 1.207 | 1.01× |
| CoilAboveACrack | 1.090 | 1.129 | 1.088 | 1.00× |
| PHX | 1.082 | 1.095 | 1.097 | 0.99× |

**It still loses to `std::sort` in some cases**, by at most 3.5 ns. More than 5% slower in both rounds were 35 of 3,632 cases with GCC and 31 with Clang. Before the latest change they were 90 and 82.

- **Two to four ascending keys, written just before the sort and read right after it**, take 5.5 to 10.4 ns instead of 3.2 to 9.0, writing and reading included. So do two descending keys. These are 31 of the cases with GCC and 29 with Clang. Each array waits for the result of the last one here. `std::sort` guesses its branches right and lets the next steps start early, while the network always takes its full time. With a branch, random keys would pay for every wrong guess, and they are the case where the network wins most.
- **Twelve `uint64_t` keys copied into place just before**, with GCC, about 20 instead of 18 ns. They need two vectors, and the order check loads them whole.
- **Two ascending integers, a length known when compiling**, with GCC, by 0.02 ns. Three or four with Clang, for one type each, by up to 0.2 ns.

**The early exit costs something when the order is hard to predict.** This compares with the version before the latest change, on averages over all types, GCC then Clang:

| Speedup over the version before | Random | Ascending | One pair swapped | A mix of orders |
| --- | ---: | ---: | ---: | ---: |
| 2–4 keys | 1.20 / 1.16 | 1.20 / 1.16 | 1.20 / 1.16 | 1.20 / 1.16 |
| 5–8 keys | 1.00 / 1.00 | 2.16 / 2.33 | 0.77 / 0.79 | 0.65 / 0.61 |
| 9–16 keys | 1.08 / 1.10 | 1.10 / 1.14 | 1.09 / 1.14 | 1.07 / 1.21 |
| 2–4 keys, known length | 1.92 / 1.91 | 1.94 / 1.92 | | 1.92 / 1.90 |
| 5–8 keys, known length | 0.87 / 0.83 | 2.13 / 2.51 | | 0.55 / 0.47 |

- **Five to eight keys that are sometimes in order and sometimes not** take 0.4 to 4.3 ns longer than before, for the wrong guess. That is still 1.7 to 3.4 times as fast as `std::sort`.
- **More than 5% slower than before in both rounds** were 213 cases with GCC and 251 with Clang, against 962 and 948 that were as much faster. Most are the ones above. The largest others are 128 keys written one by one with GCC, by up to 15 of 130 ns, and 257 to 512 descending 16- and 32-bit keys with Clang, by up to 7 of 76 ns. The code for those lengths did not change, only its place in the program.

[sort.cpp](sort.cpp) goes up to 16,777,216 keys. [Its recording](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-sort.csv) is from before short inputs had their own code.

## The fallback of `vibes::sort`

With bad enough pivots `vibes::sort` would take quadratic time. So it counts its rounds, and after too many it hands the rest of the range to a fallback that takes O(n log n) steps for every input.

- **The fallback is a second, more careful quicksort.** It starts with the usual sampled pivots. If one leaves more than 7/8 of the keys on one side, the next pivot for them is the median of medians of nine. That one reads all keys, but always leaves at least about 2/9 of them on each side.
- **Ranges of up to 1 MiB go to a heapsort instead** once their pivots were bad. [`vibes::heap_sort`](../../include/vibes/detail/vector_heap.hpp) is a binary heap whose nodes are sorted vectors, so one trip down the heap places 8 to 32 keys instead of one. The idea is that of the parallel heap by Deo and Prasad (1992).
- **Both work in place** and are not stable.

[heap_sort.cpp](heap_sort.cpp) builds inputs against the fixed seed of the pivot sampling, so that nearly the whole range is left when the fallback starts. The keys that are left are random. For the column "worst pivots", random keys go straight to the fallback and every sampled pivot is the first key in the order. The last column is `vibes::sort` on random input, which never needs the fallback. Nanoseconds per key with Clang 21 on Windows:

| Keys | `std::sort` | scalar heap | only `vibes::heap_sort` | now | worst pivots | *random, no fallback* |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,000 × i32 | 20.1 | 24.4 | 2.76 | 2.06 | 2.02 | *0.75* |
| 100,000 × i32 | 37.2 | 58.8 | 5.32 | 3.62 | 3.13 | *1.29* |
| 1,000,000 × i32 | 43.9 | 72.8 | 7.88 | 4.54 | 5.02 | *1.66* |
| 16,777,216 × i32, 96 MB L3 | 53.6 | 103 | 12.7 | 6.25 | 7.62 | *2.01* |
| 16,777,216 × i32, 32 MB L3 | 51.6 | 145 | 25.6 | 10.6 | 7.92 | *2.13* |
| 1,000 × i64 | 18.6 | 31.9 | 5.92 | 4.27 | 3.98 | *1.43* |
| 100,000 × i64 | 36.4 | 65.6 | 10.6 | 7.36 | 6.59 | *2.55* |
| 1,000,000 × i64 | 43.0 | 88.2 | 16.3 | 9.25 | 10.7 | *3.49* |
| 16,777,216 × i64, 96 MB L3 | 50.9 | 142 | 37.5 | 16.2 | 15.3 | *4.39* |
| 16,777,216 × i64, 32 MB L3 | 51.8 | 188 | 61.8 | 23.5 | 16.4 | *4.78* |

The CPU has two groups of cores, one with 96 MB of L3 and one with 32 MB. Windows lets a benchmark choose, WSL does not. Unless the table says otherwise, the rows are from the group with 96 MB. [Every case](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-fallback.csv) is recorded once, also for `float`, `double` and both compilers under WSL, which ran on the 32 MB group. At least 40 GB of memory were free and swap use stayed below 60 MB. Other cores were busy.

- **A heap of the whole range is slow beyond the L3**, which is why it is now split first. Sorting 16,777,216 random i64 keys with the heapsort alone fetched 2.7 cache lines from memory per key, about 22 for each trip down the heap. The fallback fetched 0.05. Those counts are from GCC under WSL.
- **On the inputs built to reach the fallback the whole sort is 1.2 to 3.2× faster** than with the heapsort alone, and 2 to 3.2× faster for 16,777,216 keys. Against the scalar heap it is 5.7 to 35× faster, and against `std::sort` 2.1 to 13×.
- **With the worst pivots it takes 2.3 to 4.5× as long** as `vibes::sort` on the same random keys, and is still 2.9 to 14× faster than `std::sort`.
- **It only matters for hostile input.** In 42,390 sorts of random, few distinct, equal, ascending, descending and 1% swapped keys, 300 to 1,000,000 at a time, the fallback never ran.
- **Ordinary inputs take as long as before**: 0.02% less on average with GCC and 0.4% less with Clang, over 694 cases of [sort.cpp](sort.cpp). About as many cases differed by more than 5% as between two copies of the same program. The compiled code that they run has the same instructions as before. Still, 2 to 4 `int` keys took 0.2 ns more per call in every run with both compilers, 15%, because the loop around the calls starts at another offset in its cache line.
- **On its own the heapsort is not a replacement for `vibes::sort`.** In [two earlier rounds](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-heapsort.csv), from before the change to short inputs, it was never more than 5% faster, and it took 5 to 9 times as long for 16,777,216 random keys.
- **The wide heap** in the recordings holds single keys and searches all children of a node with one vector. It exists only in the benchmark.

## Samplesort and parallel sort

[`vibes::samplesort`](../../include/vibes/detail/samplesort.hpp) and [`vibes::parallel_sort`](../../include/vibes/detail/parallel_sort.hpp) start from IPS4o, the [in-place parallel super scalar samplesort](https://arxiv.org/abs/1705.02257) ([extended version](https://arxiv.org/abs/2009.13569)). The authors' library was not timed. [samplesort.cpp](samplesort.cpp) compares them with `vibes::sort`, `std::sort` and EASTL 3.27.01. [Every case](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sort/9950x3d-samplesort.csv) is recorded, for WSL2 with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. Single-threaded parts ran on CPU 14 and parts disturbed by other work were repeated. The keys start on a cache line with initialised padding behind them.

Two things differ from the papers. Keys walk down the splitter tree one vector at a time, and buckets go to `vibes::sort` at up to 4 MiB instead of an insertion sort at 16 keys. Ranges up to 1 MiB are not split at all.

**On one thread it does not pay off.** Nanoseconds per random key with GCC:

| Keys | `std::sort` | `eastl::sort` | `eastl::radix_sort` | `vibes::sort` | `vibes::samplesort` |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1,048,576 × i32 | 43.5 | 41.4 | 2.27 | 2.00 | 2.39 |
| 16,777,216 × i32 | 51.7 | 49.7 | 8.38 | 2.60 | 3.45 |
| 268,435,456 × i32 | | | | 3.21 | 4.09 |
| 1,048,576 × i64 | 45.6 | 41.5 | 5.38 | 4.15 | 4.48 |
| 16,777,216 × i64 | 53.8 | 49.8 | 22.8 | 5.35 | 6.61 |
| 67,108,864 × i64 | | | | 6.16 | 7.05 |

Of the 72 single-threaded cases above 1 MiB, `samplesort` is more than 5% faster than `vibes::sort` in 2 with GCC and none with Clang, and more than 5% slower in 65 and 68.

- **Finding the bucket is cheap, moving the key is not.** The vectorised tree takes 0.45 ns per 32-bit key for 256 buckets where the scalar loop of the paper takes 3.0, and 1.37 against 3.2 ns for 64-bit keys (GCC). Putting each key into its buffer is still scalar and takes about another 0.5 ns, and the block permutation 0.1 to 0.8 ns. One pass of `vibes::sort` in the level 2 cache takes under 0.1 ns per 32-bit key, so eight of them cost less than one 256-way split.
- **It loses most with few distinct or equal keys**, up to 5.8× on a million equal 32-bit keys, because `vibes::sort` finishes those in one or two passes.
- **Ordered 64-bit keys** sort faster with `eastl::sort`, by up to 1.3× with GCC. `vibes::sort` loses to it there as well.

**With threads it wins.** Speedup over single-threaded `vibes::sort` on random keys, GCC:

| Keys | 1 thread | 2 | 4 | 8 | 16 | 32 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1,048,576 × i32 | 0.8 | 1.4 | 2.1 | 2.1 | 2.1 | 2.1 |
| 16,777,216 × i32 | 0.8 | 1.4 | 2.6 | 4.4 | 5.5 | 5.4 |
| 268,435,456 × i32 | 0.8 | 1.5 | 2.8 | 4.6 | 5.8 | 5.7 |
| 1,048,576 × i64 | 0.9 | 1.6 | 2.5 | 2.8 | 2.8 | 2.8 |
| 16,777,216 × i64 | 0.8 | 1.5 | 2.8 | 4.7 | 6.6 | 5.6 |
| 67,108,864 × i64 | 0.9 | 1.7 | 3.1 | 5.0 | 6.4 | 6.1 |

- **Starting threads costs about 65 µs each** under WSL2. `parallel_sort` therefore uses at most 2√(size in MiB) threads, and the columns beyond that repeat the same setup.
- **16 cores give 5 to 7×.** A second hardware thread per core adds nothing.
- **It needs idle cores.** With 16 other threads spinning, 16,777,216 floats took 0.86 ns per key on 16 threads instead of 0.54. With 32 they took 3.1, more than `vibes::sort` on one thread.
- **A million equal keys** are slower than with `vibes::sort` even on several threads.

To build the benchmark with EASTL, check out [EASTL](https://github.com/electronicarts/EASTL) 3.27.01 and the [EABase](https://github.com/electronicarts/EABase) commit named in its `CMakeLists.txt`. Without them on the include path those rows are left out.

```sh
mkdir -p runs
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -pthread -Iinclude \
    -isystem cache/EASTL-3.27.01/include -isystem cache/EABase/include/Common \
    bench/sort/samplesort.cpp -o runs/samplesort
runs/samplesort single i32   # or threads, orders, classify
```
