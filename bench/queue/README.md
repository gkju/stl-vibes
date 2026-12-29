# Priority queue benchmarks

`vibes::priority_queue` against `std::priority_queue`. The [wiki page](../../wiki/sequences.md#stdpriority_queue) explains the design. [xeon.csv](xeon.csv) has every time.

**These are first numbers from a cloud machine**, an Intel Xeon at 2.1 GHz with AVX-512 and 2 MB of level 2 cache, that other users may share. They are not confirmed on a Ryzen yet, so don't compare them with the other tables in this repository. GCC 14.2 and Clang 18.1, both with libstdc++, `-O3 -march=native`, one pinned core. Hardware counters were not available.

## Whole algorithms

[programs.cpp](programs.cpp) has the same code for both libraries, and each run has to return the same result. Medians of 3 to 9 runs in turns. Above 1 is faster than `std::priority_queue`, and each cell is GCC / Clang.

**Dijkstra's algorithm.** The priority queues push a vertex again when it gets closer and skip the outdated entry later. The sets move the vertex instead.

| Graph and type of the distance | `std` ms | `vibes::priority_queue` | `std::set` | `vibes::set` | `vibes::fastset` |
| --- | --: | --: | --: | --: | --: |
| 1k random vertices int | 16.0 / 15.4 | **4.36× / 3.58×** | 0.51× / 0.51× | 0.64× / 0.55× | 0.65× / 0.64× |
| 100k random vertices int | 35.2 / 34.7 | **3.15× / 3.24×** | 0.43× / 0.40× | 0.59× / 0.58× | 0.64× / 0.68× |
| 100k random vertices long | 41.2 / 44.2 | **2.25× / 2.56×** | 0.47× / 0.49× | 0.64× / 0.69× | 0.68× / 0.76× |
| 100k random vertices double | 40.4 / 45.8 | **2.13× / 2.73×** | 0.45× / 0.50× | 0.60× / 0.70× | 0.63× / 0.75× |
| 90k grid int | 24.0 / 23.5 | **2.69× / 2.72×** | 0.60× / 0.62× | 0.73× / 0.63× | 0.70× / 0.68× |
| 1M random vertices int | 631.8 / 642.6 | **2.54× / 2.64×** | 0.27× / 0.25× | 0.58× / 0.56× | 0.65× / 0.70× |
| 1M random vertices long | 739.9 / 800.7 | **2.15× / 2.52×** | 0.31× / 0.29× | 0.61× / 0.66× | 0.66× / 0.74× |
| 1M grid int | 172.1 / 170.7 | **2.54× / 2.55×** | 0.60× / 0.65× | 0.68× / 0.67× | 0.68× / 0.74× |

A set is the slower way to write it with any library, so `std::priority_queue` is the baseline to compare with.

| Other programs | `std` ms | `vibes` |
| --- | --: | --: |
| A* 600x600 grid | 48.3 / 52.0 | 2.70× / 2.86× |
| Events 100 sources pair | 54.2 / 65.7 | 2.14× / 3.19× |
| Events 10k sources pair | 115.8 / 116.4 | 2.59× / 3.09× |
| Events 1M sources pair | 255.9 / 271.4 | 2.89× / 3.47× |
| Events 100 sources own type | 50.2 / 51.0 | 0.98× / 0.98× |
| Events 10k sources own type | 103.5 / 102.2 | 0.99× / 1.04× |
| Events 1M sources own type | 240.9 / 235.7 | 1.00× / 1.02× |
| Top 10 of 2M int | 1.2 / 1.8 | 0.93× / 1.14× |
| Top 1000 of 2M int | 2.0 / 1.9 | 1.31× / 1.16× |
| Top 100k of 2M float | 48.7 / 47.0 | 5.20× / 4.70× |
| Top 100 of 2M rising int | 70.6 / 63.8 | 12.21× / 9.01× |
| Huffman 256 symbols | 16.1 / 20.5 | 0.92× / 1.37× |
| Huffman 500k symbols | 159.9 / 161.1 | 3.49× / 3.97× |
| Merge 8 lists | 20.6 / 24.4 | 2.08× / 2.50× |
| Merge 1000 lists | 79.0 / 82.2 | 3.34× / 3.41× |
| Running median of 500k | 27.8 / 26.7 | 3.18× / 2.98× |
| 100k queues of about 4 int | 25.7 / 25.6 | 1.54× / 1.58× |
| Short-lived queues of 3 int | 13.1 / 11.9 | 1.67× / 1.48× |
| Short-lived queues of 30 int | 18.1 / 16.6 | 4.05× / 3.93× |
| Push 2M random int and pop 10 | 29.7 / 25.6 | 2.97× / 1.95× |
| Push 2M rising int and pop 10 | 45.2 / 30.2 | 1.70× / 1.13× |
| Push 2M falling int and pop 10 | 3.4 / 3.4 | 1.38× / 0.68× |
| Push 2M falling int and pop all | 148.6 / 133.9 | 8.51× / 6.50× |
| Build from 2M int | 20.8 / 20.1 | 4.57× / 4.58× |

An "own type" is a struct with its own `operator<`. Such a queue is `std::priority_queue` itself, so its differences show how much the timings vary.

## Single calls

[operations.cpp](operations.cpp) times nanoseconds per call, `std` → `vibes`, with GCC and the smallest element first. The columns are the number of elements. None is a power of two, because a `std::vector` that has doubled is exactly full there, which flatters `std` for pushes. "Random" and "rising" push all elements and then pop all. "Rising" pushes them in the order in which they leave. "Hold" pops one element and pushes a later one, and counts both as one call.

| Element | Pattern | 4 | 20 | 80 | 1,500 | 20,000 | 300,000 | 5,000,000 |
| --- | --- | --: | --: | --: | --: | --: | --: | --: |
| int | random push | 18.6 → 11.3 | 21.4 → 11.4 | 16.1 → 8.3 | 14.2 → 5.4 | 14.6 → 5.9 | 22.3 → 11.1 | 22.1 → 12.7 |
| int | random pop | 4.0 → 2.0 | 18.7 → 2.3 | 30.6 → 2.4 | 54.5 → 3.0 | 75.2 → 5.1 | 125.2 → 8.8 | 182.5 → 14.7 |
| int | rising push | 15.6 → 11.4 | 9.5 → 11.0 | 3.5 → 6.6 | 2.0 → 2.3 | 3.0 → 2.0 | 7.3 → 6.2 | 8.5 → 7.7 |
| int | rising pop | 2.7 → 2.1 | 6.1 → 2.2 | 5.7 → 1.9 | 32.0 → 2.8 | 58.8 → 3.7 | 71.4 → 7.8 | 73.9 → 10.7 |
| int | hold | 12.8 → 10.2 | 30.3 → 11.9 | 37.4 → 5.5 | 63.3 → 8.0 | 88.9 → 11.7 | 145.4 → 15.7 | 203.9 → 25.1 |
| pair of double and int | random push | 19.9 → 16.5 | 19.4 → 12.8 | 18.8 → 15.6 | 18.0 → 15.9 | 18.1 → 17.4 | 37.8 → 32.3 | 35.8 → 36.8 |
| pair of double and int | random pop | 5.4 → 2.0 | 20.0 → 1.9 | 38.0 → 5.4 | 67.1 → 13.4 | 96.9 → 22.1 | 148.0 → 33.2 | 272.9 → 59.1 |
| pair of double and int | rising push | 13.9 → 16.3 | 6.9 → 12.6 | 5.2 → 7.9 | 4.8 → 4.6 | 4.6 → 4.6 | 17.8 → 17.8 | 20.1 → 22.8 |
| pair of double and int | rising pop | 3.2 → 1.9 | 6.8 → 2.0 | 11.6 → 3.2 | 44.6 → 13.1 | 71.5 → 18.9 | 83.4 → 28.7 | 104.3 → 40.2 |
| pair of double and int | hold | 17.6 → 19.7 | 35.1 → 21.3 | 49.3 → 21.6 | 83.7 → 36.4 | 118.6 → 44.4 | 177.2 → 57.1 | 332.8 → 92.5 |

The CSV also has `double`, pairs of `int`, Clang, and Boost's heap with four children per node.

## Where it is slower

- **Pushing elements in the order in which they leave**, in small and medium queues: up to 2.05 times the time of `std` in the table above, in a queue of 80 `int` with Clang (3.0 → 6.2 ns). `std` only compares with one parent there. From 1,500 elements GCC takes at most 1.13 times as long and Clang 1.5 times. The pops that follow are faster. A second run with more sizes found worse ones: 2.6 times for pushes of pairs of `double` and `int` into a queue of 30, and for push and pop together 1.4 to 1.5 times just after such a queue passes 32 elements, when it allocates its first nodes. For `int`, push and pop together take at most 1.21 times as long from 2 elements on.
- **Popping and pushing in a queue of 1 to 4 elements.** `std` needs only 0.6 to 6 ns with 1 to 3 elements. Ours needs 3 to 18 ns, so up to 5 times as long, and up to 7 times when a single number is replaced by a random one. With random new elements ours stays slower up to about 20 elements, by at most 5 ns from 6 elements on. With 4 elements of 64 bits or more, Boost's heap is faster than both.
- **Pushing 2 million falling elements to pop only 10** with Clang: 0.68×. With GCC it is 1.38×.
- **Huffman codes of 256 symbols** with GCC: 0.92×. With Clang it is faster.
- **Top 10 of a stream** with GCC: 0.93×. Almost no element gets into that queue.
- **Memory:** the queue object takes 40 to 64 bytes instead of 32, and its first allocation is 64 bytes (128 for elements of more than 64 bits), where `std` starts with one element. Later both double, but ours does it at other sizes, so it can hold up to twice as much memory as `std`, or half as much.
