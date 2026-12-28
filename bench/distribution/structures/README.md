# Other structures that use what a program does

The [analysis](../analysis/README.md) shows that layouts for a known key distribution rarely pay off in real programs. The recordings show other patterns. This page tests structures for those, and published ones that learn the distribution by themselves.

**In short:** If a program never uses the order of its keys, the hash table is the best general choice. It handles the recorded calls of GEOS, Gmsh, bedtools and one map of Ninja 1.4× to 2.7× as fast as our trees. No other structure here, ours or published, beats the types we already have by 10% in a recording of a real program, so none was added to the library. `tools/profile` now times the hash tables too and names one when the recording never uses the order.

## Recorded programs

ns a call, the median of seven rounds of three replays each. The best of each column is bold, and so is the best that keeps the order.

| | bedtools | GEOS | Gmsh | Ninja, running edges | Ninja, wanted edges | SymEngine |
|---|--:|--:|--:|--:|--:|--:|
| `std::set`, `map` | 7.8 | 31.7 | 22.9 | 32.1 | 37.9 | 8.8 |
| `vibes::set`, `map` | 5.3 | 12.3 | 6.5 | 15.5 | 12.3 | 6.4 |
| `fastset`, `fastmap` | 7.4 | 12.6 | 6.9 | 16.8 | 14.2 | 5.6 |
| `uniform<>` | 9.4 | 16.5 | 13.7 | **9.6** | **7.9** | 2.9 |
| `quantiles<>` | 7.3 | 24.6 | 10.1 | 21.0 | 20.8 | 5.0 |
| `dense<>` | 3.8 | 19.3 | 13.9 | 27.5 | 16.6 | **2.8** |
| `pieces<>` | 5.4 | 22.8 | 14.2 | 21.8 | 22.6 | 3.2 |
| Remembered leaf | 5.2 | 20.8 | 15.9 | 12.6 | 15.4 | 8.7 |
| Recent keys | 4.5 | **11.9** | **6.1** | 17.0 | 11.9 | 7.8 |
| Filter | **2.8** | 14.3 | 8.3 | 16.8 | 13.1 | 6.3 |
| `std::unordered_set`, `map` | 3.6 | 16.5 | 11.3 | 18.3 | 14.3 | (2.4) |
| `fast_unordered_set`, `map` | **2.2** | **8.9** | **4.2** | **5.7** | **5.4** | (4.9) |
| ALEX | 10.6 | wrong | wrong | wrong | 47.1 | no |
| LIPP | 1,791.3 | too slow | too slow | no | no | no |
| PGM-index, dynamic | 30.1 | 20.5 | 11.5 | 54.3 | 46.5 | no |
| ART | 7.2 | 25.2 | 25.5 | 26.8 | 18.7 | no |
| CRoaring | no | 28.4 | 29.2 | no | no | no |

"No" means that the structure can't take the input: SymEngine walks over its set and most of the published structures have no usable iterator, Ninja erases keys and LIPP can't, and CRoaring has only sets of whole numbers, so no maps. "Too slow" means more than 15 seconds. ALEX gave wrong answers in GEOS, Gmsh and Ninja's running edges, because it turns 64-bit addresses into doubles.

- **Hash table.** The clear winner for GEOS, Gmsh and Ninja's running edges, which never use the order. Ninja walks over its wanted edges, so there it would have to be checked first. SymEngine needs the order, so its times are only for comparison. In bedtools it is as good as the order-keeping types get, except for `dense<>` with fixed numbers, which takes 1.3 ns. The gain in whole programs is small, because these containers take at most a few percent of the time.
- **Filter.** 1.9× as fast as the tree in bedtools, where 79% of the lookups find nothing. The hash table and `dense<>` with fixed numbers are faster still. Without missing keys it only costs time.
- **Recent keys.** Up to 1.2× as fast as the tree in bedtools, and about the same as the tree elsewhere.
- **Remembered leaf.** Helps only with Ninja's running edges, 1.2×, and `uniform<>` does more there. Comparing with the last place first is a branch that is often mispredicted. For SymEngine, which almost always asks for a neighbour, our trees are already fast.
- **Published structures.** Slower than our faster tree in every recording. LIPP reserves about 2.6 GB for each set, so programs with many small sets can't use it at all.

Ninja's other sets are empty in the recording, so they show nothing.

## Made-up keys

65,536 keys, then a million lookups. "Hot" is the share of the lookups that want the same 1% of the keys, "missing" the share that want keys which aren't there.

| | uniform | uniform, 70% hot | uniform, 90% hot | uniform, 80% missing | bell, 70% hot | bell, 80% missing | clustered, 70% hot | clustered, 80% missing | dense, 80% missing |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|
| `std::set`, `map` | 94.0 | 69.4 | 62.3 | 95.9 | 69.7 | 96.9 | 66.1 | 87.7 | 83.2 |
| `vibes::set`, `map` | 8.3 | 7.8 | 7.8 | 11.1 | 7.8 | 11.1 | 7.5 | 10.9 | 10.5 |
| `fastset`, `fastmap` | 7.4 | 7.3 | 7.2 | 11.0 | 7.2 | 11.1 | 7.1 | 11.1 | 10.7 |
| `uniform<>` | **2.5** | **2.4** | **2.3** | **4.4** | 6.5 | 11.5 | 8.4 | 12.3 | 4.2 |
| `quantiles<>` | 4.5 | 4.4 | 4.3 | 7.3 | 4.9 | 8.1 | 8.6 | 12.4 | 6.9 |
| `dense<>` | 9.7 | 9.4 | 9.5 | 13.2 | 9.7 | 13.5 | 8.9 | 12.5 | **2.4** |
| `pieces<>` | 3.0 | 2.9 | 2.8 | 5.2 | **4.2** | **6.8** | **6.9** | 8.8 | 4.8 |
| Remembered leaf | 21.0 | 20.2 | 19.8 | 15.7 | 20.2 | 15.8 | 19.3 | 15.2 | 14.5 |
| Recent keys | 9.5 | 8.8 | 8.6 | 11.5 | 8.7 | 11.8 | 8.4 | 11.2 | 11.1 |
| Filter | 9.2 | 8.7 | 8.6 | 8.4 | 8.8 | 8.7 | 8.2 | **7.1** | 5.3 |
| `std::unordered_set`, `map` | 10.6 | 10.2 | 9.8 | 15.7 | 10.4 | 15.8 | 8.1 | 14.2 | 11.1 |
| `fast_unordered_set`, `map` | 3.0 | 2.8 | 2.6 | **4.3** | **2.8** | **4.3** | **2.7** | **4.5** | 4.2 |
| ALEX | 13.4 | 13.6 | 13.6 | 15.4 | 24.9 | 26.9 | 41.1 | 43.8 | 15.1 |
| LIPP | 672.5 | 693.2 | 679.3 | 670.4 | 687.3 | 675.4 | 668.4 | 695.2 | 675.4 |
| PGM-index, dynamic | 44.4 | 41.9 | 41.6 | 42.8 | 42.1 | 42.9 | 34.1 | 35.9 | 33.8 |
| ART | 19.1 | 17.2 | 16.6 | 21.7 | 17.4 | 22.6 | 19.7 | 19.6 | 11.7 |
| CRoaring | 70.9 | 68.2 | 68.0 | 78.1 | 55.5 | 57.8 | 26.9 | 27.2 | 5.2 |

- Nothing here gains from hot keys as such. Most structures get slightly faster, because the hot keys stay in the caches. The table of recent keys costs more than it saves.
- The filter makes lookups of mostly missing keys 1.3× to 2× as fast as the tree. For clustered keys it is the fastest structure that keeps the order, 1.2× the next one. No recorded program has such keys, so it stays out of the library for now.
- CRoaring is the only published structure that beats the tree, 2× for dense keys. `dense<>` is twice as fast as that.
- Remembering the last place makes random lookups 1.4× to 2.7× as slow.

## A queue for shortest paths

In Dijkstra's algorithm the smallest key only grows, and all keys lie in a window no wider than the longest edge. `window.hpp` has a ring with one slot for each distance and a bitmap to find the next one, after Dial's algorithm. It keeps what the [classic program](../../classic/dijkstra.cpp) needs: it can erase any pair. A radix heap can't, so it was left out. The time in ms, median of 11 runs:

| Vertices | std | `vibes::set` | `fastset` | `uniform<>` | Window | Binary heap |
|--:|--:|--:|--:|--:|--:|--:|
| 1,000, 200 graphs | 49.5 | 42.2 | 42.0 | 22.8 | **20.3** | 30.6 |
| 10,000, 20 graphs | 70.2 | 58.4 | 55.9 | **27.4** | 29.9 | 39.8 |
| 100,000, 2 graphs | 120.0 | 84.9 | 79.9 | 61.6 | 63.9 | **59.7** |

The window is 2.4× as fast as `std::set` for small graphs, but `uniform<>` comes close and wins with 10,000 vertices, without being made for this. With 100,000 a plain binary heap is as good as anything. So the window isn't worth a type of its own.

# The plan

The list, the inputs and the rules were fixed before anything on this page was timed.

## What the recordings show

| Pattern | Where |
|---|---|
| The next key is the same or a neighbour of the last one | SymEngine 99.8% of the calls, Ninja's running edges 96%, GEOS and Gmsh 23% and 6% |
| 1% of the keys get most of the lookups | bedtools 70%, Ninja's wanted edges 41% |
| Most lookups find nothing | bedtools 79% |
| The order is never used | bedtools, GEOS, Gmsh, Ninja's running edges |
| Whole numbers close together | bedtools, SymEngine |
| The smallest key only grows | Dijkstra, among the classic programs |

## Candidates

| Structure | Idea | From |
|---|---|---|
| Remembered leaf | Try the leaf of the last call before searching from the root | Ours, a well-known trick, as with hints in `std::set` |
| Recent keys | A small table in front of the tree with the places of keys that were just used | Ours |
| Filter | A small bitmap of hashes in front of the tree that rules out most missing keys | Ours, as in a Bloom filter |
| Hash table | No order at all | `vibes::fast_unordered_map`, and `std::unordered_map` |
| [ALEX](https://github.com/microsoft/ALEX) | Learned index with gaps for new keys | MIT licence |
| [LIPP](https://github.com/Jiacheng-WU/lipp) | Learned index in which each key is exactly where the model says | MIT licence |
| [PGM-index](https://github.com/gvinciguerra/PGM-index), dynamic | Learned lines in levels of growing size | Apache 2.0 |
| [ART](https://github.com/unodb-dev/unodb) | Radix tree with nodes of four sizes | Apache 2.0 |
| [CRoaring](https://github.com/RoaringBitmap/CRoaring) | Bitmaps and short arrays, for 32-bit and 64-bit sets | Apache 2.0 or MIT |
| Radix heap | A queue whose smallest key never shrinks. Replaced by the window above, since it can't erase | Ours, after Ahuja, Mehlhorn, Orlin and Tarjan |

Left out: RadixSpline cannot insert. Perfect hashing needs a fixed set of keys, which no recorded program has. No code of others goes into the repository.

## Inputs

1. The six recorded containers of the five programs, on the inputs that are timed.
2. The recordings of the classic programs with one number as the key, or a pair where the structure can take one.
3. Made-up keys, 65,536 of them: uniform, a bell curve, dense and clustered, and lookups where 1% of the keys get none, half, 70% or 90% of the calls.

## Rules

1. The recorded calls are replayed on every structure that can take them. All have to give the same answers.
2. Each result is the median of at least seven rounds in random order.
3. A structure of ours that beats the best present type by 10% in a real program's recording is then tried in the whole program.
4. A structure of ours that wins nowhere is described here and not added to the library.
5. Every result stays, and structures that cannot take an input are listed.

Point 2 of the inputs was cut down to the queue for shortest paths. The other classic programs weren't replayed.

## How it was measured

Ryzen 9 9950X3D under WSL, GCC 15.2, `-O3 -march=native`, one process on one core at a time, with a lock against other benchmarks. Other work ran on other cores. CRoaring was added in seven rounds of its own, next to `vibes::set` as a check. The recordings aren't in the repository. [programs](../programs.md) lists the inputs that they were made with.

```
sh fetch.sh published
g++ -std=c++20 -O3 -march=native -DNDEBUG -fopenmp -I../../../include -isystem published -isystem published/croaring/include -isystem published/croaring/cpp \
    replay.cpp published/unodb/{art_internal,test_heap,qsbr,qsbr_ptr}.cpp $(find published/croaring/src -name '*.c') -o replay
python3 run.py ./replay 7 made.csv
python3 run.py ./replay 7 recorded.csv bedtools=bedtools.trace:0
```
