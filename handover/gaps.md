# Where gains probably remain

What was never profiled or looked at closely, which containers are bloated, and which promises cause it. **M** is measured, **R** is read from the code, **G** is a guess. Unless it says otherwise, times are from one Zen 5 with GCC 15.2 and Clang 21.1, `-O3`, on Linux.

## Coverage: what was looked at

"Assembly" means that somebody read the hot loop, not every type and size. Nobody has read the ordered hot paths as a whole since the end of December's many changes. Counters means cycles, instructions and wrong branches of at least one case.

| Part | Assembly | Counters | Timing | Where gains probably remain |
| --- | --- | --- | --- | --- |
| `set`, `map` of numbers | Yes, AVX-512, an older state | A few | Grid of 1 to 1M elements | Code size (M). One element: `find` 1.4 against 0.7 ns (M). Memory at 1 and about 100 elements (M) |
| `set`, `map` of strings | Small ones only | 1 to 8 elements | Grid | Strings that share 8 letters: 1.4 to 2.5 times `std` (M, cloud). Large ones never read |
| `set`, `map` with own comparator or smart pointers | No | A few finds | Few | Finds with GCC 56 against 46 ns at 1,000 keys (M). Hot in real projects |
| `multiset`, `multimap` | No | No | Yes | Building 16 to 48 numbers with Clang 10% slower since one change, cause unknown (M). `count(k)` searches twice, fixed on a branch |
| `fastset`, `fastmap` | Yes, older state | Few | Grid | Strings: filling one, and taking out the first key repeatedly, up to 2.5 times `std` (M) |
| `fastwrite*`, `fastbuffer*` | No | No | Yes | Overlap with other types. Candidates to go rather than to tune |
| `unordered_*` of numbers | Yes | SymEngine, hash join | Grid | Memory of tables with 2 to 4 elements (M). With 2 or more integer keys each call first checks whether there is a table: finds 1 ns longer with Clang, filling 5 to 8 keys up to 6% longer (M, PR 98). Assigning a `map<int, string>` with one element 7.4 ns against 6.0 with GCC (M). Walks of 1 to 16 elements were 1.3 to 1.9 times `std` before PR 98, not timed since |
| `unordered_*` of strings | Small ones only | Few | Grid | Large ones: hashing, and pointers of 8 bytes where 4 would do (M in a prototype) |
| `unordered_multi*` | No | No | 1,228 cases | More than 15% slower than `std` in 8 to 10% of them, mostly erase and insert with 8 to 16 elements (M) |
| `fast_unordered_*` | Yes, older state | Few | Grid | Walks: 4 to 5 ns an element against 2.7 of `std`, 10 to 12 with one element (M, integer keys, PR 98). With strings every step copies the key: up to 12 times `std` before PR 98, not timed since |
| `distset`, `distmap`, `tuned_*` | One `find` | No | Yes | One element 1.7 to 5 times `std` (M), probably because its first block has 128 to 304 bytes where a node of `std` has 40 to 48 (M, the link is a guess). `dist::dense` was never looked at. Only useful for keys with a pattern, which 1 of 11 projects had |
| `sort`, `nth_element` | Yes | Few | Many patterns | Numbers: little left. **Everything else goes to `std`,** see [targets](targets.md#1-sorting-records) |
| `stable_sort`, `partial_sort`, `merge`, set operations | Partly | No | Yes | AVX2 has none of it (R) |
| `parallel_sort`, `samplesort` | Loops only | No | Yes | 5 to 7 times on 16 cores. Memory bandwidth and thread start never studied. Not tested on cores of two kinds: equal shares would wait for the slow ones (G) |
| Searches (`lower_bound`, `find`, `mismatch`) | Yes, AVX-512 | Few | Yes | Outside the cache 1.15 to 1.35 times `std` (M). `mismatch` and `equal` of 8-byte numbers there 3 to 10 ns behind, cause unknown (M) |
| Filters, `partition` | Yes, AVX-512 | Few | Yes | 8 to 24 elements up to 2.7 ns behind on inputs that the CPU has seen (M) |
| `numeric`, `rotate`, shifts, `replace`, `reverse` | No | No | Yes | Unknown. Compilers do well on many of them |
| **All AVX2 and SSE4.2 code** | `contains` of 64-bit keys in `set` and `map` (PR 131), [AVX2 bounds in mold](results.md#avx2-bounds-in-mold) | The same | Zen 5 and a Xeon, also Zen 3 for the bounds | On cold arrays with predictable keys, GCC can start loads early in `std` (M). In trees, `find`, bounds and the `fast*` types still look at 8 of 31 places at once with 64-bit keys (R) |
| Switching tool, checker | – | – | – | Large projects take long. Not profiled |

GCC before 14, MSVC, ARM, Intel laptops, programs with many threads and behaviour after hours of random changes (fragmented heaps) have no measurements here. Of `-O2` builds only AVX2 binary searches were timed. The measurements of single slow operations cover container growth and cold binary searches.

## Code size

**This is the clearest bloat.** One file that finds, inserts by `[]`, erases, walks, copies and destroys a map from the key to an `int`, bytes of code and constants (`size`), `-O3 -march=x86-64-v3`. Exact, and AVX-512 differs by a few percent. `std`'s tree has about 1 KB more inside the shared library.

| | `int`, GCC 14 | `int`, Clang 18 | `std::string`, GCC 14 | `std::string`, Clang 18 |
| --- | --: | --: | --: | --: |
| `std::map` | 3,000 | 2,400 | 5,500 | 5,100 |
| `vibes::map` | **36,200** | **28,800** | **49,000** | **41,200** |
| `vibes::fastmap` | 34,300 | 19,000 | **64,000** | 42,200 |
| `std::unordered_map` | 2,500 | 2,800 | 3,900 | 4,500 |
| `vibes::unordered_map` | 14,700 | 13,600 | 23,400 | 19,600 |
| `vibes::fast_unordered_map` | 13,500 | 14,400 | 28,900 | 23,800 |

- **Each key type gets its own copy.** The first-level instruction cache has 32 KB (64 on the fast cores of some newer Intel CPUs). A program with 20 kinds of maps has 700 KB of tree code.
- **Whole programs grew** by 4% (mold), 11% (Ceres), 24% (Binaryen), 44% (BamTools) and 108% (vcflib). Only Binaryen may have got faster, though that alone doesn't prove the size is why.
- **SymEngine's `expand7` is probably slowed by it.** The program runs at 0.97 to 0.98 of `std` over 8 link orders, with 1.2 to 1.6 million misses of the instruction cache against 0.8. Its hot functions have 70 KB against 43. It contains 27 kinds of trees.

**`set` and `map` got smaller after this table.** They share more code between copying, assigning and inserting. The same program with newer compilers:

| | `int`, GCC 15.2 | `int`, Clang 21.1 | `std::string`, GCC 15.2 | `std::string`, Clang 21.1 |
| --- | --: | --: | --: | --: |
| `std::map` | 3,000 | 2,100 | 5,300 | 4,400 |
| `vibes::map` before | 46,500 | 38,100 | 59,400 | 48,400 |
| `vibes::map` now | **31,800** | **27,700** | **45,200** | **42,300** |

The price, on a cloud Xeon (rough): trees of plain numbers take about 1.7 times as long to assign as before and 1.4 times as long to copy, which is still two to nine times as fast as `std`. Assigning a map with one element that has its own copy constructor takes about 1.8 times as long as `std`, 1.6 before.

Where the bytes are now for `vibes::map<int, int>` with GCC (R, `nm -SC --size-sort`): `operator[]` inlined 5.4 KB, appending in order 3.9, `erase` inlined 2.8, `add_child` 2.5, turning a small map into a tree 2.2, `split` 1.9, copying a tree 1.6, copying a small one 1.4, `balance_inner` 1.0, `balance_leaf` 0.6.

What to try:

1. **Share what doesn't depend on the key.** `balance_inner`, `add_child`, `split` and the path handling move cells of 4, 8 or 16 bytes. One copy for each cell size, called through a small table of sizes, would serve all key types. The largest gain in size, and a large change (G).
2. **Move rare steps out of the inlined functions.** `VIBES_RARE` and `VIBES_OUT_OF_LINE` mark them. For `expand7`: `pinned_iterator::after()` in `pinned_core.hpp`, and the search in `anywhere()` for keys with an own comparator. Neither was tried. Time `expand2`, `expand7` and `series` with at least 8 link orders, and count `L1-icache-load-misses`.
3. **`-O2` or `cold` for balancing and bulk copies.** They run once in 15 or more changes.
4. Watch the compilers' limits: several hot functions sit just below the size at which Clang stops inlining (255 of 250 and 585 of 525 in two cases), so a small change can turn them into calls. Compare `nm -S` before and after each change.

Short calls of algorithms are forced inline, with a path for each class of lengths. What that does to a program with hundreds of calls was never measured.

## Memory

Heap bytes for each element, with malloc's own 8 bytes and rounding, random keys inserted one at a time. Exact for glibc 2.39, GCC 14. The object itself: `std::map` 48 bytes, `vibes::map` 40, `fastmap` 48, `distmap` **264** (120 on a branch), `std::unordered_map` 56, ours 72 to 80 and 64.

| Elements | 1 | 4 | 16 | 100 | 1,000 | 100,000 |
| --- | --: | --: | --: | --: | --: | --: |
| `std::map<int, int>` | 48 | 48 | 48 | 48 | 48 | 48 |
| `vibes::map` | **80** | 48 | 46 | **70** | 46 | 35 |
| `vibes::fastmap` | 32 | 16 | 16 | 15 | 17 | 15 |
| `std::unordered_map<int, int>` | 144 | 60 | 47 | 42 | 41 | 46 |
| `vibes::unordered_map` | 96 | **92** | 53 | 33 | 34 | 25 |
| `vibes::fast_unordered_map` | **224** | 60 | 26 | 22 | 17 | 10 |
| `std::map<std::string, int>` | 80 | 84 | 80 | 80 | 80 | 76 |
| `vibes::map` | **160** | 88 | 86 | **109** | 90 | 71 |
| `vibes::fastmap` | 96 | 48 | 45 | 64 | 90 | 78 |

- **A `vibes::unordered_map` with 2 to 4 numbers takes 1.5 to 2.1 times the memory of `std`'s,** because the table comes with the second key. With one number it takes less. `std` rows with 144 bytes include the first array of buckets.
- **`vibes::map` with about 100 elements** takes 1.4 times `std`'s memory: the first real tree has half-empty leaves, and the blocks of elements grow ahead.
- **A compliant `map` can't come near `fastmap`,** because of the two pointers below.
- Large `vibes::set`s take about four times as many page faults for each key as `fastset` while filling (M, cloud). Blocks that grow faster didn't help. Keeping freed memory is a question of the allocator.

## What the promises of the standard cost

| Promise | What it forces on us | Price | Where it could go |
| --- | --- | --- | --- |
| **Pointers and references stay valid** | Elements live outside the tree or table. The leaf keeps an 8-byte pointer to each, and numbers are stored twice, in the leaf and in the element | `set<int>` 35 against 8 bytes an element. Changes 60 against 32 ns at 100,000 elements, 16 against 11 at 100. `unordered_set` 10.7 against 5.8 (M, cloud) | `fast*` types. The checker finds where that is safe. In `unordered_*` 32-bit numbers instead of pointers keep the promise and save 4 bytes and some misses (M in a prototype) |
| **Iterators stay valid** | Each element has an 8-byte link to its leaf, and moving elements between leaves rewrites those links | At most 6% when filling 100,000 or more, nothing measurable below. 8 bytes an element | Not worth a type of its own: it would save memory, not time |
| **`extract` and `merge`** | An element must own its memory once a program uses them. Containers ask a flag that the linker sets | Nothing if unused: 0.99 to 1.01 of the cycles before (M). Used: like `std`, one allocation for each element. Some code size | Done. `-DVIBES_NODE_HANDLES=1` is needed for plugins and outside Linux |
| **Elements, comparators and hashes may throw** | Nodes are allocated before anything moves, so rare paths have extra states | Nothing found in the hot loops (R). Code size, unknown | `noexcept` types could skip it at compile time (G) |
| **Elements may change their own container** in a constructor or destructor | After making an element, the search has to be checked or done again. Skipped for numbers, strings, and pairs and vectors of them (`detail/quiet.hpp`) | 5 to 25% on a program's own plain structs (M, cloud) | **Cheap to win back:** a trivially copyable struct copied from its own type runs no code of the program, so it needs no check. Not done, because constructors from other types do. The checker could prove more |
| **Own allocators,** also with their own pointers | Every allocation goes through `allocator_traits`, memory for nodes and elements apart | Nothing with `std::allocator`. An own one: up to 33% in `set` and 17% in `unordered_set` at 8 elements, at most 5% from 1,000 (M, cloud) | Fine as it is |
| **Order of `unordered_*`** is free, but buckets are part of the interface | `bucket_count`, `begin(n)` and the load factor are imitated | Little: only calls that nobody makes in a hot loop (R) | – |
| **Order of `set` and `map`** | Leaves stay sorted at all times | 10 to 25% of changes from 3,000 elements on. Lookups need it | `lazyset` sorts when somebody walks |
| **`size()` in constant time, and an answer for each `insert`** | No change can wait outside the tree | 17 to 22% of changes from 100,000 on (M, cloud) | `fastbuffer*` |
| **Small tables shared between plugins and libraries** | Empty tables and flags must have one address in the whole program, or never be compared by address | Not measured, probably nothing | – |
| **Any pattern of keys** | Tables scatter neighbours over memory | The dearest of all: 32 against 11 ns for numbering the edges of a mesh of 1M triangles (M, cloud) | `growset` keeps neighbours close, `distset` computes places |

In the algorithms: the exact element on ties (`min_element`, `minmax_element`), order of kept elements, NaN and zeros of both signs add a few instructions. `find_if` may not call a lambda on elements after the match, so it isn't vectorised for lambdas. `accumulate` of floating point can't be reordered, `reduce` can.

## Losses that nobody has explained

- One key: `find` in a `set` with Clang and AVX2 has down to 0.12 of `std`'s speed. In 104 of 816 cases ours is behind `std`, all with 49 keys or fewer.
- `map::emplace` of a key that is there, in maps of up to 8 elements: 1.2 to 3.8 times `std` (cloud).
- GEOS's coverage union: 1.33 times the wrong branches of `std` in one function, `extractSegments`, which walks hash tables.
- `bedtools jaccard` with the compiler's PGO: 0.97 to 0.99.
- vcflib with AVX2: 0.98. Ceres with the `fast*` types and AVX2: 0.98.
- Erasing one of 7 keys with GCC: 6% slower since one change, because the short loop guesses its length wrong.
- Growing and shrinking `unordered_*` of `double` and strings with GCC: 5 to 15% slower than in an earlier version.
