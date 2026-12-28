# Our sets and maps

**In short:** One B-tree with wide nodes, in three versions. The first keeps every promise `std::set` made in C++11. The other two give up promises that few programs use, and get faster for it. A variant of the last one is made for sets that mostly change.

The tree follows Sergey Slotin's [B− tree](https://en.algorithmica.org/hpc/data-structures/b-tree/) ("B minus tree"), from his book on fast algorithms. It is the default layout for now. Other layouts and cache tuning come later.

| Types | Header | Where keys live | What stays valid when the container changes |
|---|---|---|---|
| `vibes::set`, `vibes::map` | `set.hpp`, `map.hpp` | Each in its own place, which never moves | Pointers, references and iterators, as the standard asks |
| `vibes::fastset`, `vibes::fastmap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree | Iterators, but only for small plain keys, and they search again if the key moved far |
| `vibes::fastfastset`, `vibes::fastfastmap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree | Nothing. There are no iterators |
| `vibes::fastwriteset`, `vibes::fastwritemap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree, in any order within a leaf | Nothing, and walking in order moves keys too |

## The tree

**In short:** Every node has room for 31 keys, so a million keys need only four or five steps instead of about twenty.

![An inner node, a leaf, and a search in one](diagrams/bm-nodes.svg)

- **All keys are in the leaves.** The nodes above only hold copies that show the way, called separators. Separator number `i` is the largest key below child `i`. In the fast versions it can also be a larger key that was removed since.
- **Searching a node has no branches.** AVX-512 compares all its keys with yours, and the number of smaller ones is the position. Unused cells hold the largest possible number, so they never count.
- **Children are 32-bit numbers, not pointers.** All nodes of one kind sit in one array, and a child is a place in it.
- **Adding to a full leaf splits it in two**, and the parent gets one more child. If the parent is full it splits too, and so on up.
- **Removing** borrows from a neighbour or merges with it when a node falls below 15.

<details>
<summary>Where we differ from Slotin's tree</summary>

His tree holds 32-bit integers and can add and look up. Ours has to work as a container, so these parts are our own:

| | Slotin | Ours |
|---|---|---|
| Keys in a node | 32 cells, one always free | 31 keys, and the last cell holds their number. A real key can then equal the padding value |
| Searching a node | AVX2: compare in four parts, then pack the results together and move them out of the vector register | AVX-512: two comparisons that give one bit for each key straight away. No packing, so the keys can simply stay in order |
| Removing | Described, not written | Borrow or merge, as he suggests |
| Walking in order | Described, not written | `for_each` keeps the path from the root, as he suggests. The iterators differ, see below |
| Memory | One big array set aside at the start | An array that grows by half when it is full |
| Key types | 32-bit integers | Any. See the next box |
| Keys added in ascending order | Leaves half full | Leaves completely full |
| Nodes of `set` and `map` | Numbers, no parent | Real pointers, and each node knows its parent. Their iterators must work without knowing the container, because `swap` may not break them |

He also uses huge memory pages. We don't ask for them.

</details>

<details>
<summary>What happens with other key types</summary>

| Key | How a node is searched |
|---|---|
| Integers, floats and pointers with `std::less` or `std::greater` | All at once with AVX-512, or a branch-free binary search without it |
| `std::string` and `std::string_view` with those | The first 8 characters are kept as a number and searched like one. Only ties look at the whole string |
| Small plain keys with your own comparison | Binary search over copies in the node |
| Anything else | Binary search that visits the keys where they live |

"Small" means up to 16 bytes in `set` and `map`, and up to 32 in the inner nodes of the fast versions.

</details>

## Few elements

**In short:** A container with few elements has no tree. All of it is in one short block, which is searched like a leaf.

- **`set` and `map` do this for up to 48 elements.** A block has a sorted list of pointers, copies of small keys, and places for the elements themselves. When it is full, a second block has a longer list and more places. The first block stays, because elements may not move.
- **The other types do it for up to 31.** Their block has only keys and values, and grows like a `std::vector`.
- **One element more, and the list becomes the first leaves of a tree.** When the last element is erased, the container has no tree again.
- **An empty container uses no memory of its own.** It takes 40 bytes in `set` and `map` and 48 in the others. `std::set` takes 48.

Sets of a few `int` keys, GCC:

| | Elements | `std::set` | `vibes::set` | `fastset` |
|---|---|---|---|---|
| Fill one, nanoseconds | 1 | 8.1 | 12.8 | 9.8 |
| Fill one, nanoseconds | 4 | 54 | 54 | 40 |
| Fill one, nanoseconds | 16 | 370 | 268 | 221 |
| Fill one, nanoseconds | 32 | 947 | 561 | 501 |
| Copy one | 1 | 7.7 | 10.5 | 9.3 |
| Copy one | 4 | 32 | 17.2 | 9.1 |
| Copy one | 16 | 264 | 88 | 9.4 |
| Copy one | 32 | 611 | 251 | 24 |
| Look up one key | 1 | 0.9 | 1.7 | 1.4 |
| Look up one key | 4 | 10.2 | 1.8 | 1.5 |
| Look up one key | 16 | 18.7 | 1.9 | 1.6 |
| Look up one key | 32 | 25 | 2.4 | 3.6 |
| Memory of one, bytes | 1 | 96 | 120 | 80 |
| Memory of one, bytes | 4 | 240 | 232 | 80 |
| Memory of one, bytes | 16 | 816 | 776 | 176 |
| Memory of one, bytes | 32 | 1584 | 1448 | 800 |

<details>
<summary>What the small form does differently</summary>

- With up to 8 keys, adding compares them one by one. A vector would have to wait for the key that was written just before.
- With your own comparison, each step of the binary search is free of branches. In a large tree it guesses instead, because that starts to load the next key from memory early.
- Types that need more than 16-byte alignment always use a tree.

</details>

## `set` and `map`

**In short:** Elements stay where they were first put, and the tree sorts pointers to them.

![A leaf with keys and pointers, and the elements they point to](diagrams/bm-pinned.svg)

- **Small keys are copied into the tree**, so a search rarely has to visit an element.
- **An iterator remembers its element and its place in the tree.** If the place has changed, the element says which leaf it is in now. This is why each element stores its leaf.
- **It takes more memory than the fast versions.** With few elements it takes about as much as `std::set`, and up to 1.8 times as much just after the tree is made.

<details>
<summary>What is missing compared with today's standard</summary>

The rules are those of C++11, and the code needs a C++20 compiler.

- **No `extract`, `merge` or node handles** (C++17). Elements live in blocks owned by one container, so a single one can't be handed over.
- No `insert_range` or `from_range` (C++23), no `erase` by a transparent key (C++23), and it isn't `constexpr` (C++26).
- Keys and values must be complete types when the container type is used.
- `--end()` takes a few steps down the tree, not constant time. So does finding the next leaf in a bad case.
- Memory of erased elements is used again by the same container, but goes back to the allocator only with `clear()` or the destructor.

It does have the later `contains`, `try_emplace`, `insert_or_assign`, `erase_if` and transparent lookup.

</details>

## `fastset` and `fastmap`

**In short:** Keys lie side by side in the leaves. Iterators are lazy: they do nothing until used, and look for their key again only if it has moved far enough.

```cpp
for (auto it = s.begin(); it != s.end(); ++it)
    if (*it % 3 == 0) s.erase(*it);   // fine, ++ goes to the next key that is left
```

- **After a change, an iterator means "the first key not before mine".** If its key was erased, that is the next one.
- **It looks close by first.** It checks its old place, then the rest of that leaf. Only if the key has left the leaf does it search from the top. In a loop like the one above that almost never happens.
- **This works for plain keys of up to 16 bytes**, because the iterator carries a copy. With other keys, such as strings, a change ends every iterator. Debug builds check for that.
- **`*it` is a value, not a reference.** `&*it` doesn't compile, because the key may move at any time.
- **`fastmap` gives `pair<const Key&, T&>`**, so `it->second = 5` works. Both references last until the next change.
- **Keys and values must be movable without exceptions**, since the tree moves them around.

## `fastfastset` and `fastfastmap`

**In short:** The same tree with no iterators at all.

| You want | You write |
|---|---|
| Is it there? | `s.contains(k)` |
| Every key in order | `s.for_each([](int k) { ... })` |
| Keys from `lo` up to, but not including, `hi` | `s.for_each(lo, hi, [](int k) { ... })` |
| Stop early | Return `false` from the function |
| One key | `find`, `lower_bound`, `upper_bound`, `first` and `last`. Test the result with `if (auto p = s.find(k))` and read it with `*p` |
| Change a mapped value | `m[k] = v`, `*m.find(k) = v`, or take `T&` in `for_each` |

The result of a search has no `++`, because the next key in memory is often not the next key in order. Use `for_each` to go on from a key.

Lookups cost the same as in `fastset` today. Walking is faster, because one loop knows the whole path. The other point is freedom: with no iterators to keep working, the layout can change later.

## `fastwriteset` and `fastwritemap`

**In short:** `fastfastset` for sets that change far more often than they are walked in order. New keys go to the end of a leaf, and a leaf is sorted only when something needs its order.

```cpp
vibes::fastwriteset<int> s;
for (int k : incoming) s.insert(k);          // nothing is sorted yet
s.for_each([](int k) { ... });               // sorts each leaf on the way, once
```

- **Adding is one write.** `fastfastset` moves all larger keys in the leaf along by one. Here the leaf only grows at its end. Removing puts the last key into the gap.
- **Looking up compares with all keys in the leaf at once**, so it doesn't need them in order. Leaves have room for 63 keys instead of 31.
- **The first walk that reaches a leaf sorts it**, with a fixed series of compare-and-swap steps on whole vectors (a bitonic sorting network). Sorting 63 keys of 32 bits takes about 30 ns, and the leaf then stays sorted until the next key arrives.
- **In a map the values move too.** Sorting a full leaf takes about 40 ns with 32-bit values and 60 ns with 64-bit ones.

Two rules differ from `fastfastset`:

| Watch out for | Why | What to do |
|---|---|---|
| **Two threads that only read can clash** | `for_each`, `lower_bound`, `upper_bound`, `first`, `last` and `==` may sort leaves, even in a `const` set. So can copying a map whose values are not plain data | Call `sort_leaves()` once after the last change. Then any number of threads can read. `contains` and `find` never sort |
| **Reading can move keys** | The same functions change where keys lie in a leaf | Don't keep what `find` or `lower_bound` returned across them |

It needs AVX-512 and numbers or pointers of 4 or 8 bytes with `std::less` or `std::greater`. With other keys, such as strings, it is the same as `fastfastset`.

A million random 32-bit keys, GCC, nanoseconds each. A short walk searches for a key and reads 10 keys from there:

| | `std::set` | `fastfastset` | `fastwriteset` |
|---|---|---|---|
| Add in random order | 313 | 44 | 29 |
| Add or remove one | 455 | 49 | 26 |
| The same, with 10% short walks | 574 | 51 | 31 |
| Half changes, half short walks | 910 | 58 | 54 |
| 90% short walks | 1,585 | 62 | 62 |
| Is it there, many separate lookups | 633 | 19 | 19 |
| `lower_bound` | 637 | 18 | 23 |
| Walk through all, for the first time | 105 | 1.2 | 1.0 |
| Walk through all again | 106 | 1.1 | 0.4 |
| Walk through all after many random changes | 107 | 1.0 | 1.6 |

With 1,024 keys the changes gain more: 5.8 ns against 22.

<details>
<summary>Where it loses to <code>fastfastset</code></summary>

GCC, nanoseconds each, `fastfastset` → `fastwriteset`:

| Case | Result |
|---|---|
| Taking out the first key and adding one, 16 keys | 22 → 36, because each `first` sorts the leaf again. With 65,536 keys 44 → 49 |
| `lower_bound` | Up to 6.3 against 4.0 with 16 keys, and 23 against 18 with a million |
| First walk with 16 or 1,024 keys, for each key | 0.3 → 0.6 and 0.8 → 1.2 |
| 32-bit keys with 64-bit values, walking after many changes, a million keys | 1.5 → 5.3 |
| The same map, half changes and half short walks | 37 → 47 with 65,536 keys, 89 → 105 with a million |
| 64-bit keys, lookups | 5.4 → 8.5 with 16 keys, 13 → 16 with 65,536 |
| 64-bit keys, half short walks, 65,536 keys | 38 → 43 |
| Adding 16 keys in ascending order, for each | 11 → 13, and 15 → 23 in the map |
| Memory with 16 keys, for each | 26 → 34 bytes, and 42 → 66 in the map. From 1,024 keys on it needs about 15% less |

</details>

<details>
<summary>What else was tried</summary>

- **Sorting a copy on every walk** keeps reads free of writes. In a prototype it was as fast while at most 10% of the calls were short walks, and up to twice as slow when most were.
- **A small buffer of waiting changes in front of the tree** paid off in a prototype once the set no longer fit in the cache. It is not part of these types.

</details>

## How fast they are

**In short:** For a million numbers, the fast versions look things up 7 to 9 times faster than `std::set` when each lookup waits for the last, and about 30 times faster when they don't. `vibes::set` gains 2 times and 27 times. Small sets gain less, and a few operations on them are slower than with `std::set`.

A million random 32-bit keys in a set, GCC, nanoseconds each:

| | `std::set` | `eastl::set` | `vibes::set` | `fastset` | `fastfastset` |
|---|---|---|---|---|---|
| Add in random order | 288 | 270 | 63 | 41 | 42 |
| Is it there, many separate lookups | 601 | 603 | 22 | 20 | 19 |
| Find, each lookup needs the last result | 497 | 498 | 269 | 68 | 57 |
| Walk through all | 106 | 99 | 11 | 2.8 | 0.9 |
| Search and walk 100 keys | 10,180 | 10,040 | 1,231 | 495 | 285 |
| Remove one, add one (each) | 524 | 612 | 127 | 72 | 65 |
| Bytes for each key | 48 | 48 | 35 | 8 | 8 |

The CPU can work on several separate lookups at once if it doesn't have to guess the way down the tree. That is why the second row gains so much more than the third.

<details>
<summary>Where they lose</summary>

| Case | Result |
|---|---|
| Iterators used after changes, in small and medium sets | See the next box |
| Many small sets of intervals, each asked for its neighbours | In one test program `fastset` ran at about 0.8 times the speed of `std::set` with GCC, and 0.7 with Clang |
| Exactly one element | Filling `vibes::set` takes 1.3 to 1.8 times as long as `std::set`, and it uses 1.2 to 1.6 times as much memory |
| 49 to about 128 elements in `set` and `map` | They take 1.2 to 1.8 times the memory of `std::set`, because the first blocks stay when the tree is made |
| Adding 16 numbers in ascending order, for each | `std::set` 9 ns, `fastset` 6, `vibes::set` 16 |
| Copying thousands of sets of 16 numbers at once, for each number | `std::set` 9 ns, `vibes::set` 12, `fastset` 16. If a few hundred sets are copied into memory that was just freed, `vibes::set` is 3 times and `fastset` 29 times as fast as `std::set` |
| 32-byte keys with their own comparison | With 65,536 keys, adding is 14 to 29% slower than `std::set`. With 16 or 1,024, lookups are about the same |
| Strings that all start with the same 8 letters, such as `chromosome_7` | The tree has to compare whole strings. With one key it is as fast as `std::set`. With 4 keys a lookup takes 9 ns, `std::set` 7. With 16 it is 27 against 11, and with 100 about 50 against 22 (GCC) |
| Exactly one number in a set | A lookup takes 1.4 to 1.7 ns, `std::set` 0.9 to 1.4. From two numbers on `std::set` is slower |
| Strings, taking out the first key over and over | `fastset` takes up to 2.5 times as long as the standard one, because the rest of the leaf moves each time |
| Small sorted arrays (`eastl::vector_set`) | With 16 numbers they add about as fast as `fastset` and use 8 bytes for each |
| Walking a sorted array | More than 4 times faster than `fastfastset`. But adding gets slow: 371 ns with 65,536 keys, where `std::set` needs 90 |

</details>

<details>
<summary>Iterators after a change</summary>

Nanoseconds each, GCC. The first number is for 32-bit keys, the second for keys of two 32-bit numbers with their own comparison.

| | Keys | `std::set` | `eastl::set` | `vibes::set` | `fastset` |
|---|---|---|---|---|---|
| `++` after one other key was added | 16 | 15 / 15 | 16 / 16 | 24 / 24 | 13 / 25 |
| | 1,024 | 18 / 18 | 19 / 19 | 4.4 / 5.0 | 9.1 / 9.9 |
| | 65,536 | 19 / 18 | 20 / 20 | 4.3 / 4.5 | 8.3 / 11 |
| | 1,048,576 | 55 / 55 | 62 / 64 | 35 / 34 | 41 / 55 |
| `++` on an iterator saved before many changes | 16 | 17 / 18 | 19 / 19 | 32 / 35 | 24 / 47 |
| | 1,024 | 19 / 20 | 21 / 21 | 14 / 15 | 19 / 52 |
| | 65,536 | 19 / 18 | 21 / 19 | 13 / 14 | 20 / 62 |
| | 1,048,576 | 61 / 61 | 69 / 71 | 111 / 109 | 91 / 239 |
| Walk through and erase every third | 16 | 7.1 / 7.0 | 6.9 / 7.0 | 1.6 / 2.1 | 7.7 / 15 |
| | 1,024 | 11 / 12 | 11 / 11 | 8.7 / 7.7 | 17 / 28 |
| | 65,536 | 16 / 16 | 16 / 15 | 6.8 / 5.3 | 20 / 34 |
| | 1,048,576 | 101 / 100 | 104 / 101 | 26 / 23 | 24 / 40 |

- **A tree of separate nodes has it easy here.** Its iterator is a pointer that stays right, so a change costs it nothing. `fastset` has to check, and sometimes search.
- **Erasing while walking** pays off in `fastset` only for large sets. `vibes::set` is ahead of `std::set` at every size.
- With Clang, looking close by first made that walk slower for 32-bit keys: 6.6 to 12 ns with 16 keys, and 18 to 21 with 1,024. In return, `++` after one added key takes less than half as long from 1,024 keys on.
- All of it is in [`iterators-gcc.csv`](https://github.com/gkju/stl-vibes/tree/main/bench/ordered/results/iterators-gcc.csv), with maps too.

</details>

<details>
<summary>Strings</summary>

A million random strings of 12 letters, GCC, nanoseconds each. They are short enough to have no heap memory of their own.

| | `std::set` | `eastl::set` | `vibes::set` | `fastset` | `fastfastset` |
|---|---|---|---|---|---|
| Add in random order | 611 | 626 | 131 | 273 | 260 |
| Is it there, and it is | 811 | 828 | 311 | 288 | 274 |
| Is it there, and it isn't | 868 | 891 | 126 | 127 | 122 |
| Walk through all | 115 | 109 | 16 | 14 | 6 |
| Remove one, add one (each) | 1,012 | 1,054 | 284 | 429 | 450 |
| Bytes for each key | 80 | 80 | 66 | 76 | 76 |

`vibes::set` changes faster than `fastset` here, because it moves pointers and the fast versions move whole strings.

Very small sets of short strings are common too, such as the names of the chromosomes in a file. If there is only one name, `chr1`, a lookup takes about 2 ns in `std::set` and in all three of ours. With 16 names it is 11 ns in `std::set` and 3 in ours. The first 8 letters are read with one or two plain loads. Copying a short string to a buffer and reading it back as one number took 13 ns longer, because the CPU can't pass several small writes on to one larger read.

</details>

<details>
<summary>Maps, Clang, and how this was measured</summary>

- **Maps** from 32-bit keys to 64-bit values behave like sets. With a million entries, adding takes 371 ns in `std::map`, 73 in `vibes::map` and 67 in `fastmap`. Dependent lookups take 595, 282 and 119.
- **Clang 21** gives similar numbers for our types. The big difference is that its `std::set` answers separate lookups in 233 ns instead of 601, so the gain there is 10 to 12 times, not about 30.
- **An arena alone doesn't explain it.** `std::set` with a simple arena allocator adds random keys in 219 ns instead of 288, and looks them up only slightly faster.
- **Measured** on one core of a Ryzen 9 9950X3D under WSL with 96 MB of L3 cache, on 27 December 2026. Each number is the median of three separate runs, taken while the rest of the machine was nearly idle. Some of the fast lookup times at a million keys vary by more than 30% between runs.
- **All results**, with more sizes and key types, are in [`bench/ordered/results`](https://github.com/gkju/stl-vibes/tree/main/bench/ordered/results).
- Both are compared as they come: `std::set` from libstdc++ 15.2 with the normal `malloc`, and EASTL 3.27.01.

</details>

## Working on it

**In short:** Read `detail/bminus_tree.hpp` first. It is the whole tree, and its top comment lists the rules that must always hold.

| File in `include/vibes/` | What it does |
|---|---|
| `detail/bminus_nodes.hpp` | Search in one node, arrays inside nodes, memory for nodes and elements |
| `detail/bminus_tree.hpp` | Search, insert, split, erase and merge, for any kind of leaf |
| `detail/pinned_core.hpp` | Leaves that point to elements, and everything `set` and `map` share |
| `detail/inline_core.hpp` | Leaves that hold keys, everything the fast types share, and lazy iterators |
| `detail/lazy_leaves.hpp` | Leaves that are sorted only when needed, and the sorting network |
| `detail/found.hpp` | What searches return when there are no iterators |
| `set.hpp`, `map.hpp`, `fastset.hpp`, `fastmap.hpp` | The public types, thin on purpose |

<details>
<summary>How a change goes through the code</summary>

1. `seek` walks down and writes the path into a cursor: the node and the child taken at each level.
2. `prepare` gets every node a split could need. Nothing after it can fail, so an exception leaves the container as it was.
3. `insert` or `erase` changes the leaf, then goes up the path as far as needed. It returns whether the path in the cursor is still right.
4. `repair` finds the path again if it isn't.

To store something new in the leaves, write another layout. `inline_layout` is the shortest example.

</details>

<details>
<summary>Why a lazy iterator may look at a leaf that was freed</summary>

An iterator keeps the number of its leaf, not a pointer. Before using it, `seek_nearby` checks that the array still has a node with that number. A leaf that was freed holds no keys, so nothing is found in it.

If the leaf is now used for other keys, that is safe too. Leaves never overlap, so a key that belongs strictly inside a leaf belongs nowhere else. If the key would come first or last in the leaf, and isn't there, the iterator can't be sure and searches from the top.

</details>

<details>
<summary>Building the tests and the benchmark</summary>

```sh
cmake -S tests/ordered -B build -G Ninja && cmake --build build && ctest --test-dir build
```

Add `-DVIBES_SANITIZE=ON` for the sanitizers. The tests replay random operations next to `std::set` and `std::map`, and check every rule of the tree along the way with `tests/ordered/inspect.hpp`.

`bench/ordered/README.md` explains the benchmark.

</details>

<details>
<summary>What is left to do or decide</summary>

- **Other layouts.** 64 keys per node instead of 32 was about as good in a first test of an earlier version: a little better for lookups in large sets, worse for erasing and for old iterators. Implicit layouts, huge pages and prefetching are untested.
- **Building from sorted input** adds keys one by one. Filling leaves directly would be faster.
- **Keys added in descending order** leave half-full leaves.
- **String keys in lazy iterators.** They could keep working if the iterator copied the string, at a price.
- **Only AVX-512 has a vector search.** AVX2 and NEON use the binary search.
- **`multiset` and `multimap`** are not started.
- **Not compared yet** with other B-trees, such as the one in Abseil.

</details>
