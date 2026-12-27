# Sets that know your data

**In short:** Record which keys your program uses, let a tool find their pattern, and get a set built for that pattern. No code changes beyond the type's name.

| | `distset`, `distmap` |
|---|---|
| Good for | Numbers that follow a simple pattern, in sets from about a hundred keys to millions |
| Not for | Text, your own comparison functions, or a handful of keys |
| If the pattern is wrong | Still correct, but can be slower than an ordinary tree |
| Iterators | Lazy ones, like those of [`fastset`](bminus.md#fastset-and-fastmap) |
| Header, in `vibes/` | `distset.hpp`, `distmap.hpp` |

## The idea

**In short:** If you know how keys are spread, you can compute where a key is instead of searching for it.

![A tree reads a node per level, while uniform keys need one multiplication](diagrams/dist-buckets.svg)

- **Uniform keys** are equally likely everywhere between the smallest and the largest. One multiplication turns a key into the number of its bucket.
- **Any other shape** is cut into 32 parts that hold equally many keys. One SIMD comparison finds the part, and then the same multiplication works inside it.
- **Dense whole numbers**, such as ids from 0 to 60,000, need no stored keys at all. One bit per number says whether it is there.
- **A bucket is one cache line** with up to 15 sorted 32-bit keys, or two lines with 64-bit ones. It is compared all at once.

## When keys don't follow the pattern

Nothing breaks. Speed is all that a wrong guess can cost.

- **A full bucket** sends its largest keys to an ordinary [B− tree](bminus.md) on the side. The bucket remembers that, so other searches skip the tree.
- **Too many of those**, and the set looks at the keys it holds now and lays the buckets out again.
- **If that would not help either**, it drops the buckets and becomes just the tree. It tries again only after it has grown a lot.
- **Keys that keep moving in one direction**, such as times in a queue, get spare buckets ahead of them.

## How to use it

![Build with a recorder, run, read the trace, build with the result](diagrams/dist-loop.svg)

Give the containers you care about a name, once:

```cpp
#include <vibes/tuned.hpp>
vibes::tuned_set<"queue", std::pair<int, int>> queue;   // a fastset for now
```

Then record, choose and build again:

```sh
g++ -DVIBES_RECORD app.cpp -o app-recorded
VIBES_TRACE=app.trace ./app-recorded
profile app.trace --header choices.hpp
g++ -include choices.hpp app.cpp -o app
```

Without the flag, nothing is recorded and nothing is slower.

<details>
<summary>What the tool prints</summary>

```
queue: set of i32,i32
  1 containers, 797000 calls, largest 1001 keys, typical 1001
  insert 25% (100% new), erase 25% (100% there), find 0%, bound 0%, begin 50%
  Keys are nearly uniform, moving over time.
  replay     std 6.7 vibes 7.0 fast 7.0 uniform<> 4.7 quantiles<> 6.7  (ns a call)
  -> vibes::dist::uniform<>, 1.48 times the speed of fastset
```

It compares the recorded keys with the simple shapes, but doesn't trust that alone. It replays the recorded calls on every type and picks the fastest. If the tree wins, it says to keep the tree.

</details>

<details>
<summary>Writing the type yourself</summary>

```cpp
vibes::uniform_set<unsigned> ids;                               // range found as it grows
vibes::distset<int, vibes::dist::uniform<0, 100000, 1000>> a;   // range and usual size known
vibes::distset<double, vibes::dist::quantiles<>> b;             // any shape
vibes::dense_map<int, float> c;                                 // whole numbers close together
```

`dense<lo, hi>` sets aside one bit for every number between the two as soon as the first key arrives, so don't give it a huge range.

</details>

## How fast they are

RESULTS

## Where the idea comes from

Computing a position from the key goes back to interpolation search and bucket sort. These papers use it for indexes that learn their data, and shaped this version:

- [ALEX](https://arxiv.org/abs/1905.08898) and [LIPP](https://arxiv.org/abs/2104.05520) keep gaps for new keys next to where a model puts them. Our buckets are fixed cache lines instead, and there is only one level.
- [RadixSpline](https://arxiv.org/abs/2004.14541) and [PLEX](https://arxiv.org/abs/2108.05117) join straight lines into the shape of the data. Ours always uses 32, so that one node of the tree can pick among them.
- [Hist-Tree](https://www.cidrdb.org/cidr2021/papers/cidr2021_paper20.pdf) shows how far simple counting into equal buckets goes.
- [Are Updatable Learned Indexes Ready?](https://www.vldb.org/pvldb/vol15/p3004-wongkham.pdf) measures how such indexes fail when data changes, which is why our benchmarks include wrong and drifting patterns.

Choosing a type by replaying a recording is our addition here. Picking containers from a profile has been studied before as well.

## Working on the code

<details>
<summary>Files, tests and benchmarks</summary>

| File | What is in it |
|---|---|
| `include/vibes/distribution.hpp` | The distributions, and how a key becomes a bucket number |
| `include/vibes/detail/bucket_core.hpp` | The buckets, overflowing, growing and laying out again |
| `include/vibes/detail/dense_core.hpp` | The bitmap for dense whole numbers |
| `include/vibes/detail/rest_tree.hpp` | The tree for keys that don't fit |
| `include/vibes/detail/fitted.hpp` | Iterators and the rest of the interface |
| `include/vibes/record.hpp`, `tuned.hpp` | The recorder, and the types with a name |
| `tools/profile/` | The tool that reads a trace |
| `tests/distribution/` | Random calls replayed against `std::set`, mostly with the wrong distribution, and the whole loop from recording to rebuilding |
| `bench/distribution/` | The measurements above, and more |

```sh
cmake -S tests/distribution -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
```

</details>

<details>
<summary>Rules the code relies on</summary>

- `place()` never decreases as keys grow. So buckets are in order, and walking them gives sorted keys.
- Every key in the tree on the side is larger than every key in its own bucket. A search that ends inside a bucket never has to look at the tree.
- A bucket whose keys once overflowed is marked until it is empty or everything is laid out again.
- If the tree would hold more than half of the keys, there are no buckets.

</details>

<details>
<summary>Limits, and what is left to do</summary>

- Keys are integers, `float`, `double`, or pairs of integers that fit into 64 bits, with `std::less` or `std::greater`. `-0.0` becomes `0.0`, and `NaN` is not allowed.
- If memory runs out while a map with complicated values grows, elements can be lost.
- Each growth copies everything at once, so single insertions into a large set can take long.
- The recorder logs neither `merge` nor `extract`, and iterator steps only as counts.
- Whole shapes are recorded, but not yet how keys follow each other. A set that learns which key usually comes next is not written.

</details>
