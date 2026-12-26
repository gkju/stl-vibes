# Containers, iterators and storage

[Guide and editions](README.md) · [C++11 container requirements](https://timsong-cpp.github.io/cppwp/n3337/container.requirements) · [C++23 requirements](https://timsong-cpp.github.io/cppwp/n4950/container.requirements) · [cppreference container index](https://en.cppreference.com/cpp/container)

Read the general requirements, the family requirements and the class-specific exceptions together. The links below use C++23 for the detailed clauses unless otherwise marked. The C++11 references in the [edition table](README.md#pick-a-reference-edition) cover the earlier interfaces.

## Sequences

For the common operations below, distinguish the cost of locating a position from the cost of modifying the sequence once the position is known. See [sequence requirements](https://timsong-cpp.github.io/cppwp/n4950/sequence.reqmts).

| Type and API | Storage and operations | What to test |
| --- | --- | --- |
| [array](https://en.cppreference.com/cpp/container/array) (C++11) | [Fixed contiguous aggregate](https://timsong-cpp.github.io/cppwp/n4950/array) with constant-time indexing. Swap works element by element. | Zero extent has `begin() == end()`. Avoid assuming a particular empty `data()` pointer. References stay with their original array locations across swap. |
| [vector](https://en.cppreference.com/cpp/container/vector) | [Contiguous elements](https://timsong-cpp.github.io/cppwp/n4950/vector), except the `bool` specialisation. Amortised constant append, linear middle insertion and erase. [Capacity](https://timsong-cpp.github.io/cppwp/n4950/vector.capacity) can exceed the number of live elements. | [Reallocation](https://timsong-cpp.github.io/cppwp/n4950/vector.modifiers) invalidates all element handles. Without reallocation, insertion preserves those before the position. Erasure invalidates iterators and references at and after it. Test appending an element already in the vector. |
| [vector<bool>](https://en.cppreference.com/cpp/container/vector_bool) | [Specialised representation](https://timsong-cpp.github.io/cppwp/n4950/vector.bool) with proxy access. Packing is permitted. | Bit boundaries, partial final words, swapping proxies and preserving neighbouring bits. Avoid assuming a `bool*` or independent writes to adjacent bits. |
| [deque](https://en.cppreference.com/cpp/container/deque) | Random access with constant-time single-element operations at the ends. Contiguity is not guaranteed. | [End insertion](https://timsong-cpp.github.io/cppwp/n4950/deque.modifiers) invalidates iterators and preserves existing element references. Middle insertion invalidates both. Erasing at the back also invalidates the old end. Middle erasure can invalidate all handles. |
| [list](https://en.cppreference.com/cpp/container/list) | Bidirectional. [Single-element insert and erase](https://timsong-cpp.github.io/cppwp/n4950/list.modifiers) at known positions are constant time. | Only erased elements lose their handles. Test [splice and merge](https://timsong-cpp.github.io/cppwp/n4950/list.ops) with equal allocators. Whole-list and single-element splices are constant, a range from another list can be linear. |
| [forward_list](https://en.cppreference.com/cpp/container/forward_list) (C++11) | [Forward traversal](https://timsong-cpp.github.io/cppwp/n4950/forward.list), no `size()`. Constant-time single-element operations given the predecessor. | Check `before_begin()`, `insert_after` and the fully open interval `(first,last)` for `erase_after` and range `splice_after`. Keep non-erased element handles valid. |

In the C++26 draft, [`inplace_vector`](https://en.cppreference.com/cpp/container/inplace_vector) adds fixed-capacity, variable-size contiguous storage. [`hive`](https://en.cppreference.com/cpp/container/hive) supports bidirectional traversal and reuse of erased slots. See N5050 `[inplace.vector]` and `[hive]` for capacity, iterator and invalidation rules.

## Associative families

| Family | Reference | What determines identity | Main storage constraint |
| --- | --- | --- | --- |
| Ordered `set`, `map`, `multiset`, `multimap` | [Detailed guide](ordered.md) · [Requirements](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts) | Comparator equivalence | Bidirectional sorted iteration, logarithmic lookup and stable surviving elements. |
| [unordered_set](https://en.cppreference.com/cpp/container/unordered_set), [unordered_map](https://en.cppreference.com/cpp/container/unordered_map), [unordered_multiset](https://en.cppreference.com/cpp/container/unordered_multiset), [unordered_multimap](https://en.cppreference.com/cpp/container/unordered_multimap) (C++11) | [Requirements](https://timsong-cpp.github.io/cppwp/n4950/unord.req) · [Classes](https://timsong-cpp.github.io/cppwp/n4950/unord) | Key equality predicate and a consistent hash | At least forward iteration, bucket access and stable element addresses across rehash. |
| [flat_set](https://en.cppreference.com/cpp/container/flat_set), [flat_multiset](https://en.cppreference.com/cpp/container/flat_multiset), [flat_map](https://en.cppreference.com/cpp/container/flat_map), [flat_multimap](https://en.cppreference.com/cpp/container/flat_multimap) (C++23) | [Set](https://timsong-cpp.github.io/cppwp/n4950/flat.set) · [Map](https://timsong-cpp.github.io/cppwp/n4950/flat.map) | Comparator equivalence | Random-access sequence adaptors. Single insert and erase may be linear. Check their own invalidation rules. |

### Hash table checks

- Equivalent keys need equal hash values. Colliding keys still need the equality test. Keep hash and equality results consistent for stored keys. Test a constant hash and a custom equivalence that groups otherwise distinct keys. Lookup by `find` is average constant, worst-case linear.
- Exercise local iterators, `bucket(key)`, `bucket_size`, `load_factor`, `max_load_factor`, `reserve` and `rehash`. `reserve(n)` requests room for elements via the maximum load factor. `rehash(n)` specifies a bucket lower bound and must also accommodate the current size. Rehash is average linear, worst-case quadratic.
- Rehash invalidates iterators and preserves element pointers and references. Insertion must preserve iterators when `(size_before + inserted) <= max_load_factor * bucket_count` using the pre-insertion values. Erasure invalidates only handles to removed elements. Compare contents independently of absolute iteration order and keep equivalent groups together in multi-key variants.
- A SIMD search of bucket metadata still needs a full key check for a candidate. Moving values during a table rebuild may violate address stability. Test pointers across forced rehash and validate the [hash-specific exception rules](https://timsong-cpp.github.io/cppwp/n4950/unord.req.except) separately from the ordered ones.
- C++17 adds node transfer. C++20 heterogeneous lookup requires both `Hash::is_transparent` and `KeyEqual::is_transparent`. C++23 extends heterogeneous erasure and extraction. See [unordered requirements by operation](https://timsong-cpp.github.io/cppwp/n4950/unord.req.general).

### Flat adaptor checks

A [flat map](https://timsong-cpp.github.io/cppwp/n4950/flat.map.overview) keeps separate key and mapped sequences. Keep their lengths equal, keys sorted and each value paired with the right key, including after an exception. `value_type` is `pair<Key,T>` and the iterator exposes a pair of references with a read-only key. A [flat set](https://timsong-cpp.github.io/cppwp/n4950/flat.set.overview) has one sorted sequence. Verify the input preconditions of the sorted construction tags. An underlying random-access sequence can be a deque, so check actual storage before using contiguous loads.

## Adaptors, strings and views

| Types | Requirements and useful tests |
| --- | --- |
| [stack](https://timsong-cpp.github.io/cppwp/n4950/stack), [queue](https://timsong-cpp.github.io/cppwp/n4950/queue) | Check LIFO and FIFO respectively. Inspect the element before `pop()`, which returns `void`. Complexity, invalidation and allocator support follow the relevant underlying operations. |
| [priority_queue](https://timsong-cpp.github.io/cppwp/n4950/priority.queue) | Default top is the greatest element. Test a reversed comparator and ties. Check constant-time top access and logarithmic heap comparison counts plus the underlying container costs. [Heap algorithms](https://timsong-cpp.github.io/cppwp/n4950/alg.heap.operations) define the ordering. |
| [basic_string](https://timsong-cpp.github.io/cppwp/n4950/basic.string), [basic_string_view](https://timsong-cpp.github.io/cppwp/n4950/string.view) (view since C++17) | Test embedded nulls and custom character traits. String storage is contiguous with a terminator. A view borrows a length-delimited sequence, possibly a substring without a terminator at its end. |
| [bitset](https://timsong-cpp.github.io/cppwp/n4950/bitset), [bit operations](https://timsong-cpp.github.io/cppwp/n4950/bit) (`<bit>` since C++20) | Check bit numbering, zero length, unused bits in a final word, shifts at the width and population counts. |
| [span](https://timsong-cpp.github.io/cppwp/n4950/views.span) (C++20), [mdspan](https://timsong-cpp.github.io/cppwp/n4950/views.multidim) (C++23) | `span` borrows a contiguous sequence. Check static and dynamic extent, subviews and owner lifetime. For `mdspan`, account for extents, mapping, strides and accessor policy before assuming a linear address calculation. |

## Iterators and ranges

Start with [C++11 iterator requirements](https://timsong-cpp.github.io/cppwp/n3337/iterator.requirements) or [C++20 iterator concepts](https://timsong-cpp.github.io/cppwp/n4861/iterator.concepts). A category sets the operations an algorithm may rely on. A generic overload should still work at its minimum category.

| Capability | Valid assumption | Useful test input |
| --- | --- | --- |
| Input / output | Single-pass reading or writing respectively. An output iterator may be write-only. | Stream iterator or back inserter |
| Forward | Multipass traversal | `forward_list` |
| Bidirectional | Also decrement where defined | `list`, `set`, `map` |
| Random access | Constant-time jumps and distance between iterators | `deque` to expose assumed contiguity |
| Contiguous | Address arithmetic follows position for true lvalue elements. Named requirement from C++17, concept from C++20. | Raw pointers, `array`, ordinary `vector` |

- [Iterator traits](https://timsong-cpp.github.io/cppwp/n4950/iterator.traits) and [adaptors](https://timsong-cpp.github.io/cppwp/n4950/predef.iterators) determine reference, difference and traversal behaviour. Check reverse and move iterators, proxy references, [customised move and swap](https://timsong-cpp.github.io/cppwp/n4950/iterator.cust) and [indirect algorithm requirements](https://timsong-cpp.github.io/cppwp/n4950/alg.req).
- C++20 [ranges](https://en.cppreference.com/cpp/ranges) can have a different sentinel type. Check [sized sentinels](https://timsong-cpp.github.io/cppwp/n4950/iterator.concept.sizedsentinel), [range refinements](https://timsong-cpp.github.io/cppwp/n4950/range.refinements), projections and [borrowed result handling](https://timsong-cpp.github.io/cppwp/n4950/range.dangling). A temporary owning vector passed to `ranges::find` gives `dangling`. A temporary `span` over still-live storage can yield a usable iterator.
- [Views and adaptors](https://timsong-cpp.github.io/cppwp/n4950/range.adaptors) can be lazy, own data or refer to it. Check the resulting range’s capabilities after filtering or transforming. [`ranges::to`](https://timsong-cpp.github.io/cppwp/n4950/range.utility.conv) adds container conversion in C++23.

## Shared implementation requirements

- **Types.** [Pair](https://timsong-cpp.github.io/cppwp/n4950/pairs), [tuple](https://timsong-cpp.github.io/cppwp/n4950/tuple), [function objects](https://timsong-cpp.github.io/cppwp/n4950/function.objects) and [concepts](https://en.cppreference.com/cpp/concepts) affect construction, forwarding and comparator overloads. Exercise move-only, non-default-constructible and throwing element types where supported.
- **Allocation.** Follow [allocator-aware container rules](https://timsong-cpp.github.io/cppwp/n4950/container.alloc.reqmts) and [allocator traits](https://timsong-cpp.github.io/cppwp/n4950/allocator.traits). Check rebound node allocation, construction, destruction, deallocation by a compatible allocator, copy construction selection and propagation on assignment and swap. Include [polymorphic memory resources](https://timsong-cpp.github.io/cppwp/n4950/mem.res) from C++17.
- **Concurrency.** Check [data race avoidance](https://timsong-cpp.github.io/cppwp/n4950/res.on.data.races) and [container-specific rules](https://timsong-cpp.github.io/cppwp/n4950/container.requirements.dataraces). Avoid racing on shared counters during const lookups. Preserve independent writes to different elements where required, with the `vector<bool>` exception. Structural changes still need appropriate synchronisation.
