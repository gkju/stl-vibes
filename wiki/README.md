# How the standard library works inside

What `std::string`, `std::set`, `std::sort` and the rest actually do, in plain words. Then what our own version does.

![Bytes used to store one int in each container](diagrams/one-int.svg)

In every diagram, amber is your data, blue is a pointer, grey is bookkeeping and dashed is unused space.

## Everything in one line each

| Type | How it usually works | Ours |
|---|---|---|
| [`string`](string.md) | Short text lives inside the object, longer text on the heap | The standard one, with searches written with AVX-512 |
| [`vector`](vector.md) | One heap array that doubles when it is full | Written, same design |
| [`vector<bool>`](vector.md#stdvectorbool) | Packed, one bit per value | Written, plain bools instead |
| [`inplace_vector`](vector.md#stdinplace_vector) | A fixed-size array inside the object, no heap | Not started |
| [`deque`](sequences.md#stddeque) | Fixed-size blocks and a table that points to them | Not started |
| [`list`, `forward_list`](sequences.md#stdlist-and-stdforward_list) | One heap node per element, linked together | Not started |
| [`hive`](sequences.md#stdhive) | Growing blocks with a map of erased slots to jump over | Not started |
| [`stack`, `queue`](sequences.md#stdstack-and-stdqueue) | A thin wrapper around a `deque` | Not started |
| [`priority_queue`](sequences.md#stdpriority_queue) | A binary heap inside a `vector` | Research only |
| [`map`, `set`](ordered.md) | A red-black tree, one heap node per element | Written, three versions on one [B-tree](bminus.md) |
| [`distset`, `distmap`](profiled-sets.md), not in the standard | – | Written. Computes where a key is from how your keys are spread, which pogo++ learns from a recording |
| [`flat_map`, `flat_set`](ordered.md#stdflat_map-and-stdflat_set) | Sorted arrays | Not started |
| [`unordered_map`, `unordered_set`](unordered.md) | Buckets pointing into one linked list of heap nodes | Written, three versions on one [open-addressing table](our-hash-tables.md) |
| [`sort`](algorithms.md#sorting) | Quicksort, with insertion sort and heap sort as helpers | First version written with AVX-512, starting from [vqsort](vqsort.md) |
| [`find`, `count`, `remove`](algorithms.md#searching-counting-and-filtering) and friends | Plain loops, sometimes a C library call | Written with AVX-512 |
| [`bitset`](text-and-bits.md#stdbitset) | An array of 64-bit words | Not started |
| [`to_chars`, `from_chars`](text-and-bits.md#stdto_chars-and-stdfrom_chars) | Digit tables and exact float algorithms | We use the standard ones, also inside quicker versions of `stoi`, `stod` and `>>` |
| [`shared_ptr`, `function`, `any`, `variant`](vocabulary.md) | Small tricks to avoid heap allocations | We use the standard ones |

## Where this comes from

- **GCC** means libstdc++ from GCC 15.2. **Clang** means libc++ from LLVM 21.1.8. Sizes and allocations were measured by compiling and running a small program on 64-bit Linux.
- **MSVC** means Microsoft's STL, read from its source in December 2026. It was not run.
- **Ours** describes the `vibes` headers as they were on 26 December 2026. The [sets and maps](bminus.md), the [hash tables](our-hash-tables.md) and [sorting](algorithms.md#sorting) were added to this repository on 27 December 2026. The rest is still changing and is not here yet.
- The order we plan to build things in is in the [roadmap](https://github.com/gkju/stl-vibes/blob/main/ROADMAP.md), and progress by C++ version is in the [conformance tracker](https://github.com/gkju/stl-vibes/blob/main/conformance/README.md).

<details>
<summary>How to edit this wiki</summary>

The Markdown pages are the source. `index.html` is the same content as one page, made for reading. After an edit, run:

```sh
pip install markdown-it-py
python wiki/build.py
```

This redraws the diagrams from `diagrams.py` and rebuilds `index.html`. When one of our components changes, update its **Ours** paragraph and the table above.

</details>
