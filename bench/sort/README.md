# Sorting benchmarks

`vibes::sort` is a vectorised quicksort, `vibes::samplesort` splits into up to 256 buckets at once, and `vibes::parallel_sort` does that on several threads. All timings are from a Ryzen 9 9950X3D under WSL2, with GCC 15.2.0 and Clang 21.1.8.

**The timings predate a fix in `vibes::sort`.** Equal keys took about 40 times as long if the array ended right before an unmapped page. In a short check the fix changed the time for random keys by between 5% less and 9% more.

## vqsort against std::sort

[`vibes::sort`](../../include/vibes/detail/sort.hpp) is a first version of vqsort, written from [the paper](https://arxiv.org/abs/2205.05982) and not tuned further. [sort.cpp](sort.cpp) times it against `std::sort` for five key types, 2 to 16,777,216 keys and six input orders. [Every case](9950x3d-sort.csv) is recorded for two rounds on WSL2 CPU 12 with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. Copying the input back between runs is not timed.

Each cell gives the geometric mean speedup over `std::sort`, GCC then Clang. A case counts as faster or slower when both rounds differ by more than 5%.

| Keys | Random | Few distinct | All equal | Ascending | Descending | 1% swapped |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2–16 | 0.32 / 0.36 | 0.31 / 0.35 | 0.03 / 0.05 | 0.03 / 0.05 | 0.13 / 0.15 | 0.03 / 0.05 |
| 24–64 | 5.20 / 5.39 | 4.73 / 4.91 | 0.31 / 0.32 | 0.43 / 0.42 | 0.38 / 0.48 | 0.45 / 0.45 |
| 96–256 | 16.7 / 16.9 | 10.9 / 11.4 | 1.71 / 1.82 | 1.51 / 1.57 | 1.24 / 1.43 | 1.76 / 1.84 |
| 257–1,024 | 15.0 / 15.3 | 7.95 / 8.54 | 7.24 / 10.2 | 1.53 / 1.57 | 1.17 / 1.33 | 1.71 / 1.75 |
| 4,096 and up | 17.1 / 18.1 | 20.5 / 28.9 | 16.6 / 31.4 | 2.17 / 2.26 | 1.60 / 1.75 | 2.43 / 2.56 |

Of 694 cases, 374 are faster and 290 slower with GCC, and 387 and 285 with Clang.

- **Short inputs lose badly.** Two 32-bit keys take about 75 ns instead of 3–5. The base case always runs the full 16-row network through a buffer, so its cost is nearly the same for any 2 to 16 keys. Random input breaks even at about 16 keys, already ordered input at about 96.
- **Ordered input gains little.** `std::sort` predicts its branches well there, and this version does not look for existing order. Descending 64-bit integers are slower than `std::sort` at several sizes with GCC, down to 0.60× at 384 keys and still 0.88–0.90× at 1,048,576.
- **64-bit keys gain about half as much** as 16- and 32-bit keys. On random input of 4,096 keys and up they reach about 10–13×, against 20–28×.
- **Crossing 256 keys costs a partition.** At 257 random 32-bit keys the time per key doubles from 0.57 to 1.22 ns with GCC. For 64-bit keys the same step comes after 128.

## Samplesort and parallel sort

[`vibes::samplesort`](../../include/vibes/detail/samplesort.hpp) and [`vibes::parallel_sort`](../../include/vibes/detail/parallel_sort.hpp) follow IPS4o, the [in-place parallel super scalar samplesort](https://arxiv.org/abs/1705.02257) ([extended version](https://arxiv.org/abs/2009.13569)). Both are written from the papers. The authors' library was not timed. [samplesort.cpp](samplesort.cpp) compares them with `vibes::sort` (vqsort), `std::sort` and EASTL 3.27.01. [Every case](9950x3d-samplesort.csv) is recorded, for WSL2 with `-std=c++20 -O3 -march=native -mprefer-vector-width=512`. Single-threaded parts ran on CPU 14 and parts disturbed by other work were repeated. The keys start on a cache line with initialised padding behind them.

Two things differ from the papers. Keys walk down the splitter tree one vector at a time, and buckets go to vqsort at up to 4 MiB instead of an insertion sort at 16 keys. Ranges up to 1 MiB are not split at all.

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

- **Finding the bucket is cheap, moving the key is not.** The vectorised tree takes 0.45 ns per 32-bit key for 256 buckets where the scalar loop of the paper takes 3.0, and 1.37 against 3.2 ns for 64-bit keys (GCC). Putting each key into its buffer is still scalar and takes about another 0.5 ns, and the block permutation 0.1 to 0.8 ns. One pass of vqsort in the level 2 cache takes under 0.1 ns per 32-bit key, so eight of them cost less than one 256-way split.
- **It loses most with few distinct or equal keys**, up to 5.8× on a million equal 32-bit keys, because vqsort finishes those in one or two passes.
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
