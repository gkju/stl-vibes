# Sorted containers

## `std::map` and `std::set`

**In short:** A red-black tree in which every element is its own heap allocation. `multimap` and `multiset` work the same way.

![A red-black tree and what one node holds](diagrams/tree.svg)

- **Red-black** is a colouring rule that keeps the tree from getting lopsided. The longest path is at most about twice the shortest.
- **Finding something takes about log n steps**, roughly 20 for a million elements. Each step can be a cache miss, because nodes are scattered around the heap.
- **Pointers to elements stay valid** when others are added or removed.
- **An `int` costs 40 bytes** with GCC and 32 with Clang, before the heap's own overhead.

<details>
<summary>What the map object itself holds</summary>

- **GCC**, 48 bytes: a dummy node that points to the root, the smallest and the largest element, plus the size and the comparison.
- **Clang**, 24 bytes: the smallest element, the root and the size.
- **MSVC** allocates its dummy node on the heap, so even an empty map allocates.

</details>

<details>
<summary>Why not a B-tree?</summary>

A B-tree keeps many elements in each node, which causes far fewer cache misses. But inserting shifts neighbours around, and the standard promises that pointers to map elements stay valid. No conforming `std::map` can store elements that way.

</details>

**Ours:** Not started. Because of that promise, a faster layout would have to be a separate type or `flat_map`.

## `std::flat_map` and `std::flat_set`

**In short:** Sorted arrays. `flat_map` keeps keys in one vector and values in another, and finds things by binary search.

![Two sorted arrays and an insert in the middle](diagrams/flat.svg)

- **Lookups are kind to the cache**, because keys sit side by side with no pointers between them.
- **Inserting in the middle is slow.** Everything after it moves along by one.
- **Best when** you fill it once and read it often.

<details>
<summary>Adding many elements at once</summary>

Adding a whole range appends it, sorts the new part, merges it with the old part and drops duplicates. That is far cheaper than inserting one at a time.

These types are new in C++23. GCC 15, Clang 21 and MSVC all have them.

</details>

**Ours:** Not started. The roadmap picks lookups as the best fit for tuning to real data, and a search here reads one plain array of keys.
