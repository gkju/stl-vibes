# Our hash tables

**In short:** Three versions of `unordered_set` and `unordered_map`. One keeps the standard's promises, and two trade some of them for speed. This is a first version, and the design is still open.

| | `unordered_*` | `fast_unordered_*` | `fastfast_unordered_*` |
|---|---|---|---|
| Follows the standard | Yes, C++11, with the exceptions below | No | No |
| Where elements are | In separate blocks. They never move | In the table. They move when it grows | In the table. They move when it grows |
| Pointers to elements | Good until the element is erased | Good until the next change | Good until the next change |
| Iterators | The usual ones. They even survive growth | Lazy ones that return copies | None. `for_each` instead |
| Header, in `vibes/` | `unordered.hpp` | `fast_unordered.hpp` | `fast_unordered.hpp` |

How the usual ones work is on the [hash tables](unordered.md) page.

## Which one to use

- **`unordered`** is a replacement for `std::unordered_map`. Code that does not use `extract` or `merge` should need no other changes.
- **`fast`** is for new code that still wants `find`, `begin` and `end`.
- **`fastfast`** is for new code that only looks things up and changes them. With long strings as keys it does less copying than `fast`.

<details>
<summary>What the fast ones look like in use</summary>

```cpp
vibes::fastfast_unordered_map<std::string, int> count;
++count["apple"];
if (int* n = count.get("apple")) *n += 10;         // null if it isn't there
count.for_each([](const std::string& word, int& n) { n *= 2; });
erase_if(count, [](const std::string& word, int n) { return n < 5; });

vibes::fast_unordered_map<int, int> m{{1, 10}};
auto it = m.find(1);
for (int i = 2; i < 1000; ++i) m[i] = i;           // the table grows several times
int ten = it->second;                              // still fine, it finds 1 again
auto& e = *it;                                     // does not compile, *it is a copy
```

`insert` and `emplace` return a plain `bool` in `fastfast`, and the usual pair of iterator and `bool` in the other two. In `fastfast`, `find` is another name for `get`. A function for `for_each` can return `false` to stop early.

</details>

## How they are laid out

![A table of pointers to elements in blocks, and a table that holds the elements](diagrams/hash-layouts.svg)

- **All three share one table.** It is one array, cut into small groups of cells.
- **`unordered` keeps pointers in it.** The elements live in blocks of up to 64, and stay there until they are erased.
- **`fast` and `fastfast` keep the elements in it**, so there is one step through memory less.

## How a search works

**In short:** The hash picks a group, and one SIMD instruction checks the whole group.

![Comparing a group of keys at once, and moving on to the next group](diagrams/hash-probe.svg)

- **Integer keys of 4 or 8 bytes** fill one cache line and are compared directly.
- **Other keys** get a one-byte tag made from their hash. Fifteen tags are compared at once, and only a key whose tag matches is looked at.
- **A full group remembers** which kinds of keys had to go elsewhere. That is why most searches end in the first group.
- **The hash is mixed once more** by a multiplication, because `std::hash` of an integer is often the integer itself.

The groups of tags and the way full groups are remembered started from [Boost's `unordered_flat_map`](https://bannalia.blogspot.com/2022/11/inside-boostunorderedflatmap.html). Comparing whole integer keys and keeping the elements in separate blocks are additions.

## How fast the hash tables are

**In short:** Compared with `std` and [EASTL](https://github.com/electronicarts/EASTL), all three are faster on average. But `unordered` finds and reads more slowly than EASTL, it counts more slowly than both, and each of the three loses somewhere.

Each number says how many times as fast we are, averaged over six kinds of keys, six sizes from 16 to 1.6 million, and both GCC and Clang. Below 1 we are slower. For memory, below 1 means we need more.

| Operation | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 1.54× | 1.31× | 1.87× | 1.60× | 1.93× | 1.65× |
| Find and read | 1.10× | 0.80× | 1.58× | 1.15× | 2.00× | 1.46× |
| Check a key that is there | 2.00× | 1.96× | 2.28× | 2.23× | 2.28× | 2.23× |
| Check a key that isn't | 2.85× | 2.07× | 3.02× | 2.19× | 3.02× | 2.18× |
| Find, each waiting for the last | 1.14× | 0.93× | 1.79× | 1.45× | 1.93× | 1.57× |
| `++m[key]` | 0.79× | 0.75× | 1.18× | 1.13× | 1.20× | 1.15× |
| Iterate | 5.33× | 5.34× | 1.29× | 1.29× | 4.03× | 4.04× |
| Copy | 1.53× | 1.45× | 3.68× | 3.49× | 3.72× | 3.53× |
| Erase one, insert one | 1.42× | 1.00× | 2.57× | 1.82× | 2.68× | 1.90× |
| Find after replacing everything | 1.14× | 0.83× | 1.52× | 1.10× | 2.02× | 1.47× |
| Iterate after replacing everything | 10.19× | 5.47× | 2.10× | 1.13× | 6.00× | 3.22× |
| Erase by key | 2.73× | 2.07× | 5.43× | 4.12× | 5.77× | 4.38× |
| Read through an old iterator | 0.64× | 0.82× | 0.39× | 0.51× | – | – |
| Memory | 0.94× | 0.89× | 1.98× | 1.89× | 1.98× | 1.89× |

<details>
<summary>By kind of key</summary>

The same averages over all rows above except the old iterator and memory.

| Container and keys | unordered / std | unordered / EASTL | fast / std | fast / EASTL | fastfast / std | fastfast / EASTL |
|---|--:|--:|--:|--:|--:|--:|
| `set`, random 32-bit | 3.10× | 2.61× | 5.34× | 4.51× | 6.73× | 5.67× |
| `set`, random 64-bit | 2.58× | 2.20× | 3.48× | 2.97× | 4.16× | 3.55× |
| `set`, 12 characters | 2.36× | 1.71× | 1.81× | 1.31× | 2.42× | 1.76× |
| `map`, random 64-bit | 2.24× | 1.91× | 2.58× | 2.20× | 3.19× | 2.72× |
| `map`, 0, 1, 2, … | 1.15× | 0.77× | 1.38× | 0.92× | 1.66× | 1.11× |
| `map`, 29 characters | 1.57× | 1.31× | 1.03× | 0.86× | 1.57× | 1.32× |

With keys 0, 1, 2 and so on, `std` and EASTL use the number itself as the hash. Neighbouring keys then sit in neighbouring buckets, which nothing that mixes its hash can match.

</details>

<details>
<summary>Where ours lose</summary>

Of the individual timings, this many are more than 5% slower:

| | Slower than `std` | Slower than EASTL |
|---|--:|--:|
| unordered | 215 of 972 | 310 of 972 |
| fast | 192 of 972 | 221 of 972 |
| fastfast | 48 of 900 | 92 of 900 |

- **`unordered`, reading and counting.** It goes from the table to a pointer to the element. EASTL needs one step less, and `++m[key]` is slower than in both.
- **All three, keys that count up.** See the table above. `unordered` and `fast` are slower than EASTL there on average.
- **`fast`, long strings.** Every iterator copies its key, so `find` and looping are slower than in EASTL. `fastfast` avoids that.
- **`fast`, looping over small or neatly laid out containers.** Each step of its iterator does more work than following a pointer.
- **Old iterators.** In `std` and EASTL an iterator is just a pointer to the element. Ours have to work out the address, and the lazy ones first check that their key is still there.
- **`unordered`, memory.** It needs a little more than `std` on average, and nearly twice as much for tiny maps.

</details>

These were measured on one Ryzen 9 9950X3D under WSL. The [benchmark notes](https://github.com/gkju/stl-vibes/blob/main/bench/unordered/README.md) have the method, some timings in nanoseconds and the raw data.

## Where `unordered` differs from the standard

- **There is no `extract`, `merge` or node handle.** C++17 added those. We follow C++11 here, plus later additions that don't need them, such as `contains` and `try_emplace`.
- **There is no `unordered_multiset` or `unordered_multimap`** yet.
- **Buckets are made up.** The table has no chains, so `bucket`, `bucket_size` and `begin(n)` work out which keys would share a bucket. The answers are consistent, but slower to get than in `std`. There are always exactly as many buckets as the table takes elements before it grows.
- **`max_load_factor(x)` does nothing.** The standard allows that. There is never more than one element per bucket on average.
- **`begin(n)` and `end(n)`**, which walk through a single bucket, give iterators that stop working when you `swap` or move the container. The standard says they should go on working in the other one. They do survive every insertion, even one that makes the table grow, which is more than the standard asks. The normal iterators, from `begin()` and `find()`, survive all of this.
- **Memory comes in blocks.** An allocator sees one request for many elements, and erasing an element does not always give memory back.
- **`vibes::unordered_set s{1, 2, 3}`** without `<int>` doesn't compile, and the types can't be forward-declared like classes. They are aliases.

<details>
<summary>What <code>fast</code> and <code>fastfast</code> give up as well</summary>

- Elements move when the table grows. What `get`, `at` and `operator[]` give you is good until the next insertion, erasure or `reserve`.
- If your hash function or an element's move constructor throws while the table grows, all elements are lost. The table is empty afterwards, but usable. `unordered` is left as it was.
- `*it` copies the element, and `it->second` copies the value. Use `get` for large values.
- Each `fast` iterator holds a copy of its key. With long strings, every `find`, `insert` and `++` may allocate.
- `begin()` skips over empty cells, so repeatedly erasing the first element of a big table is slow. `unordered` doesn't have this problem.

</details>

<details>
<summary>What a lazy iterator does when things change</summary>

These rules differ from the ones for [`fastset` and `fastmap`](bminus.md#fastset-and-fastmap), because a hash table has no next larger key to go to, and an iterator over a map gives a copy of the value here.

The container counts its erasures and its moves. An iterator remembers the count from when it last looked. If the count is the same, its place is still right. If not, it checks whether its key is still there, and searches for it only if it isn't.

- **Its key was erased:** `*it` still returns the key for a set, and throws `std::out_of_range` for a map. `++it` goes on from the old place.
- **Its key was erased and the table has grown since:** the place is lost, and `++it` gives `end()`.
- **You insert during a loop:** if the table grows, the order changes, so the loop may skip or repeat elements.

</details>

## Working on the code

<details>
<summary>Files, tests and benchmarks</summary>

| File | What is in it |
|---|---|
| `include/vibes/detail/hash_table.hpp` | The shared table: hashing, the two kinds of group, searching, growing |
| `include/vibes/unordered.hpp` | The blocks (`arena`), the iterators and `stable_table` |
| `include/vibes/fast_unordered.hpp` | `flat_table`, which both fast ones share, then `fastfast_table`, `lazy_iterator` and `fast_table` |
| `tests/unordered/unordered.cpp` | Random operations replayed against `std`, plus exceptions, allocators and the rules below |
| `bench/unordered/bench.cpp`, `bench/unordered/run.py` | One timing, and the script that runs all of them |

```sh
cmake -S tests/unordered -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

Run them with `-DVIBES_SANITIZE=ON` too. Each test is also built with `VIBES_DISABLE_SIMD`, so that the plain C++ paths stay correct.

</details>

<details>
<summary>Rules the code relies on</summary>

The tests check most of these after random operations, in `inspect` at the top of `tests/unordered/unordered.cpp`.

**The table**

- The number of groups is a power of two. The low bits of the mixed hash pick the first group, and the top bits make the tag and choose the filter bit.
- The search order is group, +1, +2, +3 and so on, wrapping around. That visits every group once.
- If a key is not in its first group, every group before its own on that path has the key's filter bit set. A search stops at the first group without it.
- Filter bits are never cleared one by one. So each erasure from a group with any bit set lowers `limit_` by one. When the limit is reached, the table is rebuilt. It keeps its size if it was less than three quarters of the way to its normal limit.
- `size_ <= limit_` always. Several groups are at most 7/8 full. A single group may fill up completely, and with tags it can have room for just 3 or 7 cells.
- `prepare()` finds a cell and `commit()` takes it. Constructing the element in between may throw.
- A table without memory points at a shared empty group, so searches need no special case. Nothing may ever write to it.

**`unordered`**

- Every block on the main list has at least one live element. That keeps iteration proportional to the number of elements.
- Blocks with room are on a second list, and only the first of those may be empty.
- `bucket_count()` is exactly the number of elements at which an undisturbed table grows, so that the standard's formula, `max_load_factor() * bucket_count()`, is right.
- Erasures can lower that limit, so the table may be rebuilt or even grow while the formula says it can't. Iterators over one bucket must survive that. They go through the bucket in the order of the elements' addresses, and remember how buckets were numbered when they were made.
- An element knows its number in its block, and that gives the address of the block. The element itself is all an iterator needs to start from.
- Erasing through an iterator must not throw. So the hash is stored with the element, unless the key is a plain number and hashing it can't throw.

**`fast`**

- `changes_` only ever goes up. The low 32 bits count erasures and the high bits count moves of the whole table. Everything that moves elements must call `moved()`.
- When inserting makes the table grow, the new element is built first. Its arguments may point into the old table.
- An iterator's old place may lie outside a table that has shrunk. `holds()` checks that before anything reads it.

</details>

<details>
<summary>What is left to do</summary>

- **Settle the design.** This table is being compared with a tree that orders its elements by hash.
- `unordered_multiset` and `unordered_multimap`, and node handles for `unordered`.
- Looking up many keys in one call, so that the CPU can fetch several groups at once. This should help large tables most.
- Huge pages for large tables. A fast table is one big allocation, so much of the time for filling a large one may go to page faults. This has not been measured.
- Integer keys of 1 and 2 bytes, and small structs, use tags. They could be compared directly as well.
- AVX2 has no special version for integer keys. The compiler gets a plain loop instead.
- Nothing was run on Windows or with MSVC, although the code has branches for it.
- No comparison with other open-addressing tables yet, such as those in Boost and Abseil. They would be a harder test than `std` and EASTL.

</details>
