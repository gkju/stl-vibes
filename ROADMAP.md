# Roadmap

The goal is drop-in replacements for selected standard library algorithms and containers that behave as the standard requires and beat what the compiler already does on its own. Ordered sets and maps are the exception: there the default trades conformance for speed, as described under [Ordered sets and maps](#ordered-sets-and-maps). Progress by name and C++ version is in the [conformance tracker](conformance/README.md).

C++20 as the oldest version, iterators decided per component, and the ordered set and map direction are settled. The scope and the order below are still a proposal. Change them by editing [headers.csv](conformance/headers.csv) and this page.

## Ground rules

- **Language modes.** C++20 is the oldest supported mode. Later features are switched on by `__cplusplus`. C++26 and C++29 names come last because neither standard is published.
- **Shared types stay standard.** `std::allocator`, `std::initializer_list`, `std::pair`, execution policies and algorithm result types come from the host library. Our own copies would not work with other people's code.
- **Iterators are decided per component.** A container we optimise may have its own iterator type, with extra operations where the optimisation needs them. See [Iterators](#iterators).
- **SIMD never changes the answer.** The same call gives the same result whether or not a SIMD version exists for it, except where the standard leaves the result open, such as the order in which `std::reduce` adds floats. The compiler picks the version from the types in the call:

  | Call | What runs |
  |---|---|
  | `sort(v.begin(), v.end())` on a `vector<int>` | SIMD: the integers sit side by side in memory, and `<` on them is one instruction |
  | `sort(v.begin(), v.end(), by_price)` with your own comparison function | The ordinary version: SIMD cannot run arbitrary code on many elements at once |
  | `find(l.begin(), l.end(), 7)` on a `list<int>` | The ordinary version: the elements are scattered in memory |

- **Constant evaluation works.** Nearly every algorithm is `constexpr` since C++20, so each SIMD path needs a scalar branch under `std::is_constant_evaluated()`.

## Iterators

Except for `fastset`, `fast_unordered_set` and their relatives below, every iterator we write uses the standard tags and meets the standard requirements for its category, so it also works with `std::` algorithms. Extra operations are additions with their own names, documented as non-standard. Our algorithms may use them, and code that ignores them sees a normal iterator.

These are candidates, each decided when work on the container starts:

| Container | Possible iterator work |
|---|---|
| `vector`, `inplace_vector` | A contiguous iterator is enough; algorithms get a raw pointer through `std::to_address` |
| `deque`, `hive` | Access to one contiguous block at a time, so algorithms can run SIMD inside each block. `hive` also has to skip erased slots |
| `flat_map` | Separate access to the key and value arrays, so a search touches only keys |
| `unordered_map`, `unordered_set` | Standard iterators in the first version, and lazy ones in its fast relatives. See [Hash tables](#hash-tables) |
| `vector<bool>` | Access to whole words of bits |

## Ordered sets and maps

`std::set` and `std::map` promise that iterators and pointers to elements survive inserts and erases of other elements. Few programs rely on that, and it rules out packing elements together inside B-tree nodes. So the default types drop the promise, and a separate version keeps it.

All versions use one B-tree that builds on Sergey Slotin's [B− tree](https://en.algorithmica.org/hpc/data-structures/b-tree/). They are in `include/vibes`, and the [wiki](wiki/bminus.md) explains how they work.

| Types | Elements | Iterators | Role |
|---|---|---|---|
| `fastset`, `fastmap` | Inside the tree, so they move | Lazy, not standard iterators | The default |
| `lazyset`, `lazymap` | Inside the tree, and also moved by walks | Lazy. The first walk after a change sorts the leaves it gets to | When changes are far more common than walks in order |
| `fastbufferset`, `fastbuffermap` | The same, and 16 changes wait outside the tree | None | The same for large sets, when nobody needs to know if a change did anything |
| `set`, `map`, `multiset`, `multimap` | Stored separately and never move | Standard | For code that needs the C++11 guarantees |

`fastset`, `lazyset` and their map versions are not drop-in replacements and must not be documented as if they were. Pointers and references to their elements may break on any insert or erase, and they have no node handles (`extract`, or `merge` by node).

### Lazy iterators

After a change, an iterator searches for its element again only if the element has moved away:

1. If the container has not changed since the iterator last looked, use the saved position.
2. If it has changed, look at the saved position first, then at the rest of that leaf. If the element is still there, carry on from it.
3. Otherwise search for the key from the top of the tree. If the element was erased, the iterator stands for the next one in order.

The code does all three. This needs the iterator to remember its key, which for now works only for plain keys of up to 16 bytes. With other keys, such as strings, a change ends every iterator.

### Without iterators

`fastset` and `lazyset` have a `for_each` that covers everything or a range of keys, and changes cost nothing for iterators that nobody has. So there are no separate types without iterators, except those that need it: `fastbufferset`, whose changes wait, and `fastfast_unordered_set`, because the iterators of `fast_unordered_set` copy long keys.

A plain loop is not a useful baseline for a tree. These types are compared with `std::set` and with other libraries' sets.

## Hash tables

The unordered containers are in `include/vibes`, and the [wiki](wiki/our-hash-tables.md) explains them. The fast ones have a table of our own design that grows piece by piece. `unordered_*` still have the first version's table. Both are being compared with a tree that orders its elements by hash.

| Types | Elements | Iterators | Role |
|---|---|---|---|
| `unordered_set`, `unordered_map` | Stored separately and never move | Standard | For code that needs the C++11 guarantees |
| `fast_unordered_set`, `fast_unordered_map` | Inside the table if they are small, so they move | Lazy. `*it` refers to the element until the next change | When pointers to elements need not last |
| `fastfast_unordered_set`, `fastfast_unordered_map` | Inside the table if they are small, so they move | None | When the caller needs no iterators |
| `growset`, `growmap` | Inside the table, near those with close keys | Lazy. `*it` has a copy of the key | When nothing is erased and keys are plain data |
| `smallmap` | The first two in the object, and with more all of them in a `fast_unordered_map` | End with every change | For very many maps of up to two elements |

The lazy iterators already do all three steps above. The one difference is an erased element: there is no next one in order, so the iterator goes on from the saved position.

## Performance bar

The baseline is the compiler's own auto-vectorised code. An algorithm is `tuned` only when it beats a plain loop compiled by the same compiler with `-O3 -march=znver5`, on GCC 15 and on Clang 21, on both L3 groups of the 9950X3D. The host `std::` version is a second reference, since that is what a user would be replacing.

- **Early exits are not a free win.** [GCC 14](https://gcc.gnu.org/gcc-14/changes.html) and [LLVM 21](https://developer.arm.com/community/arm-community-blogs/b/tools-software-ides-blog/posts/what-is-new-in-llvm-21) started to vectorise some loops that can stop early. Check the generated code for `find` and `mismatch` before writing intrinsics.
- **Give the baseline the same freedom.** `std::reduce` may reorder a floating-point sum and a plain loop may not. Compare it with a loop that is allowed to reassociate.
- **A tie is a result.** If the compiler already matches us, keep the plain loop and mark the name `done`.

## Order of work

| Phase | Scope | Why here | Finished when |
|---|---|---|---|
| 0. Foundations | Namespace and header layout, name checks generated from `api.csv`, tests against the host library, benchmark harness with the baseline above | Every later phase reports through it | CI runs the checks on GCC and Clang |
| 1. Core | `<vector>` and `<algorithm>`, in progress. [Sequence kernels](bench/sequence/README.md) and [vectorised sort](bench/sort/README.md) are available | Most used, and contiguous data suits SIMD | C++20 names are `done`, hot ones `tuned` |
| 2. Numeric | `<numeric>` and the [raw storage algorithms](include/vibes/memory.hpp) in progress, then `<bitset>` | Small and regular; `reduce` and the scans allow reordering | C++20 names are `done` |
| 3. Text | `<string>`, `<charconv>` | Search and number parsing are hard for compilers to vectorise | C++20 names are `done` |
| 4. Lookup | Ordered and unordered sets and maps, each in a conforming and a fast version, and the unordered ones also in a `fastfast` version without iterators. The ordered ones and a first version of the unordered ones are in the repository. Then `<flat_map>` and `<flat_set>` | Best fit for the profile-guided and distribution-aware work | The fast types beat their `std::` counterparts, and the C++23 names in these headers are `done` |
| 5. Other containers | `<deque>`, `<list>`, `<forward_list>`, `<queue>`, `<stack>` | Mostly conformance work with little to gain from SIMD. The exception is `priority_queue`, and a vectorised one is in progress | C++20 names are `done` |
| 6. Newer standards | Remaining C++23 names, then `<inplace_vector>`, `<hive>`, parallel `ranges::` algorithms and other C++26 names | Wait for C++26 to be published | Each version page has no `todo` left |

Phases 2 and 3 do not depend on each other and can run in parallel with phase 1.

## Sequence coverage

[CTest](tests/sequence/CMakeLists.txt) now checks the C++20 algorithm and numeric function names against [the inventory](conformance/api.csv), with feature-gated C++23 tests. The [sequence guide](bench/sequence/README.md#current-coverage) distinguishes SIMD specialisations and host fallbacks. Next steps are to verify the remaining overload constraints, add complexity and exception tests, and measure each new kernel against native optimised baselines on both CCDs before marking it tuned.

## Instruction sets

Most of our vector code is written for AVX-512. The compiler's flags decide at build time what is used, and only the [shim](shim/README.md) checks the processor when a program starts.

| | Today |
|---|---|
| AVX-512 F, BW and VL | The base of all vector code. The trees need only F and BW |
| DQ, VBMI, VBMI2, VP2INTERSECT | Used where present: multiplying 64-bit integers, sets of bytes, packing 8- and 16-bit elements, and operations on sorted ranges |
| AVX2 | If there is no AVX-512: trees, hash tables, sorting of 4- and 8-byte numbers, searches, filters and extremes. [What is covered](bench/levels/README.md) |
| SSE4.2 with POPCNT | If there is no AVX2: trees and hash tables |
| SSE2 | The tags of the hash tables, if there is nothing newer |
| Everything else | No code of its own. The answers stay correct, but the speed is that of the standard library, plain loops and a branch-free binary search |

Planned:

- **The rest for AVX2:** merges and sorted set operations, prefix sums, filters of 1- and 2-byte elements, and sorting of those.
- **The other AVX-512 extensions of Zen 5**, not started: CD, IFMA, VNNI, BF16, VPOPCNTDQ and BITALG, and next to them GFNI, VAES and VPCLMULQDQ. Each has to beat the code it replaces, as under [Performance bar](#performance-bar).
- **AVX10.2**, not started. It includes the instructions above except VP2INTERSECT, always with 512-bit vectors, and adds others, such as minimum and maximum with the rules of IEEE 754-2019. Zen 5 doesn't have it, so timing it needs another processor.

## Beyond the standard library

Future work, after the phases above. Nothing here is started.

- **Dense linear algebra.** The BLAS routines and similar libraries, tuned like the STL parts: vectorised kernels, better pipelining through independent dependency chains, and no avoidable hazards or unpredictable branches. The baselines would be OpenBLAS and BLIS.
- **Compiler passes and rewrite rules.** The goal is that ordinary C++ gains without switching to our types, by moving what we do by hand into the compiler:
  - **New vectorisation passes for Clang and GCC**, for loops that they leave scalar. Candidates are the patterns we write by hand today, such as filters that pack the kept elements together, and merges of sorted ranges. The first step is to check which of them current versions still miss.
  - **Reusable optimisation and rewrite rules.** Each describes a slow pattern, a faster replacement and the conditions under which both give the same result, so that it works on any program and not only on calls to this library.
  - **What stays in the library.** A compiler can't usually change how a container lays out its elements, because other code may depend on it. The trees and hash tables remain types that you choose, or that the [switching tool](tools/README.md) chooses.
- **Other languages.** Ports to Rust, Node.js and Go.

## Where speed and conformance collide

| Case | What the standard demands | Consequence |
|---|---|---|
| `equal`, `find` and `count` on floating point | `0.0 == -0.0`, and NaN equals nothing | Compare as floats; `memcmp` is wrong |
| `accumulate`, `inner_product` | Strict left-to-right order | Floating-point sums cannot be vectorised; `reduce` and `transform_reduce` can |
| `min_element`, `max_element`, `minmax_element` | The first smallest and first largest element, but `minmax_element` returns the last largest | Vector versions must recover the right index on ties |
| `find`, `mismatch` | Only the given range may be read | Use masked loads near the end; reading past it also trips AddressSanitizer |
| `copy` | The output may start before the input and overlap it | Use `memmove`, not `memcpy` |
| `remove`, `unique`, `stable_partition` | Kept elements stay in order | Compress in order |
| `vector` growth | `push_back` leaves the vector unchanged if an exception is thrown | Copy when the move constructor may throw; copy bytes only for trivially copyable types |
| `unordered_map`, `unordered_set` | References survive a rehash, and buckets are part of the interface | Open addressing conforms only if the table holds pointers to the elements, and buckets have to be imitated. Tables that hold the elements themselves are separate, clearly named types. See [Hash tables](#hash-tables) |
| `map`, `set` | References and iterators survive inserts, and node handles move between containers | Elements cannot live inside B-tree nodes that split and merge. See [Ordered sets and maps](#ordered-sets-and-maps) |
| `sort` | O(N log N) comparisons in the worst case | A tuned or profile-guided pivot choice needs a fallback |
