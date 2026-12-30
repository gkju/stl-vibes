# Our sets and maps

**In short:** One B-tree with wide nodes, in three versions. The first keeps every promise `std::set` made in C++11. The other two give up promises that few programs use, and get faster for it. A variant of the last one is made for sets that mostly change.

The tree builds on Sergey Slotin's [B− tree](https://en.algorithmica.org/hpc/data-structures/b-tree/) ("B minus tree"), from his book on fast algorithms. It is the default layout for now. Other layouts and cache tuning come later.

| Types | Header | Where keys live | What stays valid when the container changes |
|---|---|---|---|
| `vibes::set`, `vibes::map`, `vibes::multiset`, `vibes::multimap` | `set.hpp`, `map.hpp` | Each in its own place, which never moves | Pointers, references and iterators, as the standard asks |
| `vibes::fastset`, `vibes::fastmap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree | Iterators, but only for small plain keys, and they search again if the key moved far |
| `vibes::fastfastset`, `vibes::fastfastmap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree | Nothing. There are no iterators |
| `vibes::fastwriteset`, `vibes::fastwritemap` | `fastset.hpp`, `fastmap.hpp` | Inside the tree, in any order within a leaf | Nothing, and walking in order moves keys too |
| `vibes::fastbufferset`, `vibes::fastbuffermap` | `fastbuffer.hpp` | The same, and up to 16 changes wait outside the tree | The same |

## The tree

**In short:** Every node has room for 31 keys, so a million keys need only four or five steps instead of about twenty.

![An inner node, a leaf, and a search in one](diagrams/bm-nodes.svg)

- **All keys are in the leaves.** The nodes above only hold copies that show the way, called separators. Separator number `i` is the largest key below child `i`. In the fast versions it can also be a larger key that was removed since, but only if the order can't depend on anything but the keys, as with `std::less` for numbers.
- **Searching a node has no branches.** AVX-512 compares all its keys with yours, and the number of smaller ones is the position. Unused cells hold the largest possible number, so they never count.
- **Children are 32-bit numbers, not pointers.** All nodes of one kind sit in one array, and a child is a place in it.
- **Making room for a key moves all larger ones in the leaf along by one.** For plain keys, prefixes, pointers and values of 4 or 8 bytes, the same few vector instructions do this for any position. `memmove` picks its code by the number of bytes. That number is random here, so the CPU often guesses wrong and loses more time than the move takes. The fast versions close the gap of a removed key in the same way. `set` and `map` keep `memmove` there, because it is faster when a loop removes many keys in order.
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
| Fill one, nanoseconds | 1 | 8.2 | 13.0 | 10.3 |
| Fill one, nanoseconds | 4 | 54 | 54 | 40 |
| Fill one, nanoseconds | 16 | 376 | 268 | 224 |
| Fill one, nanoseconds | 32 | 955 | 555 | 506 |
| Copy one | 1 | 7.5 | 10.1 | 9.2 |
| Copy one | 4 | 32 | 14.8 | 8.9 |
| Copy one | 16 | 261 | 77 | 9.1 |
| Copy one | 32 | 599 | 218 | 24 |
| Look up one key | 1 | 0.9 | 1.8 | 1.4 |
| Look up one key | 4 | 10.0 | 1.9 | 1.5 |
| Look up one key | 16 | 18.7 | 2.0 | 1.6 |
| Look up one key | 32 | 24 | 2.4 | 3.3 |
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

- **An element may use the container it is in** while it is made or erased. A constructor can insert the element it depends on, as in a cache that fills itself.

<details>
<summary>What an element may do to its own container</summary>

Constructors, copies, conversions and allocators may insert, erase, clear, look things up or throw while an insertion runs them. Destructors may do the same while `erase` runs them. The container is then in the state that `std` shows: a new element isn't in it yet, and an erased one is gone already.

- **The element is made first.** Then the container looks at a flag that every change sets, and searches again only if it is set. If the key has been added meanwhile, the new element is dropped, and `insert_or_assign` moves its value over.
- **Memory is kept until the outermost insertion or erasure ends**, even if `clear()` runs in between, because an element under construction is already in it.
- **Numbers, strings, and pairs and vectors of them skip all this.** They can't call back, and their code is as before.
- **Erasing a range takes the elements out one by one** if their destructors could look. That takes up to twice as long as at once, which is about as long as `std` needs.

This is still not allowed: changing the container from a comparator, from a destructor that `clear()` or the container's own destructor runs, or from an element of a container that is being assigned to. An `erase` that removes everything at once, by range or by a key that all elements of a `multimap` share, counts as `clear()`. Swapping the container, moving it away or moving elements into it while one of its elements is being made or erased isn't either, but `m = map()` is. The first three and `erase` of everything break `std::map` too.

</details>

<details>
<summary>What is missing compared with today's standard</summary>

The members are those of C++23, and the code needs a C++20 compiler. GCC 13 is new enough. The [tests of libstdc++ and libc++](https://github.com/gkju/stl-vibes/blob/main/tests/standard/README.md) run on our types, and every failure that is left is listed there.

- **`extract` and `merge` have a price** (C++17). Elements usually share blocks, so a single one can't be handed over. If a program uses node handles with some type, the containers of that type allocate every element by itself, as `std` does. Containers of that type then take more time and memory, and with few elements they are slower to build and copy than `std`'s. Other programs lose nothing. Two kinds of programs have to be built with `-DVIBES_NODE_HANDLES=1`, or `extract` and `merge` can throw `std::logic_error`: those that load plugins at run time, and on macOS and Windows those with global containers that are filled before `main()`.
- It isn't `constexpr` (C++26).
- Keys must be complete types where the container is declared. Mapped types may be incomplete.
- `--end()` takes a few steps down the tree, not constant time. So does finding the next leaf in a bad case.
- Memory of erased elements is used again by the same container, but goes back to the allocator only with `clear()` or the destructor.

It does have the later `contains`, `try_emplace`, `insert_or_assign`, `erase_if` and transparent lookup.

</details>

## `multiset` and `multimap`

**In short:** The same tree. Equal keys simply lie next to each other, across as many nodes as they need.

![A run of equal keys in three leaves, and where the two searches end](diagrams/bm-equal.svg)

- **Equal keys keep the order in which they came.** A new one goes after the others. With a hint, it goes as close as possible before the hint.
- **Separators may be equal too.** The search for the first equal key goes left of every separator with that key, and the search for the end of the run goes right of them. Each ends in the right leaf without trying its neighbours.
- **An iterator finds its place by address**, not by key, so it never confuses equal elements. Erasing one through its iterator compares no keys, however many equal ones there are.
- **`count` adds up whole leaves** and never visits the elements. In `std::multiset` it walks from one element to the next.
- **`find` returns the first equal key.** The standard allows any of them, but programs may have come to rely on the first, which is what GCC's library returns.

### How fast they are

Multisets of 32-bit keys, where each key occurs 4 times. Nanoseconds each, GCC, with 1,024 and 65,536 elements:

| | `std::multiset` | `eastl::multiset` | `vibes::multiset` |
|---|---|---|---|
| Add in random order | 48 / 84 | 48 / 87 | 40 / 51 |
| Find, many separate lookups | 67 / 99 | 69 / 98 | 8.8 / 9.6 |
| Count the elements with a key | 88 / 120 | 130 / 190 | 14 / 16 |
| Walk through all | 6.7 / 12 | 6.4 / 11 | 1.1 / 1.5 |
| Remove all elements with a key, for each element | 45 / 69 | 44 / 67 | 16 / 20 |
| Copy | 27 / 26 | 27 / 26 | 18 / 18 |
| Bytes for each element | 48 / 48 | 48 / 48 | 51 / 36 |

**In tiny containers the gain is small, and some operations lose.** They have the short block described [above](#few-elements) instead of a tree. With 4 elements, all of them are equal here, so `std::multiset` finds the key at its root:

| 4 and 16 elements | `std::multiset` | `eastl::multiset` | `vibes::multiset` |
|---|---|---|---|
| Add in random order | 21 / 32 | 21 / 32 | 25 / 33 |
| Find, many separate lookups | 4.7 / 22 | 5.2 / 21 | 9.5 / 7.5 |
| Look up a key that isn't there | 8.9 / 21 | 9.2 / 21 | 4.9 / 3.4 |
| Count the elements with a key | 14 / 36 | 14 / 40 | 7.9 / 5.6 |
| Copy | 24 / 22 | 24 / 22 | 18 / 12 |
| Walk through all | 1.4 / 2.2 | 1.3 / 2.1 | 0.5 / 0.5 |
| Walk through and erase every third | 3.2 / 5.4 | 3.0 / 4.7 | 1.3 / 1.6 |
| Bytes for each element | 60 / 51 | 60 / 51 | 58 / 49 |

<details>
<summary>More losses, long runs, and how this was measured</summary>

- **With 4 elements**, replacing elements through their iterators takes 1.2 to 1.6 times as long for small keys, `equal_range` up to 2.5 times when all keys are equal, and adding with a hint after `lower_bound` 1.3 to 2.2 times.
- **With 16 elements**, `++` on an iterator saved before many changes takes 1.2 to 1.7 times as long, unless all keys differ. With 16 equal keys, `find` takes up to 1.6 times as long and adding with a hint up to 2.2 times.
- **Adding in ascending order to 4 or 16 elements** takes about 1.5 times as long with Clang. With GCC it is faster than in `std::multiset`.
- **Adding in ascending order** is about even with GCC from 1,024 elements on. With Clang it is about 25% slower than in `std::multiset` at 65,536.
- **Long runs gain most.** Counting 64 equal keys among 65,536 elements takes 32 ns instead of 703, and counting 1,024 equal keys 57 ns instead of 2,169.
- **Walking through equal keys and erasing every third** is only about as fast as in `std::multiset` when all 1,024 keys are equal.
- **Multimaps with small keys** behave like multisets. From 32-bit keys to `double`, with 65,536 elements and GCC, adding takes 58 ns instead of 131 and counting 19 instead of 123. With 4 elements they lose in the same places.
- **Multimaps with strings as keys** (each 4 times) gain less, because a search has to visit elements. With 65,536 elements, adding takes 91 ns instead of 190 and counting 103 instead of 211. They lose in more places:
  - Adding in ascending order at 65,536 elements is 25% slower with GCC and 41% with Clang.
  - With 1,024 elements, each takes 108 bytes instead of 80.
  - With 4 elements, adding takes up to 13% longer. Each element takes 98 bytes instead of 92, and with 16 it takes 89 instead of 83.
- **Measured** on one core of a Ryzen 9 9950X3D under WSL, on 27 and 28 December 2026, with libstdc++ 15.2 and EASTL 3.27.01. Each number is the median of three separate runs. For multisets at most two other cores were busy, for multimaps up to 3.5. The numbers for 4 and 16 elements are from a later run with the short blocks, on a busier machine.
- **Don't rely on the multimaps of 1,024 elements** with different keys or strings. With GCC, most of those numbers differ by more than half between runs. So does about a third of them for strings in a multimap of 4 and for a few multisets of 4 and 16. The columns ending in `_spread` show the largest result divided by the smallest, for every number.
- **Not measured yet:** a million elements, and for multisets all keys equal at 65,536. From 1,024 elements on, nothing was timed again after the short blocks were added.
- **All results** are in [`multi.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/multi.csv).

</details>

<details>
<summary>The other ways we could have done it</summary>

| Idea | Why not |
|---|---|
| One tree entry for each different key, with a list of its elements | Every element pays for the list, even when most keys occur once. Iterators have to know two structures |
| Number the elements, and sort by key and number | More bytes in every node. A hint can ask for a place between two numbers that has none left |
| Keep equal keys in one leaf, with overflow leaves behind it | Long runs turn into linked lists, and finding the middle of one gets slow |

What we do costs nothing when all keys are different: the searches are those of `set`, and so are splitting and merging.

The price is paid by a long run that grows while there are larger keys. Its leaves stay about half full, because new elements always arrive at the end of the run, next to the larger keys. A run of the largest key fills its leaves completely.

</details>

<details>
<summary>Why there is no fast version yet</summary>

`fastset` and its relatives have no addresses to go by: when something changes, they look for a key again. Among equal keys that doesn't say which one was meant.

- **`fastfastset`** needs little. Adding, counting and `for_each` need no second search. `erase_if` does, when it empties a leaf in the middle of a run, so it would have to find its way back without the key.
- **`fastset`** also needs a new promise for its iterators. They could count how many equal keys come before theirs, which goes wrong when one of those is erased, or give up after every change, as they do for strings.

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
- **Unlike in `std`, `++` and `--` may call the comparator**, on keys already visited too. So don't free or change what it reads during a loop over iterators: `for (auto* p : s) delete p;` is only safe if the comparator doesn't follow the pointer. Use `for_each` for that, which never compares while it walks.
- **`*it` is a value, not a reference.** `&*it` doesn't compile, because the key may move at any time.
- **`fastmap` gives `pair<const Key&, T&>`**, so `it->second = 5` works. Both references last until the next change.
- **Hints are accepted but not used**, for instance in `emplace_hint`. They are there so that code written for `std::set` and `std::map` compiles.
- **Keys and values must be movable without exceptions**, since the tree moves them around.
- **Keys and values must not use the container they are in** from their constructors, destructors or conversions. A constructor that inserts into the same `fastmap` damages it. This holds for all the fast versions. `vibes::set` and `vibes::map` allow it.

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
| **Two threads that only read can clash** | `for_each`, `lower_bound`, `upper_bound`, `first`, `last` and `==` may sort leaves, even in a `const` set. So can copying a map whose values are not plain data | Call `sort_leaves()` once after the last change. Then any number of threads can read. `contains` and `find` never sort, except `contains` with a key of another type |
| **Reading can move keys** | The same functions change where keys lie in a leaf | Don't keep what `find` or `lower_bound` returned across them. Passing it straight on is fine, as in `s.upper_bound(*s.find(k))` |

It needs AVX-512 and numbers or pointers of 4 or 8 bytes with `std::less` or `std::greater`. With other keys, such as strings, it is the same as `fastfastset`.

A million random 32-bit keys, GCC, nanoseconds each. A short walk searches for a key and reads 10 keys from there. These are the medians of three rounds in [`write-heavy.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/write-heavy.csv), and other work ran on the machine:

| | `std::set` | `fastfastset` | `fastwriteset` |
|---|---|---|---|
| Add in random order | 292 | 29 | 28 |
| Add or remove one | 457 | 29 | 27 |
| The same, with 5% short walks | 500 | 30 | 32 |
| Two thirds changes, one third short walks | 822 | 41 | 54 |
| 82% short walks | 1,448 | 57 | 58 |
| Is it there, many separate lookups | 607 | 19 | 18 |
| `lower_bound` | 580 | 17 | 22 |
| Walk through all, for the first time | 116 | 0.7 | 1.0 |
| Walk through all again | 104 | 0.9 | 0.5 |
| Walk through all after many random changes | 100 | 0.8 | 1.5 |

**It pays off only when nearly all calls are changes.** `fastfastset` now moves its keys with a few vector instructions, so most of the difference is gone. The clearest gain is in small sets: with 1,024 keys, adding or removing one takes 6.2 ns against 8.6. With 5% short walks the two are equal, and with 65,536 keys they are equal even without walks.

<details>
<summary>With 16 million keys, too many for the L3 cache</summary>

Each call mostly waits for the memory, and unsorted leaves don't make that shorter. GCC, 32-bit keys, nanoseconds each, mean of two runs:

| | `fastfastset` | `fastwriteset` |
|---|---|---|
| Add in random order | 118 | 109 |
| Add or remove one | 156 | 184 |
| The same, with 5% short walks | 151 | 162 |
| Two thirds changes, one third short walks | 174 | 232 |
| Is it there, many separate lookups | 129 | 125 |
| `lower_bound` | 131 | 261 |
| Walk through all again | 2.6 | 1.7 |
| Walk through all after many random changes | 2.6 | 4.6 |

In the other benchmark, below, changing one took 151 and 140. So there is no clear winner for changes.

</details>

<details>
<summary>Where it loses to <code>fastfastset</code></summary>

GCC, nanoseconds each, `fastfastset` → `fastwriteset`:

| Case | Result |
|---|---|
| Taking out the first key and adding one, 16 keys | 20 → 35, because each `first` sorts the leaf again. With 65,536 keys 33 → 46 |
| `lower_bound` | 3.7 → 7.1 with 16 keys, 17 → 22 with a million, and 131 → 261 with 16 million |
| First walk with 16 or 1,024 keys, for each key | 0.3 → 0.5 and 0.6 → 0.9 |
| 32-bit keys with 64-bit values, walking after many changes, a million keys | 1.3 → 4.1 |
| Two thirds changes, one third short walks | 17 → 24 with 1,024 keys, 22 → 35 with 65,536, and 18 → 30 in a map with 1,024 |
| 64-bit keys, lookups | 5.1 → 8.4 with 16 keys, 12 → 15 with 65,536 |
| Adding 16 keys in ascending order, for each | 11 → 13, and 14 → 22 in the map |
| Memory with 16 keys, for each | About 8 bytes more, and 24 more in the map. From 1,024 keys on it needs 12 to 16% less |

</details>

<details>
<summary>What else was tried</summary>

- **Sorting a copy on every walk** keeps reads free of writes. In a prototype it was as fast while few of the calls were short walks, and up to twice as slow when most were.
- **A small buffer of waiting changes in front of the tree** pays off in large sets, and has types of its own: `fastbufferset` and `fastbuffermap`, below.

</details>

## `fastbufferset` and `fastbuffermap`

**In short:** `fastwriteset` with a buffer for 16 changes, for sets too large for the inner caches. Changing such a set mostly means waiting for the memory. Here 16 changes wait for it at the same time.

```cpp
vibes::fastbufferset<int> s;
s.only_insert(3);      // no answer, so it can wait
s.only_erase(4);
s.contains(3);         // true, also while the change waits
s.size();              // makes all waiting changes first
```

`only_insert` and `only_erase` don't say whether they changed anything. That is why they can wait. The buffer works like a conveyor belt:

1. A new change searches down to the parent of its leaf and asks the memory for that node.
2. Eight changes later it picks the leaf and asks for that.
3. Another eight changes later it is made, and the leaf is already in the cache.

So each call does the work of one change, and none has to do 16 at once. By then the tree may look different, so the leaf is checked first. It is the right one if it holds the key, or keys on both sides of it. Otherwise the change searches again from the top.

| Function | With changes waiting |
|---|---|
| `contains` | Looks at the buffer first, then in the tree. Doesn't disturb what waits |
| `insert`, `erase`, `find`, `try_emplace`, `insert_or_assign`, `at`, `[]` | Make all waiting changes only if one of them is to the same key |
| `size`, `empty`, walks, bounds, `first`, `last`, `==`, copying, `erase_if`, `sort_leaves` | Make all waiting changes first |
| `settle` | Does only that |

`size()` is exact. It can't be counted earlier, because nobody knows yet whether a waiting key is already there. Right after a change it takes about 100 ns, and otherwise it is as cheap as before.

The two rules of `fastwriteset` hold here too, and one more: **everything but `contains` may write to a `const` set.** So `find` can end an earlier result as well: before `s.for_each(*s.find(a), *s.find(b), f)`, call `s.settle()`. After `sort_leaves()` nothing waits, and any number of threads can read until the next change. With keys that `fastwriteset` can't speed up, such as strings, nothing waits and each change is made at once.

The buffer is part of the type. `fastwriteset` has no check for it, and compiles to the same machine code as before.

Random 32-bit keys, GCC, nanoseconds for each call. An earlier version of this page gave larger shares of lookups and walks. The times are the same, but each change makes two calls, which the shares did not count:

| | Keys | `std::set` | `fastfastset` | `fastwriteset` | `fastbufferset` |
|---|---|---|---|---|---|
| Only changes | 1,024 | 41 | 9.4 | 6.1 | 8.9 |
| | 16,384 | 73 | 13 | 8.8 | 9.5 |
| | 65,536 | 118 | 13 | 12 | 11 |
| | 262,144 | 208 | 16 | 15 | 12 |
| | a million | 512 | 29 | 23 | 17 |
| | 4 million | | 83 | 77 | 27 |
| | 16 million | | 151 | 140 | 40 |
| Two thirds changes, one third `contains` | 65,536 | 130 | 13 | 15 | 12 |
| | a million | 583 | 27 | 26 | 19 |
| | 16 million | | 139 | 124 | 63 |
| 18% changes, 82% `contains` | a million | 660 | 20 | 25 | 17 |
| | 4 million | | 60 | 61 | 70 |
| | 16 million | | 114 | 112 | 83 |
| 5% short walks | 65,536 | 150 | 15 | 18 | 18 |
| | a million | 616 | 32 | 31 | 25 |
| | 16 million | | 163 | 162 | 59 |
| One third short walks | a million | 1,071 | 41 | 55 | 56 |
| | 16 million | | 194 | 283 | 169 |
| `contains` with a full buffer | a million | 752 | 13 | 13 | 14 |

A million other keys, only changes:

| | `std` | `fastfastset` | `fastwriteset` | `fastbufferset` |
|---|---|---|---|---|
| 64-bit keys | 477 | 66 | 53 | 24 |
| Map with 32-bit keys and 64-bit values | 500 | 46 | 37 | 32 |
| 32-bit keys, Clang | 464 | 29 | 25 | 15 |

**From which size is each worth it?**

- **`fastbufferset`: from about 65,000 keys**, when most calls are changes. There it takes 17 to 36% less time than `fastfastset`, and the lead grows with the size: about 40% less with a million 32-bit keys, and 3.8 times as fast with 16 million. With 64-bit keys and in the map it is ahead from about 16,000 keys. When 5% of the calls are short walks, it needs a million keys.
- **`fastwriteset`: with about 1,000 to 16,000 keys, when nearly all calls are changes.** It then saves up to a third. With a million keys it is about 20%, and beyond that there is little or nothing left. Once 5% of the calls are short walks, `fastfastset` is about as fast or faster with 32-bit keys.

One call at a time, with a million keys. These include the wait for the memory, which calls in a row partly hide:

| | `std::set` | `fastfastset` | `fastwriteset` | `fastbufferset` |
|---|---|---|---|---|
| Change, median | 500 | 50 | 40 | 30 |
| Change, 99% are faster than | 840 | 100 | 60 | 50 |
| Change, slowest of a million | 1,450 | 26,300 | 530 | 1,140 |
| Slowest `insert` while the set grows | 1,220 | 208,000 | 135,000 | 141,000 |
| `size()` soon after a change, median | 10 | 10 | 10 | 100 |
| `size()` soon after a change, 99% are faster than | 10 | 10 | 10 | 210 |

The slowest inserts are the ones that move the whole tree to a larger block of memory. The buffer doesn't change that.

<details>
<summary>Where it loses to <code>fastwriteset</code></summary>

GCC, nanoseconds each, `fastwriteset` → `fastbufferset`:

| Case | Result |
|---|---|
| Small sets, which are in the cache anyway | Changes 7.6 → 8.8 with 16 keys and 6.1 → 8.9 with 1,024 |
| Adding keys in ascending order | 1.5 to 2.1 times as slow: 9.5 → 19 with 65,536 keys, 12 → 25 with a million. A key after all others is never between two in its leaf, so it always searches again |
| Short walks between changes, up to 1,024 keys | 11 → 15 when 5% of the calls are walks, 25 → 32 when a third are |
| `contains`, also with an empty buffer | 0.2 to 0.5 more up to 65,536 keys. With 64-bit keys, 12 → 14 with 65,536 |
| Map with 64-bit values, `contains`, a million | 16 → 17 |
| 82% `contains`, 4 million keys | 61 → 70 |
| `size()` after every 18th change, 1,024 keys | 6.0 → 11 |

`insert` and `erase` with an answer don't use the buffer, so they gain nothing.

</details>

<details>
<summary>What else was tried</summary>

- **32 waiting changes instead of 16** were no faster.
- **A buffer of 64 keys that empties all at once** was 1.4 times as fast as the conveyor belt in a prototype with 16 million keys. But one call in 64 then took over a microsecond, even with a million keys.

</details>

## How fast they are

**In short:** For a million numbers, the fast versions answer many separate lookups about 30 times as fast as `std::set`, and `vibes::set` 27 times. When each lookup has to wait for the last, they gain much less. Small sets gain less, and a few operations on them are slower than with `std::set`.

A million random 32-bit keys in a set, GCC, nanoseconds each:

| | `std::set` | `eastl::set` | `vibes::set` | `fastset` | `fastfastset` |
|---|---|---|---|---|---|
| Add in random order | 288 | 270 | 63 | 41 | 42 |
| Is it there, many separate lookups | 601 | 603 | 22 | 20 | 19 |
| Walk through all | 106 | 99 | 11 | 2.8 | 0.9 |
| Search and walk 100 keys | 10,180 | 10,040 | 1,231 | 495 | 285 |
| Remove one, add one (each) | 524 | 612 | 127 | 72 | 65 |
| Bytes for each key | 48 | 48 | 35 | 8 | 8 |

These numbers are from before the leaves moved their keys with vector instructions. In a [later run](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/write-heavy.csv), adding in random order took 27 to 30% less in the fast versions, and removing one and adding one 35 to 46% less. `vibes::set` has not been timed again at this size.

The CPU can work on several separate lookups at once if it doesn't have to guess the way down the tree. That is why lookups that wait for each other gain much less than the second row.

<details>
<summary>Where they lose</summary>

| Case | Result |
|---|---|
| Iterators used after changes, in small and medium sets | See the next box |
| Many small sets of intervals, each asked for its neighbours | In one test program `fastset` ran at about 0.8 times the speed of `std::set` with GCC, and 0.7 with Clang |
| Exactly one element | Filling `vibes::set` takes 1.3 to 1.8 times as long as `std::set`, and it uses 1.2 to 1.6 times as much memory |
| 49 to about 128 elements in `set` and `map` | They take 1.2 to 1.9 times the memory of `std::set`, because the first blocks stay when the tree is made |
| Adding 16 numbers in ascending order, for each | `std::set` 9 ns, `fastset` 6, `vibes::set` 16 |
| Copying thousands of sets of 16 numbers at once, for each number | `std::set` 9 ns, `vibes::set` 12, `fastset` 16 to 18. If a few hundred sets are copied into memory that was just freed, `vibes::set` is 3 times and `fastset` 29 times as fast as `std::set` |
| 32-byte keys with their own comparison | With 65,536 keys, adding is 14 to 29% slower than `std::set`. With 16 or 1,024, lookups are about the same |
| Strings that all start with the same 8 letters, such as `chromosome_7` | The tree has to compare whole strings. With one key it is as fast as `std::set`. With 4 keys a lookup takes 9 ns, `std::set` 7. With 16 it is 27 against 11, and with 100 about 50 against 22 (GCC) |
| Exactly one number in a set | A lookup takes 1.4 to 1.8 ns, `std::set` 0.9 to 1.4. From two numbers on `std::set` is slower |
| Strings, taking out the first key over and over | `fastset` takes up to 2.5 times as long as the standard one, because the rest of the leaf moves each time |
| `++` on a `fastmap` iterator after a change | 1.2 to 1.6 times as long as before the short blocks, at every size from 16 to 65,536: 12 to 17 ns instead of 8 to 13 |
| Small sorted arrays (`eastl::vector_set`) | With 16 numbers they add about as fast as `fastset` and use 8 bytes for each |
| Walking a sorted array | More than 4 times faster than `fastfastset`. But adding gets slow: 371 ns with 65,536 keys, where `std::set` needs 90 |

</details>

<details>
<summary>Iterators after a change</summary>

Nanoseconds each, GCC. The first number is for 32-bit keys, the second for keys of two 32-bit numbers with their own comparison.

| | Keys | `std::set` | `eastl::set` | `vibes::set` | `fastset` |
|---|---|---|---|---|---|
| `++` after one other key was added | 16 | 16 / 15 | 16 / 16 | 24 / 24 | 13 / 25 |
| | 1,024 | 18 / 18 | 19 / 19 | 4.4 / 5.0 | 9.1 / 9.9 |
| | 65,536 | 19 / 18 | 20 / 20 | 4.3 / 4.5 | 8.3 / 11 |
| | 1,048,576 | 55 / 55 | 62 / 64 | 35 / 34 | 41 / 55 |
| `++` on an iterator saved before many changes | 16 | 17 / 18 | 19 / 19 | 32 / 34 | 24 / 47 |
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
- The rows with 16 keys are in [`iterators-small-gcc.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/iterators-small-gcc.csv), measured after sets of few keys got their own form. The others are in [`iterators-gcc.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/iterators-gcc.csv), from before it. Both have maps too.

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

Very small sets of short strings are common too, such as the names of the chromosomes in a file. If there is only one name, `chr1`, a lookup takes about 2 ns in `std::set` and in all three of ours. With 16 names it is 12 ns in `std::set` and 3 in ours. The first 8 letters are read with one or two plain loads. Copying a short string to a buffer and reading it back as one number took 13 ns longer, because the CPU can't pass several small writes on to one larger read.

</details>

<details>
<summary>Maps, Clang, and how this was measured</summary>

- **Maps** from 32-bit keys to 64-bit values behave like sets. With a million entries, adding takes 371 ns in `std::map`, 73 in `vibes::map` and 67 in `fastmap`.
- **Clang 21** gives similar numbers for our types. The big difference is that its `std::set` answers separate lookups in 233 ns instead of 601, so the gain there is 10 to 12 times, not about 30.
- **An arena alone doesn't explain it.** `std::set` with a simple arena allocator adds random keys in 219 ns instead of 288, and looks them up only slightly faster.
- **Measured** on one core of a Ryzen 9 9950X3D under WSL with 96 MB of L3 cache, on 27 December 2026. Each number is the median of three separate runs, taken while the rest of the machine was nearly idle. Those with 16 million keys are the mean of two runs. Some of the fast lookup times at a million keys vary by more than 30% between runs.
- **All results**, with more sizes and key types, are in [`bench/ordered/results`](https://github.com/gkju/stl-vibes/tree/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results).
- Both are compared as they come: `std::set` from libstdc++ 15.2 with the normal `malloc`, and EASTL 3.27.01.

</details>

## Working on it

**In short:** Read `detail/bminus_tree.hpp` first. It is the whole tree, and its top comment lists the rules that must always hold.

| File in `include/vibes/` | What it does |
|---|---|
| `detail/bminus_nodes.hpp` | Search in one node, arrays inside nodes, memory for nodes and elements |
| `detail/bminus_tree.hpp` | Search, insert, split, erase and merge, for any kind of leaf |
| `detail/pinned_core.hpp` | Leaves that point to elements, and everything `set`, `map`, `multiset` and `multimap` share |
| `detail/inline_core.hpp` | Leaves that hold keys, everything the fast types share, and lazy iterators |
| `detail/lazy_leaves.hpp` | Leaves that are sorted only when needed, and the sorting network |
| `fastbuffer.hpp` | The buffer of waiting changes, and the types that have one |
| `detail/found.hpp` | What searches return when there are no iterators |
| `set.hpp`, `map.hpp`, `fastset.hpp`, `fastmap.hpp` | The public types, thin on purpose |

<details>
<summary>How a change goes through the code</summary>

1. `seek` walks down and writes the path into a cursor: the node and the child taken at each level.
2. `prepare` gets every node a split could need. Nothing after it can fail, so an exception leaves the container as it was.
3. `insert` or `erase` changes the leaf, then goes up the path as far as needed. It returns whether the path in the cursor is still right.
4. `repair` finds the path again if it isn't.

In `set` and `map`, an element that could change the container is made between steps 1 and 2, under a `watch`, and step 1 is repeated if it did.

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

Add `-DVIBES_SANITIZE=ON` for the sanitizers. The tests replay random operations next to the `std::` containers, and check every rule of the tree along the way with `tests/ordered/inspect.hpp`.

`bench/ordered/README.md` explains the benchmark.

</details>

<details>
<summary>What is left to do or decide</summary>

- **Other layouts.** 64 keys per node instead of 32 was about as good in a first test of an earlier version: a little better for lookups in large sets, worse for erasing and for old iterators. Implicit layouts, huge pages and prefetching are untested.
- **Building from sorted input** adds keys one by one. Filling leaves directly would be faster.
- **Keys added in descending order** leave half-full leaves.
- **String keys in lazy iterators.** They could keep working if the iterator copied the string, at a price.
- **Only AVX-512 has a vector search.** AVX2 and NEON use the binary search.
- **Fast versions of `multiset` and `multimap`.** The section on those two says what they need.
- **Not compared yet** with other B-trees, such as the one in Abseil.

</details>
