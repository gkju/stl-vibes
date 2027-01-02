# Priority queue benchmarks

`vibes::priority_queue` against `std::priority_queue`. The [wiki page](../../wiki/sequences.md#stdpriority_queue) explains the design. [xeon.csv](xeon.csv) has every time.

**These are first numbers from a cloud machine**, an Intel Xeon at 2.1 GHz with AVX-512 and 2 MB of level 2 cache, that other users may share. They are not confirmed on a Ryzen yet, so don't compare them with the other tables in this repository. GCC 14.2 and Clang 18.1, both with libstdc++, `-O3 -march=native`, one pinned core. Hardware counters were not available.

## Whole algorithms

[programs.cpp](programs.cpp) has the same code for both libraries, and each run has to return the same result. Medians of 3 to 9 runs in turns. Above 1 is faster than `std::priority_queue`, and each cell is GCC / Clang.

**Dijkstra's algorithm.** The priority queues push a vertex again when it gets closer and skip the outdated entry later. The sets move the vertex instead. The queues hold pairs of a distance and a vertex. "By distance" orders them by the distance alone, with `vibes::by`.

| Random vertices or grid, and type of the distance | `std` ms | `vibes::priority_queue` | `vibes`, by distance | Fastest without `vibes` | `std::set` | `vibes::set` | `vibes::fastset` |
| --- | --: | --: | --: | --: | --: | --: | --: |
| 1k random vertices int | 16.3 / 15.9 | **4.55× / 4.59×** | **4.54× / 4.44×** | 1.25× / 1.32× | 0.51× / 0.51× | 0.63× / 0.59× | 0.65× / 0.66× |
| 100k random vertices int | 35.2 / 35.3 | **2.83× / 3.10×** | **3.01× / 3.21×** | 1.26× / 1.33× | 0.40× / 0.42× | 0.55× / 0.59× | 0.60× / 0.70× |
| 100k random vertices long | 43.1 / 41.5 | **2.18× / 2.43×** | **2.66× / 2.84×** | 1.30× / 1.29× | 0.44× / 0.42× | 0.61× / 0.62× | 0.68× / 0.69× |
| 100k random vertices double | 45.2 / 46.8 | **2.07× / 2.46×** | **2.49× / 3.03×** | 1.25× / 1.37× | 0.45× / 0.44× | 0.62× / 0.63× | 0.64× / 0.72× |
| 90k grid int | 23.9 / 23.3 | **2.71× / 2.84×** | **2.75× / 2.77×** | 1.16× / 1.19× | 0.58× / 0.60× | 0.68× / 0.61× | 0.67× / 0.69× |
| 1M random vertices int | 680.8 / 698.8 | **2.61× / 2.86×** | **2.67× / 2.81×** | 1.27× / 1.47× | 0.27× / 0.26× | 0.52× / 0.48× | 0.48× / 0.69× |
| 1M random vertices long | 808.8 / 839.3 | **2.06× / 2.42×** | **2.49× / 2.77×** | 1.24× / 1.33× | 0.29× / 0.24× | 0.61× / 0.63× | 0.68× / 0.72× |
| 1M grid int | 175.0 / 164.5 | **2.62× / 2.61×** | **2.69× / 2.71×** | 1.19× / 1.25× | 0.60× / 0.62× | 0.68× / 0.66× | 0.67× / 0.72× |

"Fastest without `vibes`" is the best of five ways to write it: `std::priority_queue` with pairs, with a comparison of the distances alone, or with distance and vertex packed into one number, and the last two also with a simple heap of four children per node. `vibes` with plain pairs is 2.1 times as fast as that on average, and 1.7 to 3.6 times on single graphs.

A set is the slower way to write it with any library, so `std::priority_queue` is the baseline to compare with.

| Other programs | `std` ms | `vibes` | First version |
| --- | --: | --: | --: |
| A* 600x600 grid | 47.6 / 51.3 | 2.70× / 2.91× | 2.70× / 2.86× |
| Events 100 sources pair | 53.6 / 65.6 | 2.44× / 3.38× | 2.14× / 3.19× |
| Events 10k sources pair | 109.8 / 118.0 | 2.64× / 3.22× | 2.59× / 3.09× |
| Events 1M sources pair | 246.5 / 286.4 | 2.85× / 3.60× | 2.89× / 3.47× |
| Events 100 sources own type, `vibes::by` its time | 51.7 / 51.1 | 3.40× / 3.40× | |
| Events 10k sources own type, `vibes::by` its time | 104.5 / 95.6 | 3.92× / 3.56× | |
| Events 1M sources own type, `vibes::by` its time | 231.1 / 229.4 | 3.71× / 3.77× | |
| Top 10 of 2M int | 1.3 / 1.4 | 1.04× / 0.69× | 0.93× / 1.14× |
| Top 1000 of 2M int | 2.0 / 2.0 | 1.25× / 0.91× | 1.31× / 1.16× |
| Top 100k of 2M float | 49.2 / 48.1 | 5.28× / 4.71× | 5.20× / 4.70× |
| Top 100 of 2M rising int | 70.4 / 61.2 | 8.48× / 7.71× | 12.21× / 9.01× |
| Huffman 256 symbols | 16.4 / 20.8 | 1.00× / 1.39× | 0.92× / 1.37× |
| Huffman 500k symbols | 158.9 / 163.6 | 3.59× / 3.96× | 3.49× / 3.97× |
| Merge 8 lists | 20.4 / 24.9 | 2.23× / 3.13× | 2.08× / 2.50× |
| Merge 1000 lists | 76.6 / 78.5 | 3.29× / 3.44× | 3.34× / 3.41× |
| Running median of 500k | 27.8 / 25.6 | 3.82× / 3.51× | 3.18× / 2.98× |
| 100k queues of about 4 int | 25.7 / 25.5 | 1.35× / 1.46× | 1.54× / 1.58× |
| Short-lived queues of 3 int | 13.1 / 11.1 | 2.65× / 2.47× | 1.67× / 1.48× |
| Short-lived queues of 30 int | 17.7 / 15.4 | 4.15× / 3.65× | 4.05× / 3.93× |
| Push 2M random int and pop 10 | 28.3 / 25.4 | 2.27× / 2.02× | 2.97× / 1.95× |
| Push 2M rising int and pop 10 | 46.6 / 29.4 | 2.25× / 1.52× | 1.70× / 1.13× |
| Push 2M falling int and pop 10 | 3.1 / 3.0 | 0.67× / 0.65× | 1.38× / 0.68× |
| Push 2M falling int and pop all | 149.9 / 128.3 | 7.16× / 6.30× | 8.51× / 6.50× |
| Build from 2M int | 20.8 / 19.7 | 4.60× / 4.34× | 4.57× / 4.58× |

"First version" is the same benchmark before small queues were improved. An "own type" is a struct with its own `operator<`. Such a queue is `std::priority_queue` itself and gains nothing, so its differences show how much the timings vary. It gains as soon as `vibes::by` names the member that decides.

## Single calls

[operations.cpp](operations.cpp) times nanoseconds per call, `std` → `vibes`, with GCC and the smallest element first. The columns are the number of elements. None is a power of two, because a `std::vector` that has doubled is exactly full there, which flatters `std` for pushes. "Random" and "rising" push all elements and then pop all. "Rising" pushes them in the order in which they leave. "Hold" pops one element and pushes a later one, and counts both as one call.

| Element | Pattern | 4 | 20 | 80 | 1,500 | 20,000 | 300,000 | 5,000,000 |
| --- | --- | --: | --: | --: | --: | --: | --: | --: |
| int | random push | 19.6 → 7.2 | 15.9 → 7.8 | 14.8 → 8.1 | 14.4 → 5.8 | 14.0 → 5.3 | 17.9 → 8.7 | 18.6 → 9.6 |
| int | random pop | 4.2 → 1.9 | 13.6 → 2.0 | 28.3 → 2.2 | 55.0 → 3.1 | 72.3 → 4.5 | 100.0 → 6.5 | 158.4 → 10.7 |
| int | rising push | 13.9 → 7.1 | 6.5 → 5.8 | 3.1 → 3.3 | 2.0 → 1.8 | 1.8 → 1.8 | 5.1 → 4.9 | 5.8 → 6.0 |
| int | rising pop | 2.4 → 2.0 | 3.6 → 2.5 | 5.3 → 1.8 | 31.4 → 2.9 | 48.0 → 4.3 | 52.9 → 6.4 | 60.5 → 8.8 |
| int | hold | 11.4 → 3.9 | 25.2 → 9.0 | 37.5 → 6.2 | 62.1 → 7.3 | 85.7 → 9.4 | 114.5 → 11.6 | 167.4 → 18.9 |
| pair of double and int | random push | 18.5 → 13.3 | 18.4 → 14.9 | 18.5 → 17.2 | 17.7 → 16.2 | 19.0 → 17.2 | 30.5 → 31.9 | 32.0 → 33.5 |
| pair of double and int | random pop | 5.1 → 1.9 | 19.0 → 2.5 | 35.8 → 5.2 | 67.0 → 13.8 | 97.5 → 21.4 | 140.2 → 32.1 | 266.9 → 60.3 |
| pair of double and int | rising push | 12.3 → 13.8 | 6.8 → 7.5 | 5.1 → 5.4 | 4.6 → 4.2 | 4.4 → 4.4 | 18.1 → 17.9 | 17.6 → 19.4 |
| pair of double and int | rising pop | 2.9 → 2.0 | 7.0 → 5.5 | 10.7 → 5.6 | 47.2 → 12.4 | 70.2 → 20.6 | 82.6 → 29.0 | 102.6 → 42.4 |
| pair of double and int | hold | 18.4 → 13.8 | 34.9 → 20.9 | 51.0 → 20.1 | 81.7 → 32.1 | 113.0 → 41.3 | 181.1 → 55.0 | 315.5 → 91.6 |

The CSV also has `double`, pairs of `int`, Clang, and Boost's heap with four children per node.

**Small queues, before and after.** Nanoseconds for a push and a pop together, `std` | first version → now:

| Pattern and compiler | 1 | 2 | 3 | 7 | 18 | 33 | 80 |
| --- | --: | --: | --: | --: | --: | --: | --: |
| int, push in leaving order, then pop, GCC | 17.7 \| 31.7 → 35.4 | 18.7 \| 14.3 → 12.6 | 19.0 \| 12.7 → 9.5 | 14.7 \| 10.8 → 7.5 | 10.6 \| 9.0 → 8.3 | 8.9 \| 8.9 → 5.9 | 8.3 \| 7.5 → 4.8 |
| int, push in leaving order, then pop, Clang | 17.7 \| 31.5 → 33.4 | 16.8 \| 14.2 → 12.1 | 18.4 \| 12.7 → 9.4 | 12.0 \| 10.8 → 7.6 | 10.2 \| 8.8 → 8.1 | 10.2 \| 8.8 → 6.2 | 9.1 \| 7.7 → 5.2 |
| int, pop, then push a later one, GCC | 2.2 \| 3.7 → 2.7 | 2.3 \| 8.5 → 3.8 | 6.4 \| 9.3 → 3.8 | 12.1 \| 8.5 → 6.4 | 18.6 \| 8.4 → 9.0 | 21.2 \| 8.6 → 8.9 | 25.2 \| 7.7 → 8.1 |
| int, pop, then push a later one, Clang | 3.1 \| 3.3 → 2.8 | 3.9 \| 8.3 → 3.5 | 8.4 \| 8.3 → 3.5 | 15.6 \| 8.3 → 5.6 | 22.5 \| 8.5 → 9.3 | 33.5 \| 8.8 → 10.0 | 39.6 \| 7.4 → 8.5 |
| int, pop, then push a random one, GCC | 0.6 \| 3.3 → 1.8 | 1.8 \| 7.7 → 2.9 | 2.4 \| 8.3 → 3.7 | 4.2 \| 7.7 → 6.1 | 6.6 \| 7.7 → 4.2 | 8.7 \| 8.0 → 4.2 | 9.2 \| 6.2 → 4.2 |
| int, pop, then push a random one, Clang | 3.0 \| 3.2 → 2.7 | 3.8 \| 7.7 → 2.9 | 4.4 \| 7.7 → 3.4 | 5.4 \| 7.7 → 5.4 | 7.2 \| 8.0 → 4.2 | 10.2 \| 8.2 → 4.6 | 9.6 \| 5.9 → 4.1 |
| pair of double and int, push in leaving order, then pop, GCC | 18.6 \| 37.8 → 38.6 | 17.8 \| 17.3 → 14.2 | 19.4 \| 15.7 → 13.6 | 14.3 \| 13.5 → 13.8 | 13.6 \| 13.6 → 13.0 | 13.9 \| 18.7 → 12.8 | 15.9 \| 10.2 → 10.1 |
| pair of double and int, push in leaving order, then pop, Clang | 15.0 \| 36.7 → 40.1 | 15.3 \| 16.9 → 12.5 | 16.5 \| 15.2 → 10.7 | 15.2 \| 11.1 → 11.5 | 16.0 \| 13.1 → 10.8 | 18.2 \| 17.3 → 9.7 | 22.2 \| 9.9 → 9.3 |
| pair of double and int, pop, then push a later one, GCC | 5.6 \| 10.2 → 10.7 | 5.6 \| 18.1 → 13.0 | 12.2 \| 18.1 → 12.9 | 19.6 \| 15.9 → 16.0 | 27.4 \| 20.6 → 16.1 | 34.3 \| 21.6 → 21.3 | 39.9 \| 20.7 → 20.1 |
| pair of double and int, pop, then push a later one, Clang | 7.5 \| 12.2 → 12.1 | 7.5 \| 20.9 → 13.6 | 13.1 \| 20.9 → 13.9 | 23.8 \| 16.7 → 16.1 | 32.4 \| 21.5 → 18.1 | 40.2 \| 22.9 → 22.3 | 45.9 \| 23.6 → 23.0 |
| pair of double and int, pop, then push a random one, GCC | 1.9 \| 6.5 → 4.4 | 4.5 \| 12.6 → 7.6 | 6.2 \| 12.7 → 9.3 | 10.7 \| 10.1 → 14.7 | 16.8 \| 14.7 → 10.3 | 22.2 \| 11.6 → 10.7 | 24.0 \| 12.1 → 10.3 |
| pair of double and int, pop, then push a random one, Clang | 1.8 \| 4.7 → 4.3 | 5.1 \| 12.3 → 5.8 | 8.1 \| 12.1 → 7.0 | 15.6 \| 8.8 → 11.7 | 23.0 \| 13.0 → 6.6 | 31.4 \| 11.4 → 7.3 | 34.1 \| 12.1 → 7.7 |

## Which choices matter

[variants.cpp](variants.cpp) runs 36 short workloads with the library and with variants that differ from it in one choice. It takes about two minutes and picks nothing by itself:

```sh
g++ -std=c++20 -O3 -march=native -Iinclude bench/queue/variants.cpp -o variants
taskset -c 2 ./variants
```

Time as a multiple of the library's, GCC / Clang, geometric mean. Above 1 is slower than the library.

| Variant | Column | Time |
| --- | --- | --: |
| `std::priority_queue` | `std` | 2.31 / 2.59 |
| Plain loops instead of vector instructions | `plain` | 2.03 / 2.07 |
| AVX2 instead of AVX-512 | `AVX2` | 1.43 / 1.14 |
| Exchange elements over 64 bits by minimum and maximum, not by masks | `minimum` | 1.02 / 1.05 |
| Nodes of one register instead of two | `1 reg` | 1.07 / 1.05 |
| Nodes of four registers | `4 regs` | 1.02 / 1.02 |
| Vector code also for fronts below 8 elements | `few 1` | 1.11 / 1.13 |
| Vector code from 4 elements | `few 4` | 1.01 / 1.03 |
| Fill the root at once instead of waiting for the next node | `!gap` | 1.00 / 1.01 |
| Small fronts are changed in a call | `!inline` | 1.00 / 1.00 |
| No shortcut for elements that come first | `!prepend` | 0.99 / 1.00 |
| Small blocks aligned to a cache line too | `aligned` | 0.99 / 1.00 |
| No prefetching | `no pref` | 1.00 / 1.00 |
| Prefetching in heaps of every size | `all pref` | 1.00 / 0.99 |
| Prefetching one more level ahead | `far pref` | 1.00 / 1.00 |
| The same again, which shows how much timings vary | `few 8` | 0.99 / 0.99 |

This table is from before the library took over the exchange by minimum and maximum, so `minimum` is the library itself today. On a Ryzen 9 9950X3D that change took the Dijkstra programs from 2.30 to 2.54 times the speed of `std` with GCC 15.2, and from 2.40 to 2.59 with Clang 21. No other value of `struct tuning` was more than 1.4% better there.

The benchmark now compares nodes of one, two and four registers. The default is two on AVX-512 and four on AVX2. On Zen 3 with AVX2, the geometric mean time with two registers was 0.943 of the default on GCC 15.2 and 1.010 on Clang 21.1.8. Of 36 workloads, two registers lost to `std` in 5 on GCC and 3 on Clang, and took over 5% longer than the default in 6 and 5 respectively. Repeating the default as `4 regs` gave 1.021 and 0.997. Each time is the best of 11 rounds with `-O3 -march=x86-64-v3` and the zero-key fix from #144.

The choices that differ by 2% or less here may well turn out differently on another processor. Run it there before changing `struct tuning` in [run_heap.hpp](../../include/vibes/detail/run_heap.hpp).

### Without AVX-512

Processors without AVX-512 get AVX2 code with nodes of four registers. The same program built with `-march=x86-64-v3`, GCC 14.2 / Clang 18.1, one run on a cloud machine that other users share. Time of `std::priority_queue` as a multiple of the library's, so above 1 the library is faster:

| Workload | Time of `std` |
| --- | --: |
| Dijkstra, seven graphs and element types | 1.12 to 1.93 / 1.50 to 2.42 |
| Discrete events | 1.05 to 1.31 / 1.48 to 1.66 |
| Merge 8 lists | 1.66 / 1.97 |
| Running median | 3.30 / 3.17 |
| Huffman, 256 symbols | 0.55 / 0.76 |
| Huffman, 100,000 symbols | 1.26 / 1.53 |
| 2 million falling pushes, 10 pops | 0.96 / 0.56 |
| Pop and push, one 4-byte number | 0.52 / 0.50 |
| Pop and push, 2 and 3 pairs | 0.67 and 0.85 / 1.47 and 1.72 |
| All workloads, geometric mean | 1.52 / 1.92 |

The same code timed twice differed by up to 5% on average and by 30% in one row with GCC, so only the large differences count.

## Where it is slower

- **Queues of 1 element:** 1.8 to 2.7 times the time of `std` for a push into a new queue and its pop. Popping and pushing in turns takes 2 to 12 ns instead of 0.6 to 8.
- **Popping and pushing in turns with 2 or 3 elements:** up to 2.3 times as long with 2 elements and 1.5 times with 3 (1.8 in a second benchmark), which is at most 8 ns. With random new elements and GCC it stays up to 1.5 times as long until 7 elements, by at most 4 ns.
- **Pushing elements in the order in which they leave:** up to 1.45 times as long, by at most 4 ns, because `std` only compares with one parent there. Pushing pairs of `double` and `int` in the opposite order takes up to 1.34 times as long with GCC, in queues of 7 to 24. The pops that follow are faster. Push and pop together are faster than `std` from 2 elements on, except for pairs of `double` and `int` with GCC at 10 to 14 elements, 1.2 to 1.4 times.
- **Pushing 2 million falling elements to pop only 10:** 0.67× and 0.65×. `std` compares once per push there, and ours counts the waiting elements in memory, so each push waits for the counter of the one before, 1 to 1.5 ns. The first version was faster with GCC (1.38×) only because GCC kept a local queue in registers. Filled through a reference, it was no faster than the present one.
- **Rising pushes of single numbers with Clang** wait for the same counter: in another benchmark, which fills the queues of an array, up to 2.3 times as long from 700 elements on, by at most 1.5 ns.
- **Pushing large elements with `vibes::by`:** each one also gets a place of its own. Elements of 64 bytes take up to 1.3 times as long to push into queues of 200,000, and large ones, including a `std::string`, 1.3 to 2.2 times into a new queue for only one. Push and pop together are faster than `std` from 3 elements on.
- **Top 10 of a stream:** almost no element gets into that queue, so the time is that of one comparison per element. With Clang it takes 1.3 to 2.0 ms for either queue, depending on the build.
- **Memory:** the queue object takes 40 to 64 bytes instead of 32, and its first allocation is 64 bytes (128 for elements of more than 64 bits), where `std` starts with one element. Later both double, but ours does it at other sizes, so it can hold up to twice as much memory as `std`, or half as much. With `vibes::by`, each large element needs 8 to 16 bytes more.
