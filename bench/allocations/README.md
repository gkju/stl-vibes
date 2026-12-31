# Heap allocations of small sets and maps

Most sets and maps in programs are tiny, and there an allocation takes longer than the search. [count.cpp](count.cpp) counts the allocations and the bytes they leave behind. The counts are exact and the same on every run. They depend on the library, glibc's rounding and, for `unordered_*`, a little on the vector instructions. Nothing here is a time.

```sh
g++ -std=c++20 -O2 -march=x86-64-v3 -Iinclude bench/allocations/count.cpp -o count && ./count > count.csv
```

31 December 2026, `main` at a36b443, GCC 14.2, glibc 2.39, `x86-64-v3`. Each cell is **allocations / bytes**, for one container, with malloc's 8 bytes a block. The object itself comes on top.

**Filled one element at a time**

| Type | Object | 1 | 2 | 4 | 8 | 16 | 32 |
| --- | --: | --: | --: | --: | --: | --: | --: |
| `std::set<int>` | 48 | 1 / 48 | 2 / 96 | 4 / 192 | 8 / 384 | 16 / 768 | 32 / 1536 |
| `vibes::set<int>` | 40 | 1 / 80 | 1 / 80 | 2 / 192 | 3 / 384 | 4 / 736 | 5 / 1408 |
| `vibes::fastset<int>` | 48 | 1 / 32 | 1 / 32 | 1 / 32 | 2 / 64 | 3 / 128 | 8 / 752 |
| `std::map<int, int>` | 48 | 1 / 48 | 2 / 96 | 4 / 192 | 8 / 384 | 16 / 768 | 32 / 1536 |
| `vibes::map<int, int>` | 40 | 1 / 80 | 1 / 80 | 2 / 192 | 3 / 384 | 4 / 736 | 5 / 1408 |
| `vibes::fastmap<int, int>` | 48 | 1 / 32 | 1 / 32 | 2 / 64 | 3 / 128 | 4 / 256 | 8 / 1008 |
| `std::map<string, int>` | 48 | 1 / 80 | 2 / 160 | 4 / 320 | 8 / 640 | 16 / 1280 | 32 / 2560 |
| `vibes::map<string, int>` | 40 | 1 / 160 | 1 / 160 | 2 / 352 | 3 / 704 | 4 / 1376 | 5 / 2688 |
| `vibes::fastmap<string, int>` | 48 | 1 / 96 | 1 / 96 | 2 / 192 | 3 / 368 | 4 / 720 | 9 / 3568 |
| `std::unordered_set<int>` | 56 | 2 / 144 | 3 / 176 | 5 / 240 | 9 / 368 | 18 / 752 | 35 / 1504 |
| `vibes::unordered_set<int>` | 72 | 1 / 80 | 2 / 352 | 2 / 352 | 3 / 448 | 5 / 752 | 7 / 1296 |
| `vibes::fast_unordered_set<int>` | 64 | 1 / 208 | 1 / 208 | 1 / 208 | 1 / 208 | 2 / 272 | 3 / 400 |
| `std::unordered_map<int, int>` | 56 | 2 / 144 | 3 / 176 | 5 / 240 | 9 / 368 | 18 / 752 | 35 / 1504 |
| `vibes::unordered_map<int, int>` | 72 | 1 / 96 | 2 / 368 | 2 / 368 | 3 / 496 | 5 / 848 | 7 / 1488 |
| `vibes::fast_unordered_map<int, int>` | 64 | 1 / 224 | 1 / 224 | 2 / 240 | 3 / 272 | 4 / 400 | 5 / 656 |
| `std::unordered_map<string, int>` | 56 | 2 / 176 | 3 / 240 | 5 / 368 | 9 / 624 | 18 / 1264 | 35 / 2528 |
| `vibes::unordered_map<string, int>` | 80 | 1 / 256 | 1 / 256 | 1 / 256 | 3 / 928 | 5 / 1696 | 7 / 3184 |
| `vibes::fast_unordered_map<string, int>` | 64 | 1 / 368 | 1 / 368 | 1 / 368 | 3 / 768 | 4 / 1328 | 5 / 2576 |

- **`set` and `map`:** one allocation for the first two elements, then one for 2, 4, 8 and 16 more. Bytes: 1.7 times `std` with one element, 0.8 with two, level with four and eight.
- **`unordered_*` of numbers: two allocations and 1.5 to 2.1 times the bytes of `std` with 2 to 4 elements.** One key needs no table. The second key brings one of 272 bytes.
- **`fast_unordered_*`:** one allocation, but of 208 to 368 bytes, even for one element.
- **`fastset`, `fastmap`:** small up to 16 elements. Between 16 and 32 the flat block becomes a tree, which takes five allocations and 3 to 6 times the bytes.

**Copied with the copy constructor**

| Type | 1 | 2 | 4 | 8 | 16 | 32 |
| --- | --: | --: | --: | --: | --: | --: |
| `std::map<int, int>` | 1 / 48 | 2 / 96 | 4 / 192 | 8 / 384 | 16 / 768 | 32 / 1536 |
| `vibes::map<int, int>` | 1 / 64 | 1 / 80 | 1 / 144 | 1 / 256 | 1 / 480 | 1 / 928 |
| `vibes::fastmap<int, int>` | 1 / 32 | 1 / 32 | 1 / 48 | 1 / 80 | 1 / 144 | 3 / 1008 |
| `std::unordered_map<int, int>` | 2 / 144 | 3 / 176 | 5 / 240 | 9 / 368 | 17 / 752 | 33 / 1504 |
| `vibes::unordered_map<int, int>` | 1 / 96 | 2 / 368 | 2 / 368 | 2 / 400 | 2 / 656 | 2 / 1168 |
| `vibes::fast_unordered_map<int, int>` | 1 / 224 | 1 / 224 | 1 / 240 | 1 / 272 | 1 / 400 | 1 / 656 |

Ours take one allocation for any small size, or two for `unordered_*` with a table. `std` takes one for each element and one for the buckets.

**Assigned over a container of the same size** (`b = a`)

- None for `std`, `set`, `map`, and for `fastset` and `fastmap` up to 16.
- **One every time for `fast_unordered_*`, also with one element.**
- **One for `unordered_*` from 8 elements on,** and three or four for `fastset` and `fastmap` with 32. All of these could keep what they have, as `set` and `map` do since PR 120.

**One element erased and another one added:** none for any of ours, one for `std`.

## What can go, and what can't

- **The compliant types can't keep elements in the object.** The standard keeps references to elements valid when a container is moved or swapped, so an element needs a place of its own on the heap. What can move into the object, or go, is everything else: the table, links and counters.
- **The `fast*` types may keep elements in the object,** because they don't promise that. `smallmap` on the branch `relaxed-containers` does: 72 bytes, no allocation up to 2 elements, and one of 224 bytes with the third. The price is a check in each call, and a larger object.
- **A program that puts containers into a `vector` or another container** pays for a larger object each time that moves. Count both.

What to try, in this order. None of it was tried unless it says so:

1. **`unordered_*` of integers without a table up to 4 or 8 keys.** One key works that way since PR 98 (`unordered.hpp`). Compare all keys of the first block at once instead of looking for a place in a table. Saves one allocation and 272 bytes. Every call checks for the table already, so larger tables shouldn't get slower. PR 98 cost up to 1 ns in finds with Clang, so look at the assembly.
2. **Assignments that keep the block** in `fast_unordered_*`, `unordered_*` from 8 elements on, and `fastset` from 17 on.
3. **A first table for 4 elements** in `fast_unordered_*`.
4. **One element inside `fastset`, `fastmap` and `fast_unordered_*`.** They have 48 and 64 bytes, and most of it is unused while they are small. Then compare with `smallmap`, and keep one of the two designs.
5. **The first blocks of `set` and `map`:** 1 element takes 80 bytes, a copy of it 64. A first block for exactly one element would win there and lose an allocation at two.
6. **Constructors from a range or a list** know the number of elements. Count whether they take one allocation, as copies do.

**Where it shows in real programs:** SymEngine's `series` puts one element into a new `unordered_map` 500,000 times. LFortran and CasADi build small constant maps, vcflib clears and fills a map of 16 strings for every record ([targets](../../handover/targets.md#2-small-ordered-maps)).

**Traps when timing this:** glibc keeps freed blocks and cleans up late, so give each version a process of its own ([traps](../../handover/results.md#traps-that-gave-us-wrong-results)). Time sizes that mix, not only one: a branch for exactly one key looked good alone and fell to 0.33 of `std`'s speed when sizes 1 and 2 took turns.
