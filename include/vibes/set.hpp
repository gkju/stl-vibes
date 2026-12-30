#pragma once

#include "detail/pinned_core.hpp"

#include <memory_resource>

namespace vibes {

// std::set as of C++23, on a B- tree. Elements never move: references, pointers
// and iterators stay valid until their element is erased. Erased memory is reused,
// and returned to the allocator by clear() and the destructor. If a program uses
// extract, merge or node handles, the sets of that type allocate every element by
// itself, as std does (detail/nodes.hpp). The elements must be of a complete type
// where the set is declared. While an element is made or erased, its own code may insert, erase,
// clear or look up in the same set, but not swap or move it.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class set : public detail::bminus::pinned_core<Key, void, Compare, Allocator> {
    using core = detail::bminus::pinned_core<Key, void, Compare, Allocator>;

public:
    using value_compare = Compare;

    using core::core;
    set() = default;
    // The core has the same constructor, but GCC 12 deduces set{...} only from one here.
    set(std::initializer_list<Key> keys, const std::type_identity_t<Compare>& comp = Compare(), const std::type_identity_t<Allocator>& alloc = Allocator())
        : core(keys, comp, alloc) {}
    set(const set&) = default;
    set(set&&) = default;
    set(const set& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    set(set&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    set& operator=(const set&) = default;
    set& operator=(set&&) = default;
    set& operator=(std::initializer_list<Key> keys) {
        this->clear();
        this->insert(keys);
        return *this;
    }

    value_compare value_comp() const { return this->key_comp(); }
    void swap(set& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(set& a, set& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::not_allocator C = std::less<detail::guides::element_t<I>>, detail::guides::allocator A = std::allocator<detail::guides::element_t<I>>>
set(I, I, C = C(), A = A()) -> set<detail::guides::element_t<I>, C, A>;
template<class K, detail::guides::not_allocator C = std::less<K>, detail::guides::allocator A = std::allocator<K>>
set(std::initializer_list<K>, C = C(), A = A()) -> set<K, C, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
set(I, I, A) -> set<detail::guides::element_t<I>, std::less<detail::guides::element_t<I>>, A>;
template<class K, detail::guides::allocator A>
set(std::initializer_list<K>, A) -> set<K, std::less<K>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::not_allocator C = std::less<std::ranges::range_value_t<R>>,
         detail::guides::allocator A = std::allocator<std::ranges::range_value_t<R>>>
set(std::from_range_t, R&&, C = C(), A = A()) -> set<std::ranges::range_value_t<R>, C, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
set(std::from_range_t, R&&, A) -> set<std::ranges::range_value_t<R>, std::less<std::ranges::range_value_t<R>>, A>;
#endif

// The same for std::multiset. Equal keys lie next to each other, in the order in
// which they were added, and count(k) reads only the nodes they are in.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class multiset : public detail::bminus::pinned_core<Key, void, Compare, Allocator, true> {
    using core = detail::bminus::pinned_core<Key, void, Compare, Allocator, true>;

public:
    using value_compare = Compare;

    using core::core;
    multiset() = default;
    // The core has the same constructor, but GCC 12 deduces multiset{...} only from one here.
    multiset(std::initializer_list<Key> keys, const std::type_identity_t<Compare>& comp = Compare(), const std::type_identity_t<Allocator>& alloc = Allocator())
        : core(keys, comp, alloc) {}
    multiset(const multiset&) = default;
    multiset(multiset&&) = default;
    multiset(const multiset& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    multiset(multiset&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    multiset& operator=(const multiset&) = default;
    multiset& operator=(multiset&&) = default;
    multiset& operator=(std::initializer_list<Key> keys) {
        this->clear();
        this->insert(keys);
        return *this;
    }

    value_compare value_comp() const { return this->key_comp(); }
    void swap(multiset& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(multiset& a, multiset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::not_allocator C = std::less<detail::guides::element_t<I>>, detail::guides::allocator A = std::allocator<detail::guides::element_t<I>>>
multiset(I, I, C = C(), A = A()) -> multiset<detail::guides::element_t<I>, C, A>;
template<class K, detail::guides::not_allocator C = std::less<K>, detail::guides::allocator A = std::allocator<K>>
multiset(std::initializer_list<K>, C = C(), A = A()) -> multiset<K, C, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
multiset(I, I, A) -> multiset<detail::guides::element_t<I>, std::less<detail::guides::element_t<I>>, A>;
template<class K, detail::guides::allocator A>
multiset(std::initializer_list<K>, A) -> multiset<K, std::less<K>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::not_allocator C = std::less<std::ranges::range_value_t<R>>,
         detail::guides::allocator A = std::allocator<std::ranges::range_value_t<R>>>
multiset(std::from_range_t, R&&, C = C(), A = A()) -> multiset<std::ranges::range_value_t<R>, C, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
multiset(std::from_range_t, R&&, A) -> multiset<std::ranges::range_value_t<R>, std::less<std::ranges::range_value_t<R>>, A>;
#endif

template<class K, class C, class A, class P>
std::size_t erase_if(set<K, C, A>& s, P pred) { return detail::bminus::erase_where(s, pred); }
template<class K, class C, class A, class P>
std::size_t erase_if(multiset<K, C, A>& s, P pred) { return detail::bminus::erase_where(s, pred); }

namespace pmr {
template<class Key, class Compare = std::less<Key>>
using set = vibes::set<Key, Compare, std::pmr::polymorphic_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using multiset = vibes::multiset<Key, Compare, std::pmr::polymorphic_allocator<Key>>;
} // namespace pmr

} // namespace vibes
