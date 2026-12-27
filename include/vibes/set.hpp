#pragma once

#include "detail/pinned_core.hpp"

namespace vibes {

// std::set as of C++11, plus contains, transparent lookup and erase_if, on a
// B- tree. Elements never move: references, pointers and iterators stay valid
// until their element is erased. There is no extract, merge or node_type.
// Erased memory is reused, and returned to the allocator by clear() and the
// destructor.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class set : public detail::bminus::pinned_core<Key, void, Compare, Allocator> {
    using core = detail::bminus::pinned_core<Key, void, Compare, Allocator>;

public:
    using value_compare = Compare;

    using core::core;
    set() = default;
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

template<class K, class C, class A, class P>
std::size_t erase_if(set<K, C, A>& s, P pred) {
    const auto before = s.size();
    for (auto it = s.begin(); it != s.end();) {
        if (pred(*it)) it = s.erase(it);
        else ++it;
    }
    return before - s.size();
}

} // namespace vibes
