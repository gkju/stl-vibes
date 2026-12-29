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

**Ours:** `vibes::priority_queue` is a heap in which every node holds 16 or 32 sorted elements instead of one. It has three parts:

- **The front:** up to 32 or 64 sorted elements, the next ones to leave. `top` and `pop` only look here.
- **The waiting room:** new elements that don't belong in the front yet, in any order. When there are enough for a node, they are sorted and join the heap.
- **The heap:** no element of a node leaves before an element of its parent. When the front is empty, it takes the whole root. The next new node fills the gap at the top: the gap moves down the heap, and on every level one vector merge of the two children fills it. If no new node is ready in time, the last node of the heap goes there.

So 16 or 32 pops share one trip down the heap, and the trip never has to guess which child is larger. `std` makes one trip per pop, with a guess on every level.

It works for numbers, pointers, and pairs, tuples and arrays of them, of up to 128 bits. Each element is turned into one unsigned number that sorts the same way, and back when it leaves. With your own comparison, nobody can look into it, so the queue is `std::priority_queue` itself.

If one member of your type decides, `vibes::by<&event::time>` names it. The heap then holds only that key and the place where the element waits, so large elements never move. Small elements of 16 bytes, such as a distance and a vertex, travel with their key.

```cpp
struct event { double time; int source; std::string note; };
// The event with the smallest time leaves first.
vibes::priority_queue<event, std::vector<event>, vibes::by<&event::time, std::greater<>>> queue;
```

`vibes::by` also works in `std::priority_queue`. Events at the same time may leave in another order there, which the standard allows.

<details>
<summary>What we tried and left out</summary>

Nanoseconds to pop one element and push a later one, for 64-bit numbers, on a cloud Xeon with GCC 14. The number of elements stays the same.

| Queue | 4 | 64 | 16,384 | 1,048,576 |
|---|--:|--:|--:|--:|
| `std::priority_queue` | 11 | 37 | 89 | 168 |
| **Heap of sorted runs, ours** | 7 | 9 | 19 | 29 |
| Fibonacci-like heap whose nodes are sorted vectors | 8 | 15 | 32 | 96 |
| Eight children per node, compared with one vector instruction | 22 | 31 | 65 | 103 |
| Our B-tree, with the first element kept aside | 27 | 44 | 58 | 156 |

- **The Fibonacci-like heap** also has the front and the waiting room, which is why it is quick while small. Its pops follow pointers and merge many trees.
- **Eight children** make the heap a third as tall, but there is still one trip per pop, and every level waits for the one above it.
- **The B-tree** gives away its first element cheaply, but every push searches the tree.
- **Any comparison, with fewer branches:** 1.2 to 1.8 times as fast as `std` for random elements in medium queues, but up to 2 times slower when they come in order, which a processor learns to predict. So we left it out.
- **Elements over 64 bits, exchanged by minimum and maximum:** 2 to 5% slower on average on the Xeon. Other processors may prefer it, so [variants.cpp](../bench/queue/variants.cpp) still times it.

**Why AVX-512?** The same design with AVX2 took 1.14 times as long on average with Clang and 1.43 times with GCC. With plain loops it took twice as long, and `std::priority_queue` 2.3 to 2.6 times.

</details>

Before that, we tried some experimental queues for shortest-path search, where keys only ever go up. They do not follow the standard interface and are not part of the library.

<details>
<summary>The experimental queues</summary>

| Queue | Idea |
|---|---|
| Four-way heap | Four children per node, so the tree is half as tall |
| Radix heap | Groups keys by the highest bit in which they differ from the last one removed |
| Window | One bucket per upcoming key, a bitmap to skip empty buckets, and a normal heap for keys too far away |
| Adaptive window | Watches the first 1,024 keys, then picks the window size |

In that experiment the window queue made Dijkstra's algorithm faster than a binary heap on a terrain graph. With a window trained on the wrong scale it was slower than the heap.

</details>
