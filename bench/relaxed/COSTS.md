# What each guarantee costs

Measured to decide which promises are worth giving up. **Times are from a shared cloud Xeon with GCC 14, often one round, without counters.** They say where to look. Differences under about 15% mean nothing, and rows of a few nanoseconds have moved by 1.4 times with nothing but the place of a loop. Repeat them before relying on one.

| Guarantee | Cost |
| --- | --- |
| Any pattern of keys | **The dearest.** Tables scatter neighbouring keys. Keeping them close takes numbering the edges of a mesh of 1M triangles from 32 to 11 ns, marking its vertices from 6.0 to 3.3 |
| Addresses that stay valid | `set` against `fastset`: changes 60 against 32 ns at 100,000 elements, 16 against 11 at 100. `unordered_set` against the fast one: 10.7 against 5.8 at 100,000 |
| Order | `fastset` against `fast_unordered_set`: lookups 7.0 against 1.5 ns at 3,000 elements, changes 32 against 5.8 at 100,000 |
| Growing without long pauses | About 30% of the time to fill a table with 1M elements, nothing up to 3,000. Longest single insertion up to 4M elements: `std` 301 ms, `growset` 27, `fast_unordered_set` 0.9 |
| Order inside a leaf at all times | 10 to 25% of the time of changes from 3,000 elements on. Without it, lookups in the cache take 35 to 60% longer |
| Knowing whether a change did anything, and an exact `size()` at once | 17 to 22% of the time of changes from 100,000 elements on. Below that, waiting loses |
| Elements that change their own container | On plain structs of a program's own mostly 5 to 25% in `map` and `unordered_map`, nothing on numbers and strings |
| Erasing | 0 to 15% in a prototype of the hash table |
| Allocator support | Nothing with `std::allocator`. With one of your own at 8 elements 33% in `set` and 17% in `unordered_set`, at most 5% from 1,000 on |
| Iterators, relaxed types | Free, except in hash tables with long strings, where every iterator copies its key and `find` takes 2 to 3 times as long |
| Iterators, compliant `set` | At most 6%, when filling 100,000 elements or more |
| Exception safety | Nothing found in the loops. Read, not timed |

`lazyset` against `fastset`:

| Elements | Gain per change | Loss per lookup | Loss per element in the first walk after changes |
| --- | --: | --: | --: |
| 3,000 | 1 ns | 3.4 ns | 2.6 ns |
| 100,000 | 3 to 4 ns | 5 ns | 2.1 ns |
| 1,000,000 | about 20 ns | 5 ns | 0.3 ns |

## Where the new types lose

- `growset` against `std::unordered_set`: walking 8 elements, 1.0 against 0.5 ns each.
- `growmap` against `fast_unordered_map`: very small maps, up to 1.7 times. Against `ankerl::unordered_dense`: keys of three floats up to twice as long, small matrices up to 1.7 times.
- `lazyset` against `std::set`: lookups at 100 elements 1.35 times, lookups that wait for each other up to twice, a short walk after every change at 100 elements about 1.5 times.
- `smallmap` with 3 to 8 elements: 0.8 to 1.4 times `std::map` or `std::unordered_map` from making to freeing, and `find` with 3 elements twice `std::map`.
- `lazymap` against `std::map`: `find` with 1 to 3 elements 1.5 times.

## False hits in growmap with GCC 14.2

On a Ryzen 9 9950X3D, Ubuntu GCC 14.2.0-4ubuntu2 at `-O3 -march=x86-64-v4` turned two
failed searches into hits. In `grow_0` it spilled the zero comparison mask for a short
key with `kmovw`. In `grow_1` it used `kmovb` for a double key. Both reloaded four
bytes. The high bits came from unrelated stack contents. Zero-extending just those
loads fixed both tests. Debian GCC 14.2.0-19 passed with either set of headers.

Converting the mask with an intrinsic still produced the bad spills. On GCC 14 through
14.2, `match` now moves it directly into an integer register. All 18 relaxed tests
passed with both builds of GCC 14.2 on that processor.

## Open

- The commits "Look up moved elements of lazyset without sorting", "Keep GCC from splitting ..." and "Time only some rows ..." have been read by a second person but not tested by them. Missing: a random test of many old iterators through inserts, erases, clears, moves and swaps against `std`, and readers in several threads under ThreadSanitizer.
- `walk_8` of `lazyset` with GCC took 1.36 times as long after the first of these with aligned loops, and 0.77 without, at the same number of instructions.
- `VIBES_CHECK_POINTERS` and `tools/pointers` don't know these types.
- `lazyset` takes the time of `fastwriteset` and has iterators, `fastset` that of `fastfastset`. The one run on a Zen 5, of an older state, disagreed in one point: `fastset` filled 1.4 times slower than `fastfastset`. The types without iterators should go if [compare.sh](compare.sh) confirms it on your processor. `fastfast_unordered_*` should stay, because of the strings above.
