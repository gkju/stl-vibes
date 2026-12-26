# Ordered sets and maps

[Guide and editions](README.md) · [C++11 requirements](https://timsong-cpp.github.io/cppwp/n3337/associative.reqmts) · [C++23 requirements](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts) · [Hash tables and flat adaptors](containers.md#associative-families)

Start with the shared requirements above. The individual class clauses add constructor, access and modifier rules. A tree shape or a particular balancing algorithm is an implementation choice. The interface commits to ordering, complexity and the lifetime of existing elements.

| Type | Stored `value_type` | Key multiplicity | Iterator access | Class and examples |
| --- | --- | --- | --- | --- |
| `set<Key>` | `Key` | Unique | Read-only key | [Draft](https://timsong-cpp.github.io/cppwp/n4950/set) · [cppreference](https://en.cppreference.com/cpp/container/set) |
| `multiset<Key>` | `Key` | Equivalent keys allowed | Read-only key | [Draft](https://timsong-cpp.github.io/cppwp/n4950/multiset) · [cppreference](https://en.cppreference.com/cpp/container/multiset) |
| `map<Key,T>` | `pair<const Key,T>` | Unique | Mutable `second` through a non-const iterator | [Draft](https://timsong-cpp.github.io/cppwp/n4950/map) · [cppreference](https://en.cppreference.com/cpp/container/map) |
| `multimap<Key,T>` | `pair<const Key,T>` | Equivalent keys allowed | Same access as `map` | [Draft](https://timsong-cpp.github.io/cppwp/n4950/multimap) · [cppreference](https://en.cppreference.com/cpp/container/multimap) |

## Equivalence and ordering

`Compare` must induce a [strict weak ordering](https://timsong-cpp.github.io/cppwp/n4950/alg.sorting.general). Two keys share a lookup class when `!comp(a,b) && !comp(b,a)`. Use that test consistently for insertion, lookup, bounds, erasure and merge. Neither `operator==` nor the mapped value decides key uniqueness. Container equality itself compares the stored sequences using element equality.

Store comparator state by value and preserve it on copy. Traversing forward must respect that comparator, including descending order. For multi-key containers, unhinted single-value insertion appends to the equivalent group. Hinted insertion goes as close as possible to just before the hint while maintaining order. Preserve existing equivalent elements’ relative order through insert, emplace and erase.

This C++11 test exposes implementations that use integer equality or overwrite the original key on a duplicate.

```cpp
#include <cassert>
#include <map>

struct ByDecade {
    bool operator()(int a, int b) const { return a / 10 < b / 10; }
};

int main() {
    std::map<int, int, ByDecade> m;
    auto first = m.emplace(12, 4);
    auto duplicate = m.emplace(19, 9);
    assert(first.second && !duplicate.second);
    assert(first.first == duplicate.first && duplicate.first->first == 12);
    assert(m.at(17) == 4 && m.size() == 1);

    auto saved = &first.first->second;
    m.emplace(25, 8);
    assert(m.lower_bound(10) == first.first);
    assert(m.upper_bound(10)->first == 25);
    m.erase(29);
    assert(&m.at(11) == saved && first.first->second == 4);
}
```

## Operation bounds and results

In the [associative requirements](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts.general), let `n` be the current size, `m` an input or erased range length, and `k` the number of matches. The following bounds apply to ordered containers. Count operations over a sequence when a bound is amortised.

| Operation | Bound | Result or condition |
| --- | --- | --- |
| Empty construction, `begin`, `end`, `size`, `empty` | Constant | Iteration needs no search from the root to find the first element on every call. |
| [Range construction](https://timsong-cpp.github.io/cppwp/n4950/map.cons) | `O(m log m)`, linear for input sorted by the actual comparator | Check sorted and reverse-sorted input under both ascending and descending comparators. |
| `find`, `contains` (C++20), `lower_bound`, `upper_bound`, `equal_range` | `O(log n)` | `find` yields an equivalent element or `end()`. Bounds select the first element with `!comp(key, query)` and the first with `comp(query, key)` respectively. The pair delimits all matches. |
| `count`, `erase(key)` | `O(log n + k)` | Count matches or remove all matches and return the number removed. For unique keys this is zero or one. |
| Single `insert`, `emplace` | `O(log n)` | With unique keys return an iterator and success flag. A duplicate keeps the old value. With multiple keys return the new iterator. |
| Hinted single insertion | `O(log n)` generally, amortised constant for successful insertion immediately before the hint | A poor valid hint still requires correct placement. Try ascending unique keys with `end()`. |
| Range insertion, `merge` (C++17) | `O(m log(n + m))` | Distinguish insertion into an existing container from sorted construction. For merge, `m` is the source size. |
| `erase(pos)`, `extract(pos)` (C++17) | Amortised constant | A dereferenceable position is required. Erase returns the successor or `end()`. Extraction returns an owning node handle. |
| `erase(first,last)`, `clear` | `O(log n + m)`, linear in `n` respectively | Range erasure returns the surviving boundary. Check an empty range and a suffix ending at `end()`. |

## Storage and failure cases

- **Iterator stability.** Both iterator types are bidirectional. On sets, `iterator` and `const_iterator` may be the same type. Insertions and emplacement preserve existing iterators and references. Erasure invalidates only those for erased elements. During rebalancing, keep surviving objects at their addresses. Copying a successor’s payload into an erased node and destroying the successor can break this guarantee.
- **Swap and allocation.** A valid swap preserves iterators and references to elements, whose owning container changes. Reacquire past-the-end iterators. Swap comparison objects and apply the [allocator propagation rules](https://timsong-cpp.github.io/cppwp/n4950/container.reqmts). Unequal, non-propagating allocators violate the swap precondition. Exercise move assignment with unequal allocators separately.
- **Exceptions.** Under [associative exception rules](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts.except), a failed single-element insertion or emplacement leaves the container unchanged. `clear` and positional erasure do not throw. Key erasure may propagate a comparator exception. Check allocated storage and destructor balance after injected failures. Range insertion and assignment to an existing mapped value need their own analysis.
- **Layout.** A packed search index can point to stable element storage. If mutations instead shift the objects themselves, compare the design against the [C++23 flat adaptor rules](https://timsong-cpp.github.io/cppwp/n4950/flat.map.overview). Check worst-case lookup with a poor training distribution and a comparator that cannot be replaced with native integer comparison.

## Map access and later overloads

| Edition | Behaviour to test |
| --- | --- |
| C++11 | [`at` and `operator[]`](https://timsong-cpp.github.io/cppwp/n3337/map.access) return mapped references. `at` throws `std::out_of_range` on a miss and never inserts. `operator[]` inserts on a miss, value-initialising the mapped value with the default allocator. Check [LWG 2469](https://cplusplus.github.io/LWG/issue2469) and the [later wording](https://timsong-cpp.github.io/cppwp/n4950/map.access). Neither member belongs to `multimap`. |
| C++14 | [Transparent lookup](https://timsong-cpp.github.io/cppwp/n4140/associative.reqmts) enables additional `find`, `count`, bound and `equal_range` templates when `Compare::is_transparent` denotes a type. Test a query type that cannot implicitly construct a key. |
| C++17 | [`try_emplace`](https://timsong-cpp.github.io/cppwp/n4659/map.modifiers) leaves mapped arguments unconsumed on a duplicate. The caller still evaluates argument expressions. `insert_or_assign` assigns `second` on a hit and reports insertion only on a miss. Ordinary `emplace` may construct a candidate even on failure. |
| C++20 | Check `contains` including transparent lookup, [`erase_if`](https://timsong-cpp.github.io/cppwp/n4861/map.erasure) and comparison operators. |
| C++23 | Check [`from_range`, `insert_range`, heterogeneous `erase` and `extract`](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts). Transparent erasure and extraction exclude queries convertible to iterator or const_iterator. |
| C++26 draft | [N5050](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5050.pdf#page=1044) adds heterogeneous access and further heterogeneous modifiers, along with `constexpr` support. Use its constraints when evaluating these extensions. |

### Node ownership since C++17

Read [node handles](https://timsong-cpp.github.io/cppwp/n4950/container.node), [insert return type](https://timsong-cpp.github.io/cppwp/n4950/container.insert.return) and [transfer rules](https://timsong-cpp.github.io/cppwp/n4950/associative.reqmts.general) together.

1. Extract a node by key or position. The removed iterator becomes invalid. Existing pointers and references survive, but accessing the element through them while the handle owns it is undefined. Use the handle’s accessors to change the key.
2. Insert a non-empty node only with compatible node types and equal allocators. On an unhinted unique-key collision, the returned `node` owns the rejected element. With a hint, a failed insertion leaves the input handle owning it. Check destruction of an abandoned handle. References obtained through a handle become invalid after successful insertion.
3. For `merge` with equal allocators, the destination comparator decides equivalence. Unique-key collisions stay in the source. Iterators, pointers and references to transferred elements follow those elements into the destination.

## Suggested differential tests

Replay the same seeded sequence of valid operations against the candidate and the corresponding standard container. Compare size, forward and reverse iteration, member bounds, return values and survivors after every step. Include empty and single-element states, repeated keys with distinct payloads, extreme keys, monotone insertion, valid bad hints, deletion with two children, and a stateful descending comparator. Save addresses and iterators only for elements guaranteed to survive. Where the specification allows multiple outcomes, check the invariant, such as membership in the matching group.
