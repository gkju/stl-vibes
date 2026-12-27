# Lists, queues and blocks

## `std::deque`

**In short:** Many small blocks of the same size, plus a table that points to them. That makes it cheap to add at both ends.

![A deque is a table of pointers to blocks](diagrams/deque.svg)

- **Adding at either end never moves existing elements.** Only the table is ever reallocated.
- **`d[i]` takes two steps:** find the block, then the slot inside it. That is slower than a vector.
- **The block size varies a lot** between libraries, which makes the same code behave differently.

<details>
<summary>Block sizes and empty deques</summary>

| | GCC | Clang | MSVC |
|---|---|---|---|
| Block size | 512 bytes | 4096 bytes | 16 bytes |
| Ints in a block | 128 | 1024 | 4 |
| Size of the object | 80 bytes | 48 bytes | not measured |
| Heap memory when empty | 576 bytes | none | not measured |

With MSVC, any element larger than 8 bytes gets a block of its own, so a `deque` of strings allocates once per string.

Used as a queue, GCC frees a block each time one empties and allocates another at the far end. Clang keeps a spare block and reuses it.

</details>

**Ours:** Not started.

## `std::list` and `std::forward_list`

**In short:** Every element is its own heap allocation, linked to its neighbours.

![Nodes in a list and a forward_list](diagrams/lists.svg)

- **Inserting and removing never moves anything**, so pointers to other elements stay valid.
- **Walking through a list is slow.** Each step follows a pointer to somewhere else in memory.
- **The links cost more than the data.** An `int` in a `list` takes a 24-byte node, and `forward_list` takes 16.
- `forward_list` is a single pointer and has no `size()`, because it would have to count.

<details>
<summary>How a list is sorted</summary>

`list::sort` is a merge sort that relinks the nodes and never moves the values. GCC builds up sorted runs of 1, 2, 4, 8 and so on. Clang splits the list in half and works down.

</details>

**Ours:** Not started. There is little for SIMD to do here, so it comes late in the roadmap.

## `std::hive`

**In short:** Blocks of elements with holes. Erasing leaves a hole, and a second row of numbers says how far to jump over it.

![A hive block with erased slots](diagrams/hive.svg)

- **Elements never move**, so pointers stay valid until that element is erased.
- **Iterating skips a whole run of holes in one jump**, however long the run is.
- **Order is not kept.** A new element goes into any free hole.
- It suits things that come and go a lot, such as objects in a game.

It is part of the C++26 draft, and no major standard library had it in December 2026. This describes [plf::hive](https://github.com/mattreecebentley/plf_hive), written by the author of the proposal.

**Ours:** Not started.

## `std::stack` and `std::queue`

**In short:** Not containers of their own. Each wraps a `deque` and hides everything except the ends.

With GCC even an empty `stack` allocates 576 bytes, because an empty `deque` does. `std::stack<int, std::vector<int>>` avoids that.

**Ours:** Not started.

## `std::priority_queue`

**In short:** A vector arranged so that the largest element is always first. This arrangement is called a binary heap.

![A heap as a tree and as an array](diagrams/heap.svg)

- **Push** puts the new value at the end and swaps it upwards until its parent is larger.
- **Pop** takes the top, moves the hole down to the bottom, and fills it with the last element.
- Both take about log n steps. With a million elements, a pop makes about 20 comparisons.

**Ours:** No replacement yet. The separate `codex-eda` research branch has experimental queues for shortest-path search, where keys only ever go up. They do not follow the standard interface.

<details>
<summary>The experimental queues</summary>

| Queue | Idea |
|---|---|
| Four-way heap | Four children per node, so the tree is half as tall |
| Radix heap | Groups keys by the highest bit in which they differ from the last one removed |
| Window | One bucket per upcoming key, a bitmap to skip empty buckets, and a normal heap for keys too far away |
| Adaptive window | Watches the first 1,024 keys, then picks the window size |

On the terrain graph the window queue made Dijkstra's algorithm 2.3 to 2.8 times faster than a binary heap. With a window trained on the wrong scale it was slower than the heap. Details are in the [report](https://github.com/gkju/stl-vibes/blob/codex-eda/REPORT.md).

</details>
