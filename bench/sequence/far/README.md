# Binary searches outside the cache

On a Ryzen 9950X3D, `lower_bound` in 40,000 arrays of 1,000 numbers that aren't in the cache takes 164 ns against 142 with `std` (4 bytes) and 208 against 163 (8 bytes), `equal_range` 197 against 160 and 249 against 184. The likely cause is that our search has no branches, so each load waits for the one before, while `std` guesses and loads ahead. This is reasoning, not a counter's answer.

The change on this branch compares with three places at once while the range is long. Medians of 5 runs of a prototype on a shared Ice Lake Xeon with 260 MB of L3, `lower_bound`, 8-byte random keys, GCC / Clang, in ns:

| Elements | `std` | before | next middles prefetched | three places |
| --- | --- | --- | --- | --- |
| 200 | 169 / 159 | 148 / 143 | 145 / 141 | 137 / 143 |
| 1,000 | 286 / 266 | 233 / 224 | 230 / 221 | 218 / 224 |
| 4,000 | 379 / 377 | 352 / 356 | 324 / 326 | 309 / 313 |
| 20,000 | 536 / 609 | 727 / 666 | 439 / 443 | 555 / 490 |

**That machine doesn't show the Ryzen's loss at 200 and 1,000 elements**, so the table ranks ideas and proves no cure. The final code was never timed outside the cache.

Dropped: seven places at once, and prefetching two steps ahead (slower in the cache). Branches while the range is long (2 to 3 times slower on random keys in the cache).

```sh
g++ -std=c++20 -O3 -march=native -falign-loops=64 -I include bench/sequence/far/misses.cpp -o misses
for r in 1 2 3 4 5; do taskset -c 2 ./misses new 17,64,200,1000,4000,20000 u32,u64 lower_bound,equal_range L1,L2,random,inorder,repeat > new.$r; done
python3 bench/sequence/far/table.py old.* new.*    # "old" is the same program built with the headers of main, run in turns
```

Keep the change if 1,000 elements at least match `std` and nothing in the cache gets slower.
