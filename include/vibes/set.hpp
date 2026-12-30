#pragma once

#include "detail/pinned_core.hpp"

namespace vibes {

// std::set as of C++11, plus contains, transparent lookup and erase_if, on a
// B- tree. Elements never move: references, pointers and iterators stay valid
// until their element is erased. There is no extract, merge or node_type.
// Erased memory is reused, and returned to the allocator by clear() and the
// destructor. While an element is made or erased, its own code may insert, erase,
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
    set(set&& o, const std::type_identity_t<Allocator>& alloc) : core(std::move(o), alloc) {}
    set& operator=(const set&) = default;
    set& operator=(set&&) = default;
    set& operator=(std::initializer_list<Key> keys) {
        this->clear();
        this->insert(keys);
        return *this;
    }

    value_compare value_comp() const { return this->key_comp(); }
    friend void swap(set& a, set& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::bminus::input_iterator I, class C = std::less<typename std::iterator_traits<I>::value_type>, class A = std::allocator<typename std::iterator_traits<I>::value_type>>
    requires(!requires { typename C::value_type; })
set(I, I, C = C(), A = A()) -> set<typename std::iterator_traits<I>::value_type, C, A>;
template<class K, class C = std::less<K>, class A = std::allocator<K>>
    requires(!requires { typename C::value_type; })
set(std::initializer_list<K>, C = C(), A = A()) -> set<K, C, A>;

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
    multiset(multiset&& o, const std::type_identity_t<Allocator>& alloc) : core(std::move(o), alloc) {}
    multiset& operator=(const multiset&) = default;
    multiset& operator=(multiset&&) = default;
    multiset& operator=(std::initializer_list<Key> keys) {
        this->clear();
        this->insert(keys);
        return *this;
    }

    value_compare value_comp() const { return this->key_comp(); }
    friend void swap(multiset& a, multiset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::bminus::input_iterator I, class C = std::less<typename std::iterator_traits<I>::value_type>, class A = std::allocator<typename std::iterator_traits<I>::value_type>>
    requires(!requires { typename C::value_type; })
multiset(I, I, C = C(), A = A()) -> multiset<typename std::iterator_traits<I>::value_type, C, A>;
template<class K, class C = std::less<K>, class A = std::allocator<K>>
    requires(!requires { typename C::value_type; })
multiset(std::initializer_list<K>, C = C(), A = A()) -> multiset<K, C, A>;

template<class K, class C, class A, class P>
std::size_t erase_if(set<K, C, A>& s, P pred) { return detail::bminus::erase_where(s, pred); }
template<class K, class C, class A, class P>
std::size_t erase_if(multiset<K, C, A>& s, P pred) { return detail::bminus::erase_where(s, pred); }

} // namespace vibes
