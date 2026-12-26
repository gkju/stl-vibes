# Vectorising standard algorithms

[Guide and editions](README.md) · [C++11 algorithms](https://timsong-cpp.github.io/cppwp/n3337/algorithms) · [C++23 algorithms](https://timsong-cpp.github.io/cppwp/n4950/algorithms) · [cppreference index](https://en.cppreference.com/cpp/algorithm)

Start with [`find`](https://en.cppreference.com/cpp/algorithm/find) and [`count`](https://en.cppreference.com/cpp/algorithm/count) on contiguous integers. Both can share one vector comparison. They need different handling of the resulting mask, different return types and different tests. Compare the [C++11 find](https://timsong-cpp.github.io/cppwp/n3337/alg.find) and [count](https://timsong-cpp.github.io/cppwp/n3337/alg.count) clauses before adding newer overloads.

## When a fast path is valid

The following are conservative implementation choices for preserving the [abstract machine’s observable behaviour](https://timsong-cpp.github.io/cppwp/n4950/intro.abstract). They do not add preconditions to the public API.

1. **Keep a generic implementation.** Accept the iterator types in the selected overload. A preliminary distance pass can consume a single-pass input. Random access alone gives no contiguous storage guarantee. Start with raw pointers to live objects of known types. For C++20 iterators check [contiguity](https://timsong-cpp.github.io/cppwp/n4950/iterator.concept.contiguous), how to obtain the end or length, and whether bypassing iterator operations is observable. Preserve [ranges result types](https://timsong-cpp.github.io/cppwp/n4950/algorithms.results), including [dangling protection](https://timsong-cpp.github.io/cppwp/n4950/range.dangling).
2. **Prove the lane operation is equivalent.** Check promotions, signedness, conversions and overload resolution. In `find` over unsigned bytes, searching for the integer `257` must not match the byte `1` on an 8-bit-byte target. Preserve projections, customised equality and side effects. Keep volatile accesses and unknown user operations on a path that respects those semantics.
3. **Prove the accesses are safe.** Use full blocks only while at least one full block remains. Finish with a scalar tail or a masked operation whose inactive lanes do not access memory. Masking the result of an over-read is too late. Require only the alignment actually guaranteed, respect [object lifetime](https://timsong-cpp.github.io/cppwp/n4950/basic.life), [alignment](https://timsong-cpp.github.io/cppwp/n4950/basic.align) and [type accessibility](https://timsong-cpp.github.io/cppwp/n4950/basic.lval). Avoid writes to untouched neighbours, even if they would restore the same bits.
4. **Preserve dependencies.** Check overlap per overload. A value passed by reference to `remove` or `replace` can alias an element. Hoisting its load can change the answer. Preserve any required invocation order, observable assignment, exception and custom move or swap. Use a scalar path in constant evaluation if the SIMD path cannot be evaluated there.
5. **Make dispatch semantics-independent.** An instruction-set check can select a supported kernel. A profile can select a threshold. Neither proves that keys are unique, a range is padded, or a predicate is pure. Validate any data-dependent condition or retain a correct fallback.

### Worked example with a short final block

Only three elements remain in a four-lane integer search for zero. A partial load zero-fills the unused lane. Reading the comparison mask alone would count a second, nonexistent match.

| Lane in input order | 0 | 1 | 2 | 3 |
| --- | --- | --- | --- | --- |
| Loaded value | 5 | 0 | 9 | 0 (padding) |
| Equal to zero | false | true | false | true |
| Within range | true | true | true | false |
| Valid match | false | true | false | false |

Intersect the comparison mask with the active lanes. `count` adds one. If earlier blocks had no match, `find` returns the block start plus one. Repeat with input `[5, 6, 9]` to test the empty mask.

For a C++26 experiment, N5050’s [load and store rules](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5050.pdf#page=1916) distinguish `std::simd::partial_load` from `unchecked_load`. The latter requires a full vector’s extent even with a mask. Its [mask reductions](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5050.pdf#page=1937) include `reduce_count` and `reduce_min_index`. Call the index reduction only on a nonempty match mask.

## Scans and transforms

Here `N` is the number of input elements examined by a full traversal, or the shorter length for bounded pairwise operations. Counts below describe successful **non-policy** calls. See the [C++11 general rules](https://timsong-cpp.github.io/cppwp/n3337/algorithms.general) and [C++23 requirements](https://timsong-cpp.github.io/cppwp/n4950/algorithms.requirements) together with the linked operation.

| Family | What must survive vectorisation | Discriminating test |
| --- | --- | --- |
| [find, find_if, find_if_not](https://timsong-cpp.github.io/cppwp/n4950/alg.find) | Return the first matching position or the end. At most `N` predicate applications and projections. | Put hits at both sides of a block boundary and in the tail. Select the earliest active lane of the earliest matching block. |
| [count, count_if](https://timsong-cpp.github.io/cppwp/n4950/alg.count) | Exactly `N` predicate applications and projections when present. Return the iterator’s difference type. | All matches over many blocks. Count one bit per element and widen partial counts before they overflow. |
| [all_of](https://timsong-cpp.github.io/cppwp/n4950/alg.all.of), [any_of](https://timsong-cpp.github.io/cppwp/n4950/alg.any.of), [none_of](https://timsong-cpp.github.io/cppwp/n4950/alg.none.of) | At most `N` tests each. Empty input yields true, false, true respectively. | Check inactive lanes with an all-true final partial block, then an all-false one. |
| [mismatch](https://timsong-cpp.github.io/cppwp/n4950/mismatch), [equal](https://timsong-cpp.github.io/cppwp/n4950/alg.equal) | `mismatch` returns both positions at the first difference or the common prefix end. C++11’s single-end form requires enough elements in the second input. C++14 adds two ends. For `equal`, unequal random-access lengths (or sized ranges as specified) require zero comparisons. | Equal prefix, shorter second input using two ends. Check both returned offsets. Test `+0.0` and `-0.0` as equal under ordinary floating-point equality. |
| [adjacent_find](https://timsong-cpp.github.io/cppwp/n4950/alg.adjacent.find), [search](https://timsong-cpp.github.io/cppwp/n4950/alg.search), [find_end](https://timsong-cpp.github.io/cppwp/n4950/alg.find.end) | Preserve cross-block pairs and overlapping matches. `search` returns the first match, `find_end` the last. Their empty-pattern positions are begin and end respectively. | Search `aaaa` for `aa`. Expect offsets 0 and 2. Check the specialised call bound of `adjacent_find`. |
| [min_element, max_element, minmax_element](https://timsong-cpp.github.io/cppwp/n4950/alg.min.max) | Separate extrema select the first tie and each use `max(N−1, 0)` comparisons. The combined operation selects the first minimum and **last** maximum, with at most `max(floor(3(N−1)/2), 0)` comparisons. | On `[4, 1, 4, 1]` expect positions 1 and 0 separately, and `(1, 2)` together. Empty input gives end positions. |
| [transform](https://timsong-cpp.github.io/cppwp/n4950/alg.transform) | Exactly `N` operations, also for the policy overload. A destination equal to either input start is supported. Preserve conversions on assignment. | Unary in place, binary into the second input and unequal bounded ranges. Check returned ends. |
| [for_each](https://timsong-cpp.github.io/cppwp/n4950/alg.foreach) | Classic non-policy `for_each` applies the function in forward order and returns it. `transform` has no matching forward-order promise. | Return accumulated state from a non-copyable movable function object. |

A byte comparison is only valid when it implements the requested relation. Padding, overloaded operators, floating-point NaNs and signed zeros can invalidate bytewise equality. For ordering, byte order and signedness can also reverse a result. Use [lexicographical comparison](https://timsong-cpp.github.io/cppwp/n4950/alg.lex.comparison) semantics, including the prefix case.

## Writing and rearranging elements

| Family | Contract to check |
| --- | --- |
| [copy and copy_backward](https://timsong-cpp.github.io/cppwp/n4950/alg.copy), [move and move_backward](https://timsong-cpp.github.io/cppwp/n4950/alg.move) | For ordinary forward forms, the destination start must lie outside `[first,last)`. Leftward overlap can be valid. Backward forms take an output end outside `(first,last]` and permit rightward shifts. The policy `copy` and `move` require disjoint ranges. Keep assignment semantics, direction, counts and returned positions. |
| [copy_if](https://timsong-cpp.github.io/cppwp/n4950/alg.copy), [remove and remove_if](https://timsong-cpp.github.io/cppwp/n4950/alg.remove), [unique](https://timsong-cpp.github.io/cppwp/n4950/alg.unique) | Preserve retained order. `copy_if` requires non-overlap and writes just the selected elements. In-place removal yields a new logical end without resizing. `unique` collapses consecutive equivalent runs, including runs crossing blocks. Check the retained prefix and leave unspecified tail values out of the comparison. |
| [fill](https://timsong-cpp.github.io/cppwp/n4950/alg.fill), [generate](https://timsong-cpp.github.io/cppwp/n4950/alg.generate), [replace](https://timsong-cpp.github.io/cppwp/n4950/alg.replace) | Check assignments, generator invocations, predicate counts and aliasing. Repeating one byte rarely implements a typed fill. |
| [swap](https://timsong-cpp.github.io/cppwp/n4950/alg.swap), [reverse](https://timsong-cpp.github.io/cppwp/n4950/alg.reverse), [rotate](https://timsong-cpp.github.io/cppwp/n4950/alg.rotate), [shift](https://timsong-cpp.github.io/cppwp/n4950/alg.shift) | Respect customised swaps and moves. Exercise empty halves, odd lengths and returned boundaries. Shifts start in C++20. |
| [Uninitialised memory algorithms](https://timsong-cpp.github.io/cppwp/n4950/specialized.algorithms) | Distinguish construction in raw storage from assignment to live objects. Check destruction of already-constructed objects if construction throws, using the applicable overload. |

## Sorting, searching and set algorithms

- **Ordering.** Use the [comparator’s strict weak ordering](https://timsong-cpp.github.io/cppwp/n4950/alg.sorting.general) where required. Preserve [stability](https://timsong-cpp.github.io/cppwp/n4950/algorithm.stable) by the comparator’s equivalence classes. Keep a distinct payload per equal key. With NaNs, use a comparator that actually orders the test domain.
- **Sorting and selection.** [sort](https://timsong-cpp.github.io/cppwp/n4950/sort) has an `O(N log N)` comparison bound. [stable_sort](https://timsong-cpp.github.io/cppwp/n4950/stable.sort) distinguishes the extra-memory case from the `O(N log² N)` fallback. For [partial_sort](https://timsong-cpp.github.io/cppwp/n4950/partial.sort) check the sorted prefix. For [nth_element](https://timsong-cpp.github.io/cppwp/n4950/alg.nth.element) check rank when `nth != last`, partition and permutation. Its ordinary complexity is linear on average.
- **Binary search.** [lower_bound](https://timsong-cpp.github.io/cppwp/n4950/lower.bound) needs a partition for `comp(element, key)` and returns the first false. [upper_bound](https://timsong-cpp.github.io/cppwp/n4950/upper.bound) finds the first true for `comp(key, element)`. Respect the separate requirements for [equal_range and binary_search](https://timsong-cpp.github.io/cppwp/n4950/alg.binary.search). A full SIMD scan can exceed logarithmic comparison bounds. Forward iterators may still require linear increments.
- **Merging.** [merge](https://timsong-cpp.github.io/cppwp/n4950/alg.merge) takes sorted inputs, puts first-input ties first and needs disjoint output. `inplace_merge` works on adjacent sorted runs. [Set operations](https://timsong-cpp.github.io/cppwp/n4950/alg.set.operations) also work on sorted sequences **with duplicates**. For equivalent runs `A1 A2` and `B1 B2 B3`, expect union `A1 A2 B3`, intersection `A1 A2`, difference `A−B` empty and symmetric difference `B3`.
- **Other families.** Check the split and preserved order for [partition variants](https://timsong-cpp.github.io/cppwp/n4950/alg.partitions), parent–child ordering for [heaps](https://timsong-cpp.github.io/cppwp/n4950/alg.heap.operations), wraparound for [permutations](https://timsong-cpp.github.io/cppwp/n4950/alg.permutation.generators), and distribution requirements for [shuffle](https://timsong-cpp.github.io/cppwp/n4950/alg.random.shuffle) and [sample](https://timsong-cpp.github.io/cppwp/n4950/alg.random.sample).

## Numeric order and execution policies

| Contract | Consequence for SIMD |
| --- | --- |
| [accumulate](https://timsong-cpp.github.io/cppwp/n4950/accumulate), [inner_product](https://timsong-cpp.github.io/cppwp/n4950/inner.product), [partial_sum](https://timsong-cpp.github.io/cppwp/n4950/partial.sum) | Preserve the specified sequential recurrence, accumulator type, conversions and initial value where supplied. C++20 moves the accumulator into the next step. Test subtraction and cancellation-sensitive inputs. |
| [reduce](https://timsong-cpp.github.io/cppwp/n4950/reduce), [transform_reduce](https://timsong-cpp.github.io/cppwp/n4950/transform.reduce) (C++17) | Grouping and order may change even without a policy. Check permitted operand combinations. Use a defined associative, commutative operation such as unsigned addition for exact differential tests. |
| [Scans](https://timsong-cpp.github.io/cppwp/n4950/numeric.ops) (C++17) | Inclusive and exclusive scans allow different groupings while retaining operand order within each prefix. Test the initial value and carries between blocks. |
| [Ranges folds](https://timsong-cpp.github.io/cppwp/n4950/alg.fold) (C++23) | Check fold direction, result type and the empty-input result for the chosen variant. |

### Integer addition in `vibes::accumulate`

The [AVX-512 implementation](../include/vibes/detail/accumulate.hpp) specialises ordinary addition on contiguous, non-volatile integers. It requires a non-boolean integer accumulator at least as wide as the input. Its correctness argument relies on the low bits of a sum.

- If the accumulator has `k` bits, every defined step of built-in integer addition followed by conversion to that type agrees with addition modulo `2^k` in its low `k` bits. Regrouping these additions preserves the result. The implementation uses wrapping packed instructions and an unsigned horizontal sum because a SIMD partial sum may exceed the signed range even when the sequential prefixes fit.
- Widening preserves the input's sign. Byte groups use sums of absolute differences against zero. Signed bytes first shift into the unsigned range, then each group of eight subtracts the bias of 1,024. Zero-filled tail lanes therefore contribute zero. Word and doubleword inputs widen before any lossy addition.
- The initial value enters once after the horizontal sum. Signed overflow in the original sequential arithmetic remains outside the function's defined inputs. Floating-point addition, arbitrary callables and narrowing accumulators retain the sequential implementation.

### Execution policies

[Standard policies](https://timsong-cpp.github.io/cppwp/n4950/execpol) permit different schedules. C++17 `seq` stays sequenced on the caller, `par` permits multiple threads, and `par_unseq` also permits unsequenced calls within a thread. C++20 `unseq` permits unsequenced work on the caller. Check [user operations and execution rules](https://timsong-cpp.github.io/cppwp/n4950/algorithms.parallel), including vectorisation-unsafe calls. An implementation can choose sequential execution.

An exception escaping an element access function under a standard policy, including `seq`, leads to `std::terminate`. Failure to obtain required parallelisation storage can throw `std::bad_alloc`. See [policy exceptions](https://timsong-cpp.github.io/cppwp/n4950/algorithms.parallel.exceptions) and [policy complexity adjustments](https://timsong-cpp.github.io/cppwp/n4950/algorithms.parallel.overloads). A SIMD kernel inside an ordinary overload must still honour the ordinary overload’s rules.

## Suggested kernel tests

- For lane count `W`, try lengths `0, 1, W−1, W, W+1, 2W−1, 2W, 2W+1` and every element-aligned starting offset within a vector. Test all lanes individually, no hits, dense hits and a final partial block.
- Force each supported implementation and the fallback. Compare results and returned positions with the target standard library on valid inputs. Use independent checks for stability, counts, untouched output and valid permutations. Use instrumented callables only where the overload permits them.
- Use guarded buffers and sanitizers to catch out-of-range access, including reads. Exercise proxies, single-pass input, a non-common sentinel, a projected key, a throwing operation, and compile-time evaluation where applicable.
- Benchmark after the checks. Vary length, alignment, match position, selectivity and duplicate frequency independently of the training distribution.
