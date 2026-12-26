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

Except for `fastset` and its relatives below, every iterator we write uses the standard tags and meets the standard requirements for its category, so it also works with `std::` algorithms. Extra operations are additions with their own names, documented as non-standard. Our algorithms may use them, and code that ignores them sees a normal iterator.

These are candidates, each decided when work on the container starts:

| Container | Possible iterator work |
|---|---|
| `vector`, `inplace_vector` | A contiguous iterator is enough; algorithms get a raw pointer through `std::to_address` |
| `deque`, `hive` | Access to one contiguous block at a time, so algorithms can run SIMD inside each block. `hive` also has to skip erased slots |
| `flat_map` | Separate access to the key and value arrays, so a search touches only keys |
| `unordered_map`, `unordered_set` | Depends on the node and bucket layout we choose |
| `vector<bool>` | Access to whole words of bits |

## Ordered sets and maps

`std::set` and `std::map` promise that iterators and pointers to elements survive inserts and erases of other elements. Few programs rely on that, and it rules out packing elements together inside B-tree nodes. So we drop the promise by default and keep conformance as an experiment.

| Type | Layout | Iterators | Role |
|---|---|---|---|
| `fastset` | B-tree-like | Lazy, not standard iterators | The default |
| `fastfastset` | B-tree-like | None | When the caller needs no iterators at all |
| Conforming `set` | B-tree that meets the standard | Standard | Experiment |

The map versions are assumed to split the same way; that and their names are not confirmed.

What follows from this:

- `fastset` and `fastfastset` are not drop-in replacements and must not be named or documented as if they were.
- Pointers and references to their elements may break on any insert or erase. Node handles (`extract` and `merge` by node) go too, because elements no longer own a node.
- Without iterators, `fastfastset` has no range-`for` and does not work with `std::` algorithms. Lookups have to return something else.
- The conforming B-tree has to keep each element at a fixed address, for example by storing pointers to elements in the tree. That extra memory access is the cost the experiment should measure.

Still to decide:

- What a lazy iterator does: when it finds its element, and what happens if the set changed in between.
- What `fastfastset` returns from a lookup, and how a caller visits all elements or a range in order.

A plain loop is not a useful baseline for a tree. The proposed comparison is all three types against `std::set` and a sorted array such as `flat_set`.

## Performance bar

The baseline is the compiler's own auto-vectorised code. An algorithm is `tuned` only when it beats a plain loop compiled by the same compiler with `-O3 -march=znver5`, on GCC 15 and on Clang 21, on both L3 groups of the 9950X3D. The host `std::` version is a second reference, since that is what a user would be replacing.

- **Early exits are not a free win.** [GCC 14](https://gcc.gnu.org/gcc-14/changes.html) and [LLVM 21](https://developer.arm.com/community/arm-community-blogs/b/tools-software-ides-blog/posts/what-is-new-in-llvm-21) started to vectorise some loops that can stop early. Check the generated code for `find` and `mismatch` before writing intrinsics.
- **Give the baseline the same freedom.** `std::reduce` may reorder a floating-point sum and a plain loop may not. Compare it with a loop that is allowed to reassociate.
- **A tie is a result.** If the compiler already matches us, keep the plain loop and mark the name `done`.

## Order of work

| Phase | Scope | Why here | Finished when |
|---|---|---|---|
| 0. Foundations | Namespace and header layout, name checks generated from `api.csv`, tests against the host library, benchmark harness with the baseline above | Every later phase reports through it | CI runs the checks on GCC and Clang |
| 1. Core | `<vector>` and `<algorithm>`, in progress in Codex | Most used, and contiguous data suits SIMD | C++20 names are `done`, hot ones `tuned` |
| 2. Numeric | `<numeric>`, `<bitset>`, `uninitialized_*` from `<memory>` | Small and regular; `reduce` and the scans allow reordering | C++20 names are `done` |
| 3. Text | `<string>`, `<charconv>` | Search and number parsing are hard for compilers to vectorise | C++20 names are `done` |
| 4. Lookup | `fastset`, `fastfastset` and their map versions, then `<flat_map>`, `<flat_set>`, `<unordered_map>`, `<unordered_set>`. The conforming `<map>` and `<set>` run alongside as an experiment | Best fit for the profile-guided and distribution-aware work | The fast types beat `std::set` and `std::map`, C++23 names of the flat and unordered headers are `done`, and the experiment has a result |
| 5. Other containers | `<deque>`, `<list>`, `<forward_list>`, `<queue>`, `<stack>` | Mostly conformance work with little to gain from SIMD | C++20 names are `done` |
| 6. Newer standards | Remaining C++23 names, then `<inplace_vector>`, `<hive>`, parallel `ranges::` algorithms and other C++26 names | Wait for C++26 to be published | Each version page has no `todo` left |

Phases 2 and 3 do not depend on each other and can run in parallel with phase 1.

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
| `unordered_map`, `unordered_set` | References survive a rehash, and buckets are part of the interface | Open addressing cannot conform. Offer it as a separate, clearly named type |
| `map`, `set` | References and iterators survive inserts, and node handles move between containers | Elements cannot live inside B-tree nodes that split and merge. See [Ordered sets and maps](#ordered-sets-and-maps) |
| `sort` | O(N log N) comparisons in the worst case | A tuned or profile-guided pivot choice needs a fallback |
