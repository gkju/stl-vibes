# Sets that know your data

**In short:** Record which keys your program uses, let a tool find their pattern, and get a set built for that pattern. No code changes beyond the type's name.

Picking data structures from a recorded profile is what we call **pogo++**. The compiler's profile-guided optimisation (PGO) does the same for code, and you can use both.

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

Nothing breaks. Speed is all that a wrong guess can cost. The one key that must stay out is `NaN`, which has no place in an order and can hide other keys.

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

A name stands for one choice, so use it for one type of key. Then let pogo++ record, choose and build again:

```sh
g++ -DVIBES_RECORD app.cpp -o app-recorded
VIBES_TRACE=app.trace ./app-recorded
profile app.trace --header choices.hpp
g++ -include choices.hpp app.cpp -o app
```

Without the flag, nothing is recorded and nothing is slower.

`profile app.trace --json choices.json` writes the same findings for other tools: for each container its place in the source, what was called, the time of every type and the pick.

If nothing in the recording depends on the order of the keys, the tool also times our hash containers and says when one is faster. One run can't prove that the order never matters, so check the program before you switch.

<details>
<summary>What pogo++ prints</summary>

```
queue: set of i32,i32
  1 containers, 797000 calls, largest 1001 keys, typical 1001
  insert 25% (100% new), erase 25% (100% there), find 0%, bound 0%, begin 50%
  Keys are nearly uniform, moving over time.
  replay     std 6.7 vibes 7.0 fast 7.0 uniform<> 4.7 quantiles<> 6.7  (ns a call)
  -> vibes::dist::uniform<>, 1.48 times the speed of the faster tree
```

It compares the recorded keys with the simple shapes, but doesn't trust that alone. It replays the recorded calls on every type and picks the fastest. A fitted type has to be at least 10% faster than both `vibes::set` and `fastset`. If none is, the tool says to keep the tree, and which of the two was faster.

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

## How fast the fitted sets are

**In short:** With uniform keys, finding one is up to 4 times as fast as in `fastset`, and inserting twice as fast. Dense whole numbers gain more, a bell curve less. With keys in random clusters most things are up to 15% slower, and walking through all of them takes twice as long.

How many times as fast as `fastset`, with 65,536 keys of 32 bits. Below 1 we are slower. For memory, below 1 means we need more. The bell curve uses `quantiles<>`, dense keys use `dense<>`, and the other columns use `uniform<>`.

| Operation | Uniform | Bell curve | Ascending | Dense | Drifting | Clustered |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 2.25× | 1.30× | 1.07× | 5.92× | 1.44× | 0.88× |
| Find a key that is there | 3.95× | 1.59× | 3.74× | 10× | 1.00× | 0.96× |
| Find another key of the same shape | 3.56× | 1.46× | – | 17× | – | 0.96× |
| Find, each waiting for the last | 1.77× | 1.10× | 1.73× | 4.55× | 1.73× | 1.00× |
| `lower_bound` | 1.97× | 1.02× | – | 5.21× | – | 0.85× |
| Search, then walk 10 keys | 1.17× | 0.86× | – | 1.68× | – | 0.95× |
| Walk through everything | 0.99× | 0.77× | 0.51× | 0.51× | 0.75× | 0.52× |
| Erase the oldest, insert a new one | 8.44× | 4.44× | 1.29× | 16× | 2.66× | 0.96× |
| Erase the smallest, insert a larger one | 0.98× | 0.74× | 1.23× | 10× | 1.22× | 0.90× |
| Memory | 0.77× | 0.68× | 0.61× | 14× | 0.73× | 1.00× |

**Withdrawn:** with ascending keys, every key that `lower_bound`, the 10-key walk and "find another key" asked for was greater than all keys in the set. So the walk visited nothing, and its 17× over `std::set` was wrong. With drifting keys, half of the searches started past the end. The gaps marked – are being measured again, see the [corrections](https://github.com/gkju/stl-vibes/blob/main/bench/CORRECTIONS.md).

<details>
<summary>Compared with <code>std::set</code></summary>

| Operation | Uniform | Bell curve | Ascending | Dense | Drifting | Clustered |
|---|--:|--:|--:|--:|--:|--:|
| Insert into an empty one | 6.04× | 3.41× | 4.65× | 16× | 3.87× | 2.12× |
| Find a key that is there, many separate lookups | 61× | 24× | 62× | 149× | 16× | 14× |
| The same, each waiting for the last | 9.03× | 5.51× | 9.91× | 22× | 9.02× | 4.83× |
| Find another key of the same shape | 58× | 23× | – | 148× | – | 8.05× |
| `lower_bound` | 27× | 14× | – | 70× | – | 12× |
| Search, then walk 10 keys | 7.30× | 5.55× | – | 10× | – | 5.62× |
| Walk through everything | 42× | 32× | 10× | 20× | 27× | 21× |
| Erase the oldest, insert a new one | 29× | 15× | 4.12× | 49× | 8.23× | 3.00× |
| Erase the smallest, insert a larger one | 2.86× | 2.03× | 2.05× | 28× | 3.18× | 2.30× |
| Memory | 4.88× | 4.33× | 5.55× | 80× | 4.46× | 5.57× |

**The 61× and 149× hold only for many separate lookups**, which the processor can overlap when it doesn't have to guess the way. When each lookup needs the answer of the last, it is 9× and 22×. The other searches in the table are separate ones too.

</details>

<details>
<summary>Where they lose</summary>

- **Keys without a pattern**, see the last column. The tool says to keep the tree then.
- **Tiny sets.** With 16 keys they need two to seven times the memory of a `fastset`.
- **The wrong type.** Uniform buckets for a bell curve insert and find 12% slower than `fastset`.
- **Against a hash table.** Ours finds keys about as fast without any pattern. Use one if you never need the order.

</details>

### In whole programs

- **bedtools**, a real program that compares pieces of the genome, runs 1.24× as fast as with `std::map` after replacing one map. `fastmap` gives 1.04×. Half of its lookups are for the same 7 keys, and the tool picked a dense map. It never needs the order, so a hash table would do too.
- **SymEngine, GEOS, Gmsh and Ninja** gain nothing from knowing the keys. With the plain tree they run 1.33×, 1.03×, 1.03× and 1.02× as fast as with std. The [analysis](https://github.com/gkju/stl-vibes/blob/main/bench/distribution/analysis/README.md) shows why, with plots.
- **Infomap**, a network analysis program, hardly uses ordered containers, so there is nothing to gain.
- **Textbook algorithms** that keep random numbers in a set gain the most:

| Program | Type | `vibes::set` or `map` | `fastset` or `map` | Fitted | Fitted, small input |
|---|---|--:|--:|--:|--:|
| Union of intervals | `uniform<>` | 2.40× / 2.37× | 2.49× / 2.67× | **8.71× / 7.39×** | 2.05× / 1.56× |
| Median of a sliding window | `uniform<66, 999988, 126>` | 1.20× / 1.06× | 1.04× / 0.90× | **2.84× / 2.99×** | 2.44× / 2.57× |
| Longest increasing subsequence | `uniform<>` | 2.01× / 1.80× | 2.15× / 1.80× | **4.13× / 2.29×** | 2.18× / 1.46× |
| Dijkstra, a set as the queue | `uniform<>` | 2.30× / 2.30× | 2.49× / 2.45× | **2.63× / 2.77×** | 2.13× / 1.96× |
| Spanning tree by Manhattan distance | `uniform<>` | 1.36× / 1.21× | 1.28× / 1.13× | **1.43× / 1.21×** | 1.26× / 1.12× |
| Sparse polynomial product | `dense<>` | 7.10× / 4.95× | 7.87× / 5.25× | **30.32× / 11.21×** | 3.01× / 2.46× |

Speed relative to std, GCC / Clang. The types were picked by the tool from the small inputs.

**The 30.32× is a fair timing of a poor choice of container.** 97% of the exponents between the smallest and the largest occur in the product, so it is hardly sparse, and a plain `std::vector` indexed by the exponent suits it better. We have not timed that rewrite yet. `dense<>` gets part of the way by changing only the type.

These were measured on one Ryzen 9 9950X3D under WSL, with GCC. The [benchmark notes](https://github.com/gkju/stl-vibes/blob/main/bench/distribution/README.md) have the method and the raw data. The benchmark notes also have sets of a million keys. There are also 64-bit and `double` keys, which gain a little less when inserting. `float` keys gain about as much as `double`. Clang has only been timed in whole programs.

## Where the idea comes from

Computing a position from the key goes back to interpolation search and bucket sort. These papers use it for indexes that learn their data, and shaped this version:

- [ALEX](https://arxiv.org/abs/1905.08898) and [LIPP](https://arxiv.org/abs/2104.05520) keep gaps for new keys next to where a model puts them. Our buckets are fixed cache lines instead, and there is only one level.
- [RadixSpline](https://arxiv.org/abs/2004.14541) and [PLEX](https://arxiv.org/abs/2108.05117) join straight lines into the shape of the data. Ours always uses 32, so that one node of the tree can pick among them.
- [Hist-Tree](https://www.cidrdb.org/cidr2021/papers/cidr2021_paper20.pdf) shows how far simple counting into equal buckets goes.
- [Are Updatable Learned Indexes Ready?](https://www.vldb.org/pvldb/vol15/p3004-wongkham.pdf) measures how such indexes fail when data changes, which is why our benchmarks include wrong and drifting patterns.

Picking containers from a profile isn't new either:

- [Perflint](https://doi.org/10.1109/CGO.2009.36), and libstdc++'s former [profile mode](https://gcc.gnu.org/onlinedocs/gcc-6.4.0/libstdc++/manual/manual/profile_mode.html), advise on the containers of a C++ program after a recorded run.
- [Brainy](https://doi.org/10.1145/1993498.1993509) guides the choice with learned cost models.
- [Chameleon](https://doi.org/10.1145/1542476.1542522), [CollectionSwitch](https://doi.org/10.1145/3168825) and [Makor and others](https://arxiv.org/abs/2502.20536) pick collections for Java programs, some of them while the program runs.
- [Artemis](https://arxiv.org/abs/1706.03232) searches for the best choices by running a program's tests, in Java and C++.
- [Syndex](https://arxiv.org/abs/2612.11649) writes a whole read-only index for one data set.

pogo++ replays the recorded calls on each candidate, and fits the layout of a container to its recorded keys.

## Working on the fitted sets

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
| `tools/profile/` | The part of pogo++ that reads a trace and picks |
| `tests/distribution/` | Random calls replayed against `std::set`, mostly with the wrong distribution, allocations that fail, damaged traces, and the whole loop from recording to rebuilding |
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
- If the tree would hold more than a quarter of the keys, there are no buckets.

</details>

<details>
<summary>Limits, and what is left to do</summary>

- Keys are integers, pointers, `float`, `double`, or pairs of two numbers of at most 4 bytes each, with `std::less` or `std::greater`. `-0.0` becomes `0.0`, and `NaN` is not allowed. A pair that starts with a `float` is placed by the value of that `float` alone.
- If memory runs out during an insertion, it throws and nothing has changed. `dense<lo, hi>` with a range too large for memory keeps all keys in the tree.
- Each growth copies everything at once, so single insertions into a large set can take long.
- The recorder logs neither `merge` nor `extract` nor comparing two sets, and iterator steps only as counts.
- Whole shapes are recorded, but not yet how keys follow each other. A set that learns which key usually comes next is not written.

</details>
