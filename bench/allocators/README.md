# Benchmark for allocators

`lives.cpp` times whole lives of containers, from the first element to the destructor. `run.py` runs every container, allocator and size in its own process, in turns, and prints medians. `memory.cpp` measures what the memory system itself rewards.

```sh
g++ -std=c++20 -O3 -march=native -Iinclude bench/allocators/lives.cpp -o lives
python3 bench/allocators/run.py ./lives large --allocators malloc,huge,huge-off,glibc+huge
python3 bench/allocators/run.py ./lives many --allocators malloc,pool --with mimalloc=/usr/lib/x86_64-linux-gnu/libmimalloc.so.2
g++ -std=c++20 -O2 -march=native bench/allocators/memory.cpp -o memory && ./memory pairs
```

| Name | Allocator |
|---|---|
| `malloc` | `std::allocator` with glibc |
| `pool`, `huge` | `vibes::pool_allocator` and `vibes::huge_allocator` |
| `huge-off` | The same, but Linux gives no huge pages, as on a system where they are turned off |
| `glibc+huge` | `malloc` with `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`, for the whole program |
| `mimalloc`, `jemalloc`, `tcmalloc`, `snmalloc` | Loaded in place of `malloc`, also for the whole program |

## First results

**These are from a cloud machine**, a virtual Xeon at 2.1 GHz with GCC 14.2 and glibc 2.39, huge pages set to `madvise`. Medians of three runs, two at a time. Neighbours on such a machine make single numbers uncertain by some 10%, so read them as a direction. Keys and values are 64-bit integers.

**One container with 4 million elements**, how many times as fast as `malloc`:

| Container | Allocator | Fill | Find | Find in a chain | Erase and insert | Page faults |
|---|---|--:|--:|--:|--:|--:|
| `map` | `huge` | 1.23× | 1.12× | 1.14× | 1.30× | 8× fewer |
| | `glibc+huge` | 1.39× | 1.24× | 1.16× | 1.35× | 45× fewer |
| `fastmap` | `huge` | 1.35× | 1.15× | 1.11× | 1.24× | 22× fewer |
| | `glibc+huge` | 1.35× | 1.05× | 1.15× | 1.20× | 13× fewer |
| `distmap` | `huge` | 1.16× | 1.04× | 1.12× | 1.10× | 55× fewer |
| | `glibc+huge` | 1.27× | 1.05× | 1.11× | 1.08× | 23× fewer |
| `unordered_map` | `huge` | 1.02× | 1.07× | 1.06× | 1.01× | 5× fewer |
| | `glibc+huge` | 1.18× | 1.12× | 1.11× | 1.08× | 20× fewer |
| `fast_unordered_map` | either | no change | | | | the same |

- **The setting of glibc is at least as good.** `huge_allocator` is for libraries, and for programs whose start you don't control.
- **`fast_unordered_map` gains nothing**, because it consists of blocks of 1 MB.
- **Without huge pages** `huge` was as fast as `malloc`, give or take 10%. Destroying a `map` took 2.2 instead of 0.4 ns an element.
- All of them need the same memory, within 5%. mimalloc needed 1.6 times as much for `fastmap`.

**Many small containers**, 2 million elements in all, filled in turns. How many times as fast as `malloc`, and the memory they need (below 1× is less than `malloc`):

| Container | Elements | Fill, pool / mimalloc | Destroy, pool / mimalloc | Memory, pool / mimalloc |
|---|--:|--:|--:|--:|
| `map` | 2 | 1.32× / 1.39× | 1.35× / 1.24× | 0.88× / 0.86× |
| | 8 | **0.93×** / 1.03× | 3.70× / 3.32× | 0.95× / 0.94× |
| | 32 | **0.84×** / 0.92× | 1.25× / 1.20× | 1.07× / 1.05× |
| `fastmap` | 2 | 1.18× / 1.17× | 1.17× / 1.17× | 0.67× / 0.67× |
| | 8 | 1.43× / 1.34× | 1.09× / 1.01× | **1.55×** / 0.89× |
| | 32 | 1.10× / 1.11× | 2.38× / 2.52× | **1.60×** / 1.11× |
| `unordered_map` | 2 | 1.09× / 1.17× | 1.40× / 1.27× | 0.91× / 0.91× |
| | 8 | 1.03× / 1.23× | 2.46× / 2.61× | 0.94× / 0.72× |
| | 32 | 1.03× / 1.04× | 1.34× / 1.82× | **1.38×** / 0.97× |
| `fast_unordered_map` | 2 | 1.15× / 1.16× | 1.31× / 1.33× | 0.94× / 0.94× |
| | 8 | **0.94×** / 1.08× | 2.01× / 1.85× | **2.17×** / 0.97× |
| | 32 | **0.82×** / 1.10× | 1.04× / 2.06× | **2.31×** / 1.10× |

- **The pool is not better than mimalloc.** It is for programs that can't change their `malloc`. Its weak spot is containers that all grow in step: blocks of the sizes they have outgrown stay in the pool, and nothing can use them.
- **With mixed sizes that weakness is gone.** Replacing random containers of 1 to 16 elements is 1.05 to 1.18 times as fast as with `malloc`, with 1 to 7% less memory.
- **One small container at a time** is 1.2 to 1.3 times as fast with 2 elements, and about the same with 32.
- **If one thread fills containers and another destroys them**, the pool is 2.4 to 6.4 times as fast as glibc. All the other allocators are about as good.

pogo++ picks an allocator only if the replay of the recorded calls was at least 10% faster with at most a quarter more memory. Most rows in bold would not be picked.

## What the memory system rewards

On the same machine, `memory.cpp` says:

- **Reads that don't wait for each other** overlap. With 4 KB pages a random read in 1 GB takes 172 ns alone and 14 ns with 16 at once, and then it stops improving. With 2 MB pages it goes from 124 ns to 6 ns with 64 at once. Pages of 1 GB, which need special rights, were no better.
- **Lines that are exactly 64 KB, 512 KB or 1 MB apart** take 350 to 370 cycles to read together, and others 280. They are probably on the same bank of the memory chips. 64 bytes more, and the difference is gone.
- **Blocks that start at the same offset in a 4 KB page** compete for the same places in the first cache. The first lines of 64 of them take 1.0 ns each to read, and 0.7 ns if every block starts 64 bytes further than the last.

## Compared with fast-containers

[fast-containers](https://github.com/kressler/fast-containers) has a B+ tree that comes with its own pools of huge pages. We used its default node sizes, vector search and pool, built with C++23, on the same machine. Nanoseconds, medians of three runs, 10 million elements:

| | Fill | Find | Find in a chain | Erase and insert |
|---|--:|--:|--:|--:|
| Their tree, `malloc` | 392 | 357 | 573 | 963 |
| Their tree, their pool | 318 | 290 | **452** | 772 |
| `map`, `huge` | 314 | 248 | 767 | 847 |
| `fastmap`, `huge` | **267** | **236** | 569 | **679** |

- **We are slower when each lookup waits for the last**, by 1.26× with `fastmap` and 1.7× with `map`. With 1 million elements it is 1.33× and 2.1×. Their nodes hold 64 keys and ours 32, so they probably need fewer steps. We have not checked that yet.
- Their pool takes 256 MB as soon as a tree is made, so it isn't meant for small ones, and it can't be shared by threads.
