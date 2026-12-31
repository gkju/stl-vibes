# Our hash tables

**In short:** Three versions of `unordered_set` and `unordered_map`. One keeps the standard's promises, and two trade some of them for speed. Those two have a table of our own design, which grows piece by piece.

| | `unordered_*` | `fast_unordered_*` | `fastfast_unordered_*` |
|---|---|---|---|
| Follows the standard | Yes, C++11, with the exceptions below | No | No |
| Where elements are | In separate blocks. They never move | Small ones in the table, others in blocks | Small ones in the table, others in blocks |
| Pointers to elements | Good until the element is erased | Good until the next change | Good until the next change |
| Iterators | The usual ones. They even survive growth | Lazy ones, which find their element again after a change | None. `for_each` instead |
| Header, in `vibes/` | `unordered.hpp` | `fast_unordered.hpp` | `fast_unordered.hpp` |

How the usual ones work is on the [hash tables](unordered.md) page.

## Which one to use

- **`unordered`** is a replacement for `std::unordered_map`. It should need no other changes.
- **`fast`** is for new code that still wants `find`, `begin` and `end`.
- **`fastfast`** is for new code that only looks things up and changes them. With long strings as keys it does less copying than `fast`.

<details>
<summary>What the fast ones look like in use</summary>

```cpp
vibes::fastfast_unordered_map<std::string, int> count;
++count["apple"];
if (auto n = count.get("apple")) *n += 10;         // empty if it isn't there
count.for_each([](const std::string& word, int& n) { n *= 2; });
erase_if(count, [](const std::string& word, int n) { return n < 5; });

vibes::fast_unordered_map<int, int> m{{1, 10}};
auto it = m.find(1);
for (int i = 2; i < 1000; ++i) m[i] = i;           // the table grows several times
int ten = it->second;                              // still fine, it finds 1 again
auto& e = *it;                                     // does not compile, *it is a copy
```

`insert` and `emplace` return a plain `bool` in `fastfast`, and the usual pair of iterator and `bool` in the other two. In `fastfast`, `find` is another name for `get`. What `get` returns works like a pointer, but there is no `++`, because the next element in memory is not the next one in any order. A function for `for_each` can return `false` to stop early.

</details>

## How they are laid out

![A table of pointers to elements in blocks, and a table that holds the elements](diagrams/hash-layouts.svg)

- **`unordered` keeps pointers in one table.** The elements live in blocks of up to 64, and stay there until they are erased. Up to 4 elements need no table, or a single one if the keys are integers of 4 or 8 bytes or pointers. A search then compares its key with all of them. For numbers and strings with the standard's hash and equality, it hashes nothing.
- **`fast` and `fastfast` keep small elements in the table itself**, so there is one step through memory less.
- **They keep large elements outside.** With a key or value of more than 256 bytes, the table holds only 32 bits of the hash and the element's number. Growing then never touches the elements, and the table has no big empty cells.

## How a fast table grows

**In short:** It is made of segments of up to 1 MB. A full one splits in two, and the others stay as they are.

![A directory of segments, where only the full one splits](diagrams/hash-segments.svg)

- **No long pauses.** A table that is one big array has to move everything at once when it is full. Ours moves at most one segment.
- **No doubled memory.** The old and the new array don't exist side by side.
- **Small tables are a single segment** and skip the directory.

This is [extendible hashing](https://doi.org/10.1145/320083.320092) from 1979, with small hash tables in place of its buckets.

## How a search works

**In short:** The hash picks a group, and one SIMD instruction checks the whole group.

![Comparing a group of keys at once, and moving on to the next group](diagrams/hash-probe.svg)

| | `unordered` | `fast` and `fastfast` |
|---|---|---|
| Integer keys of 8 bytes | 7 keys compared directly | The same |
| Integer keys of 4 bytes | 15 keys compared directly | 14 keys compared directly |
| Other small elements | 15 one-byte tags | 28 two-byte tags |
| Large elements | The same | 7 pieces of 4 bytes of the hash |
| How a full group remembers who went past | One bit for each kind of key | A small counter for each kind of key |

- **A tag is a piece of the hash.** Only a key whose tag matches is looked at. With two bytes, almost no key matches by accident.
- **Most searches end in the first group**, because a full group remembers which kinds of keys had to go elsewhere.
- **Counting makes erasing exact.** Erasing a key takes it out of the counters again. A bit can't be taken back, because another key may need it. A table with bits has to be rebuilt after many erasures, and ours used to double its memory then.
- **The hash is mixed once more** by a multiplication, because `std::hash` of an integer is often the integer itself.
- **Strings have a hash of our own.** The one behind `std::hash` is a function in the compiled library and takes longer than the search. Ours is inline and gives other values, but nobody sees them: `hash_function()` still returns `std::hash`. With your own hash function, the tables use yours.

In `unordered`, the groups of tags and the bits started from [Boost's `unordered_flat_map`](https://bannalia.blogspot.com/2022/11/inside-boostunorderedflatmap.html). Comparing whole integer keys and keeping the elements in separate blocks are additions. Counting the keys that went past a full group is also how [F14](https://engineering.fb.com/2019/04/25/developer-tools/f14/) does it, with one counter for each group.

## How fast the hash tables are

**In short:** Compared with `std` and [EASTL](https://github.com/electronicarts/EASTL), all three are faster on average. But `unordered` finds and reads more slowly than EASTL, it counts more slowly than both, and each of the three loses somewhere.

The numbers for `fast` and `fastfast` in the first two tables come from the first version of their table. [The next section](#the-new-table-against-the-first-one-and-boost) compares the current one with it.

Each number says how many times as fast we are, averaged over six kinds of keys, six sizes from 16 to 1.6 million, and both GCC and Clang. Below 1 we are slower. For memory, below 1 means we need more.

| Operation | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 1.54× | 1.31× | 1.87× | 1.60× | 1.93× | 1.65× |
| Find and read | 1.10× | 0.80× | 1.58× | 1.15× | 2.00× | 1.46× |
| Check a key that is there | 2.00× | 1.96× | 2.28× | 2.23× | 2.28× | 2.23× |
| Check a key that isn't | 2.85× | 2.07× | 3.02× | 2.19× | 3.02× | 2.18× |
| `++m[key]` | 0.79× | 0.75× | 1.18× | 1.13× | 1.20× | 1.15× |
| Iterate | 5.33× | 5.34× | 1.29× | 1.29× | 4.03× | 4.04× |
| Copy | 1.53× | 1.45× | 3.68× | 3.49× | 3.72× | 3.53× |
| Erase one, insert one | 1.42× | 1.00× | 2.57× | 1.82× | 2.68× | 1.90× |
| Find after replacing everything | 1.14× | 0.83× | 1.52× | 1.10× | 2.02× | 1.47× |
| Iterate after replacing everything | 10.19× | 5.47× | 2.10× | 1.13× | 6.00× | 3.22× |
| Erase by key | 2.73× | 2.07× | 5.43× | 4.12× | 5.77× | 4.38× |
| Read through an old iterator | 0.64× | 0.82× | 0.39× | 0.51× | – | – |
| Memory | 0.94× | 0.89× | 1.98× | 1.89× | 1.98× | 1.89× |

The averages by kind of key below leave out the lookups that each wait for the last.

<details>
<summary>By kind of key</summary>

The same averages over all rows above except the old iterator and memory.

| Container and keys | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| `set`, random 32-bit | 3.37× | 2.86× | 5.56× | 4.73× | 7.14× | 6.07× |
| `set`, random 64-bit | 2.78× | 2.40× | 3.63× | 3.12× | 4.39× | 3.78× |
| `set`, 12 characters | 2.48× | 1.79× | 1.81× | 1.31× | 2.50× | 1.81× |
| `map`, random 64-bit | 2.39× | 2.05× | 2.68× | 2.30× | 3.37× | 2.90× |
| `map`, 0, 1, 2, … | 1.19× | 0.77× | 1.39× | 0.91× | 1.70× | 1.11× |
| `map`, 29 characters | 1.63× | 1.36× | 1.02× | 0.85× | 1.59× | 1.32× |

With keys 0, 1, 2 and so on, `std` and EASTL use the number itself as the hash. Neighbouring keys then sit in neighbouring buckets, which nothing that mixes its hash can match.

</details>

<details>
<summary>Where ours lose</summary>

Of the individual timings, this many are more than 5% slower:

| | Slower than `std` | Slower than EASTL |
|---|--:|--:|
| unordered | 200 of 900 | 272 of 900 |
| fast | 188 of 900 | 216 of 900 |
| fastfast | 49 of 828 | 92 of 828 |

- **`unordered`, reading and counting.** It goes from the table to a pointer to the element. EASTL needs one step less, and `++m[key]` is slower than in both.
- **All three, keys that count up.** See the table above. `unordered` and `fast` are slower than EASTL there on average.
- **`fast`, long strings.** Every iterator copies its key, so `find` and looping are slower than in EASTL. `fastfast` avoids that.
- **`fast`, looping over small or neatly laid out containers.** Each step of its iterator does more work than following a pointer.
- **Old iterators.** In `std` and EASTL an iterator is just a pointer to the element. Ours are larger, and the lazy ones first check that their key is still there.
- **`unordered`, memory.** It needs a little more than `std` on average, and nearly twice as much for tiny maps.

</details>

These were measured on one Ryzen 9 9950X3D under WSL. The [benchmark notes](https://github.com/gkju/stl-vibes/blob/main/bench/unordered/README.md) have the method, some timings in nanoseconds and the raw data.

<details>
<summary>With equal keys: <code>unordered_multiset</code> and <code>unordered_multimap</code></summary>

Time against `std`, below 1 is faster. Averages over 1 to 60,000 elements with integers, strings and an own type as keys, on a cloud Xeon.

| | GCC 15, 1 to 3 equal | GCC 15, 30 to 1,000 equal | Clang 21, 1 to 3 equal | Clang 21, 30 to 1,000 equal |
|---|---|---|---|---|
| Insert one by one | 0.48× | 0.33× | 0.54× | 0.35× |
| Build from a range | 0.46× | 0.31× | 0.52× | 0.35× |
| Find | 0.66× | 0.74× | 0.72× | 0.82× |
| Find a missing key | 0.57× | 0.89× | 0.63× | 1.05× |
| `count` | 0.82× | 0.94× | 0.91× | 0.78× |
| `equal_range`, and walk it | 0.84× | 0.92× | 0.86× | 0.77× |
| Iterate | 0.78× | 0.87× | 0.80× | 0.76× |
| Copy | 0.56× | 0.53× | 0.52× | 0.46× |
| Erase one, insert one | 0.64× | 0.67× | 0.73× | 0.76× |
| Erase a key, insert again | 0.62× | 0.64× | 0.61× | 0.61× |
| Copy, then erase from the front | 0.76× | 0.63× | 0.72× | 0.55× |
| `clear` and fill | 0.51× | 0.42× | 0.61× | 0.54× |
| `==`, in the same order | 0.55× | 0.53× | 0.39× | 0.50× |
| `==`, in another order | 1.04× | 0.85× | 0.99× | 0.86× |
| `rehash` up and down | 0.69× | 0.09× | 0.82× | 0.10× |
| **All**, with moves and more | 0.67× | 0.58× | 0.69× | 0.58× |

Not everything is faster. More than 15% slower than `std` are 95 of 1,228 timings with GCC and 130 with Clang:

- erasing and inserting one by one, or erasing all from the front, with 8 to 16 elements, up to 1.6 times the time
- looking for missing integers among up to 4 elements, up to 1.6 times, and with Clang also among many equal keys, up to 1.4 times
- `count` of integers with Clang, up to 1.6 times the time
- `==` on tables that have the same elements in another order, up to 1.8 times the time
- an explicit `rehash` of integers with few equal keys, with Clang, up to 1.4 times the time
- moving a table with Clang, a few cycles
- some walks and copies of 60,000 elements with many equal keys, where the times vary a lot between runs

Walking the buckets one by one with `begin(n)` isn't in the table. It takes many times as long as in `std`. Integers that count up, 0, 1, 2 and so on, aren't either: `std` uses the number itself as the hash, so in large tables it is about 1.4 times as fast at erasing one and inserting one.

The memory of erased elements is used for new ones, but only `clear()` or the end of the container gives it back. So a long run of erasing and inserting doesn't need more and more. The most that such runs needed was 1.0 to 2.1 times the most `std` needed, because the old and the new table exist side by side while it grows.

</details>

## The new table against the first one and Boost

**In short:** It fills maps 1.2 times as fast, no insertion waits long, and finds of keys that are there are faster too. Missing keys cost 2% more, and finds that wait for each other 5% more. Finds take 4 to 19% longer than in Boost, and for missing keys among millions of elements more than twice as long.

These are times of `fastfast_unordered_map`, relative to its first version and to `boost::unordered_flat_map` 1.86. As above, more than 1 means that the new table is faster, or needs less memory. Each number averages three bands of sizes, around 1,000, 30,000 and 300,000 elements, with GCC.

| Against the first version | 8-byte values | 64-byte values | 256-byte values | 16-byte struct keys | 256-byte struct keys | 12-character strings | All nine kinds |
|---|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 1.05× | 1.18× | 1.23× | 1.18× | 1.24× | 1.27× | 1.22× |
| Find a key that is there | 1.42× | 1.28× | 1.23× | 1.28× | 1.01× | 1.02× | 1.18× |
| Find a key that isn't | 0.85× | 0.98× | 0.82× | 1.06× | 1.03× | 1.12× | 0.98× |
| Check for a key that is there half the time | 2.99× | 2.73× | 2.26× | 1.14× | 0.96× | 0.97× | 1.57× |
| Find, each waiting for the last | 1.02× | 1.05× | 1.01× | 0.87× | 0.94× | 0.88× | 0.95× |
| Put erased keys back | 1.38× | 1.39× | 1.46× | 1.37× | 1.10× | 1.20× | 1.27× |
| Erase one, insert one | 1.45× | 1.43× | 1.32× | 1.20× | 1.02× | 1.21× | 1.23× |
| Find after replacing everything | 1.01× | 1.16× | 1.26× | 1.27× | 1.11× | 1.17× | 1.13× |
| Find a missing key, after that | 0.76× | 1.08× | 0.82× | 0.96× | 1.01× | 1.08× | 0.94× |
| Iterate | 1.11× | 1.29× | 1.40× | 1.81× | 1.60× | 1.38× | 1.39× |
| Copy | 2.45× | 0.86× | 0.93× | 0.91× | 0.56× | 1.21× | 1.12× |
| Memory | 0.86× | 0.86× | 0.86× | 0.91× | 0.98× | 0.94× | 0.92× |
| Memory after replacing everything | 1.08× | 1.08× | 1.08× | 1.14× | 1.24× | 1.18× | 1.14× |

| Against Boost | 8-byte values | 64-byte values | 256-byte values | 16-byte struct keys | 256-byte struct keys | 12-character strings | All nine kinds |
|---|--:|--:|--:|--:|--:|--:|--:|
| Fill an empty map | 1.01× | 1.10× | 1.05× | 1.08× | 1.11× | 1.07× | 1.11× |
| Find a key that is there | 1.10× | 0.93× | 0.95× | 0.89× | 0.93× | 0.87× | 0.97× |
| Find a key that isn't | 0.91× | 0.72× | 0.68× | 0.84× | 0.87× | 0.90× | 0.86× |
| Check for a key that is there half the time | 2.83× | 2.51× | 2.45× | 1.05× | 1.02× | 0.89× | 1.53× |
| Find, each waiting for the last | 0.85× | 0.72× | 0.79× | 0.85× | 0.92× | 0.84× | 0.84× |
| Put erased keys back | 1.24× | 1.52× | 1.62× | 1.15× | 1.05× | 0.89× | 1.16× |
| Erase one, insert one | 1.22× | 1.39× | 1.52× | 1.16× | 1.13× | 1.02× | 1.20× |
| Find after replacing everything | 0.86× | 0.87× | 0.93× | 0.98× | 1.08× | 1.02× | 0.97× |
| Find a missing key, after that | 1.04× | 0.90× | 0.80× | 0.99× | 0.88× | 0.94× | 0.96× |
| Iterate | 0.90× | 1.09× | 1.10× | 1.68× | 1.33× | 1.36× | 1.26× |
| Copy | 2.23× | 1.00× | 0.51× | 0.92× | 0.54× | 0.71× | 0.97× |
| Memory | 0.79× | 0.85× | 0.85× | 0.91× | 0.98× | 0.94× | 0.91× |
| Memory after replacing everything | 0.79× | 0.85× | 0.85× | 0.91× | 0.98× | 0.94× | 0.91× |

- **The longest single insertion** while filling a map with 300,000 elements took 0.56 ms with 8-byte values, 0.32 ms with short strings and 0.37 ms with 256-byte values. The first version took 2.9, 7.7 and 44 ms, and Boost 3.2, 7.1 and 41 ms. The worst of all nine kinds took 0.87 ms.
- **Missing integer keys** take up to a third longer than in the first version, at around 300,000 elements. The keys are compared in the same way, but the search has to pick a segment first, and to read a counter instead of a bit.
- **After replacing every element**, finds of integers lose more. Missing keys take up to 59% longer than in the first version with GCC and up to 64% with Clang, and keys that are there up to 21% longer with GCC and 62% with Clang. The first version often doubles its memory during such changes, and is then half empty.
- **Finds that wait for each other** take up to 31% longer with structs and strings, also at around 300,000 elements. Probably because the larger tags take twice the cache.
- **With Clang** the gains are smaller. Up to 33,000 elements, finds of present keys take about as long as in the first version, and missing integers 10 to 24% longer.
- **At 2 and 2.8 million elements**, finds of present keys take 9% less time than in the first version, missing keys 14% more, and finds that wait for each other 18% more. Boost needs less than half our time for missing keys there. The likely reason is that its tags are together in one array that mostly fits in the cache, while each of our groups starts with a line of its own.

The [benchmark notes](https://github.com/gkju/stl-vibes/blob/main/bench/unordered/README.md#elements-of-different-sizes) have each band on its own.

## Where `unordered` differs from the standard

- **`extract` and `merge` have a price.** Elements usually share blocks, so a single one can't be handed over. If a program uses node handles with some type, the tables of that type allocate every element by itself, as `std` does. Small tables are then slower to build and copy than `std`'s. Other programs lose nothing. Two kinds of programs have to be built with `-DVIBES_NODE_HANDLES=1`, or `extract` and `merge` can throw `std::logic_error`: those that load plugins at run time, and on macOS and Windows those with global containers that are filled before `main()`.
- **Buckets are made up.** The table has no chains, so `bucket`, `bucket_size` and `begin(n)` work out which keys would share a bucket. The answers are consistent, but slower to get than in `std`. There are always exactly as many buckets as the table takes elements before it grows.
- **`max_load_factor(x)` does nothing.** The standard allows that. There is never more than one element per bucket on average.
- **`begin(n)` and `end(n)`**, which walk through a single bucket, give large and slow iterators. Each step searches the bucket again. They survive a `swap`, a move and every insertion, even one that makes the table grow, which is more than the standard asks.
- **`unordered_multimap` with many equal keys** still takes one step per element to `count` them or to compare two containers, like `std`.
- **Memory comes in blocks.** An allocator sees one request for many elements, and erasing an element does not always give memory back.
- **`vibes::unordered_set s{1, 2, 3}`** without `<int>` doesn't compile, and the types can't be forward-declared like classes. They are aliases.

<details>
<summary>What <code>fast</code> and <code>fastfast</code> give up as well</summary>

- Small elements move when the table grows, and it is up to the types which ones those are. What `get`, `at` and `operator[]` give you is good until the next insertion, erasure or `reserve`.
- What `*it` and `it->` give you refers to the element, as in `std`, but is only good until the next insertion, erasure or `reserve`. The iterator itself stays usable. `it.key()` is the iterator's own copy of the key, which lasts until the iterator is changed. With strings, asking for it makes a `std::string`, so `*it` is cheaper.
- With a `fast_unordered_map`, `*it` is a pair of references, as with [`fastmap`](bminus.md#fastset-and-fastmap). So `it->second = 5` works, but `auto e = *it` is no copy. `vibes::value_of(*it)` is one.
- Each `fast` iterator holds a copy of its key. With strings of more than 15 characters, every `find`, `insert` and `++` may allocate, so `find` in a container with a few of them takes several times as long as in `std`. `contains`, `get`, `at` and `operator[]` copy nothing. A loop copies every key once, and `for_each` copies nothing.
- Keys and values must not change the container they are in from their constructors, destructors or conversions, as in a cache whose elements add the ones they depend on. That loses elements or damages the table. `unordered` allows it, except from a hash function, a comparison or a destructor that `clear()` runs.
- There are no buckets. `bucket_count()` is the number of elements the table has room for, and `bucket(key)` and iterators over one bucket don't exist.
- `begin()` skips over empty cells, so repeatedly erasing the first element of a big table is slow. `unordered` doesn't have this problem.

</details>

<details>
<summary>What a lazy iterator does when things change</summary>

These rules differ from the ones for [`fastset` and `fastmap`](bminus.md#fastset-and-fastmap), because a hash table has no next larger key to go to, and an iterator finds any kind of key again here.

The container counts its erasures and its moves. An iterator remembers the count from when it last looked. If the count is the same, its place is still right. If not, it checks whether its key is still there, and searches for it only if it isn't.

- **Its key was erased:** `*it` returns the iterator's own copy of the key for a set, and throws `std::out_of_range` for a map. `++it` goes on from the old place. With strings, threads that share one such iterator must use `it.key()` instead of `*it`.
- **Its key was erased and the table has grown since:** the place is lost, and `++it` gives `end()`.
- **You insert during a loop:** if the table grows, the order changes, so the loop may skip or repeat elements.

</details>

## Working on the code

<details>
<summary>Files, tests and benchmarks</summary>

| File | What is in it |
|---|---|
| `include/vibes/detail/text_hash.hpp` | The hash for strings |
| `include/vibes/detail/hash_table.hpp` | Hashing, and the table of `unordered`: the two kinds of group, searching, growing |
| `include/vibes/detail/segments.hpp` | The table of the fast ones: `segments`, its three kinds of line, and `element_store` for large elements |
| `include/vibes/unordered.hpp` | The blocks (`arena`), the iterators and `stable_table` |
| `include/vibes/detail/multi_table.hpp` | `unordered_multiset` and `unordered_multimap` |
| `include/vibes/detail/follower.hpp` | How iterators over one bucket learn that the table has grown |
| `include/vibes/fast_unordered.hpp` | `flat_table`, which both fast ones share, then `fastfast_table`, `lazy_iterator` and `fast_table` |
| `tests/unordered/unordered.cpp` | Random operations replayed against `std`, plus exceptions, allocators and the rules below |
| `tests/unordered/multi.cpp` | The same for the containers with equal keys, and iterators over one bucket |
| `tests/unordered/nodes.cpp`, `tests/unordered/plugin.cpp` | `extract` and `merge`, and tables shared with a plugin |
| `tests/unordered/nested.cpp` | Elements and allocators that use the table while it works on them |
| `bench/unordered/bench.cpp`, `bench/unordered/run.py` | One timing, and the script that runs all of them |
| `bench/unordered/sizes.cpp`, `bench/unordered/sizes.py` | The same for elements of different sizes, compared with Boost and with an older version of ours |

```sh
cmake -S tests/unordered -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

Run them with `-DVIBES_SANITIZE=ON` too. Each test is also built with `VIBES_DISABLE_SIMD`, so that the plain C++ paths stay correct, and with segments of 2 KB, so that they split all the time.

</details>

<details>
<summary>Rules the code relies on</summary>

The tests check most of these after random operations, in `tests/unordered/inspect.hpp`.

**The table of `unordered`**

- The number of groups is a power of two. The low bits of the mixed hash pick the first group, and the top bits make the tag and choose the filter bit.
- The search order is group, +1, +2, +3 and so on, wrapping around. That visits every group once.
- If a key is not in its first group, every group before its own on that path has the key's filter bit set. A search stops at the first group without it.
- Filter bits are never cleared one by one. So each erasure from a group with any bit set lowers `limit_` by one. When the limit is reached, the table is rebuilt. It keeps its size if it was less than three quarters of the way to its normal limit.
- `size_ <= limit_` always. Several groups are at most 7/8 full. A single group may fill up completely, and with tags it can have room for just 3 or 7 cells.
- `place()` can't fail. The element is built first, since its constructor may throw, and the table gets the pointer last.
- An element's own code can use the table while the element is built or destroyed, for example in a cache that fills itself. So the element takes its place in the block first, but isn't listed yet. If the table notes a change meanwhile, it searches for the key again. `erase` takes an element off the list before destroying it. Numbers, strings, and pairs and vectors of them can't do that, so they skip all of this. Elements still can't use the table while it is being cleared or assigned to, and can't swap it or move it away.
- A table without memory points at a shared empty group, so searches need no special case. Nothing may ever write to it.

**`unordered`**

- Every block on the main list has at least one live element. That keeps iteration proportional to the number of elements.
- Blocks with room are on a second list, and only the first of those may be empty.
- `bucket_count()` is exactly the number of elements at which an undisturbed table grows, so that the standard's formula, `max_load_factor() * bucket_count()`, is right. The bucket of a key follows from its home group and the last bits of its tag, or for number keys from its filter bit. So walking a bucket can skip most other keys in its groups without hashing them.
- Equal keys should have equal hashes, but some programs call almost equal keys equal. The standard forbids that and promises nothing. libstdc++ keeps such keys apart only if it saves the hashes and compares them. It may not save those of a `noexcept` hash function, and among up to 20 elements it doesn't compare those of strings. Then it can take two such keys for one. We compare the hash as well, unless the key is a number or a string and both functions are the standard's (`keys_suffice`). Looking at `std::hash` alone isn't enough, because programs may specialise it for their own types.
- Among up to 20 elements, a string of more than 128 characters is compared with every key and not hashed, table or not. Comparing mostly ends at the length or the first characters, but hashing reads all of them. libstdc++ does the same.
- Without a table, `index_` has no memory and just counts the elements. The first insertion past `VIBES_MOST_WITHOUT_HASH`, or the second integer key, puts all of them in a table, which stays until the container is destroyed or assigned.
- Erasures can lower that limit, so the table may be rebuilt or even grow while the formula says it can't. Iterators over one bucket must survive that. They go through the bucket in the order of the elements' addresses, and remember how buckets were numbered when they were made.
- A pointer in the table also holds the element's number in its block, in its top 6 bits, which x86-64 doesn't use for addresses. The two together give the address of the block. So erasing changes the block without reading the element first, and elements need no room for the number. On other processors, the number is stored next to the pointer.
- Erasing through an iterator must not throw. So the hash is stored with the element, unless the key is a plain number and hashing it can't throw.

**`unordered_multiset` and `unordered_multimap`**

- All elements are in one linked list, with equal keys side by side. The table points at the first element of each key, so an insertion takes one search however many equal keys there are.
- A new element goes in front of those with its key, as in libstdc++. If there are none, it goes to the end of the list.
- The pointer to the element before has a mark if the element is the first with its key. So a loop over equal keys never compares keys to find the end.
- Memory comes in blocks, each larger than the one before, up to 32 KB. Places of erased elements are used again, but the blocks go back only with `clear()` or the container.
- `rehash` walks the old table if there are many equal elements, and the list otherwise. For up to 256 groups it counts what it has put into each group. Reading tags as a whole right after writing one of them would make the CPU wait.
- `==` walks both lists side by side as long as the order is the same. From the first difference on, it looks up each key.

**Iterators over one bucket**

- They look into the memory of the table and not at the container, so `swap` and moves need no work.
- They are on lists, and a table that gets other memory tells those that follow it. A program that never calls `begin(n)` only looks at an empty pointer when a table gives up its old memory.

**The table of `fast` and `fastfast`**

- With a single group, no operation needs a hash except looking for a tag. So up to 4 strings, or up to 20 if the one looked for has more than 128 characters, are compared directly, as in `unordered`. For the long ones, the lengths and the last 8 bytes come first, because many start the same.
- The first table has room for 4 elements if it uses tags, and for 3 otherwise.
- The hash is 64 bits after mixing. In its lower 32 bits, the top ones pick the segment and the bottom ones the home group, and bits 14 to 21 pick the counter. The top 16 bits of all 64 are the tag.
- All segments have the same number of groups, a power of two. Only a table with a single segment changes that number, by doubling.
- Each full group that a key went past has counted it, in the counter of its kind. A counter has 3 bits. Once it reaches 7 it stays there, which costs some searches a step and nothing else.
- A segment is at most 7/8 full, or 3/4 with 8-byte integer keys, whose groups are the smallest. A single group may fill up completely.
- If many hashes are equal, splitting doesn't separate them. A segment that has split five times more often than its share makes the whole table use fewer and larger segments instead.
- An element is in the table if its key and value have at most 256 bytes each and need no larger alignment than 64, moving it can't throw, and the allocator doesn't want to see each construction. Hashes that may throw are computed before anything changes. So growing either works or leaves the table as it was.
- The other elements are in chunks that double in size, and never move. An erased one's place goes to the next new element.

**`fast`**

- `changes_` only ever goes up. The low 32 bits count erasures and the high bits count moves of the whole table. Everything that moves elements must call `moved()`.
- When inserting makes the table grow, the new element is built first. Its arguments may point into the old table.
- An iterator's old place may lie outside a table that has shrunk. `holds()` checks that before anything reads it.

</details>

<details>
<summary>What is left to do</summary>

- A comparison with a tree that orders its elements by hash.
- Fast versions of `unordered_multiset` and `unordered_multimap`.
- Looking up many keys in one call, so that the CPU can fetch several groups at once. This should help large tables most.
- Huge pages for large tables. In a trial, asking for them made filling a table of 437,000 elements take 14 instead of 25 ms, because most of the time went to page faults.
- `unordered` still has the older table. It could get the new one too.
- Faster finds of missing keys in large tables of integers. Boost needs less than half the time there.
- Integer keys of 1 and 2 bytes, and small structs, use tags. They could be compared directly as well.
- AVX2 has no special version for integer keys. The compiler gets a plain loop instead.
- Nothing was run on Windows or with MSVC, although the code has branches for it.
- No comparison with Abseil and F14 yet.

</details>
