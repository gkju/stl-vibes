#pragma once

#include "detail/pinned_core.hpp"

#include <memory_resource>

namespace vibes {

// std::set and std::multiset as of C++23, on a B- tree. Elements never move: references,
// pointers and iterators stay valid until their element is erased. Erased memory is reused,
// and returned to the allocator by clear() and the destructor. If a program uses extract,
// merge or node handles, the containers of that type allocate every element by itself, as
// std does (detail/nodes.hpp). The elements must be of a complete type where the set is
// declared. While an element is made or erased, its own code may insert, erase, clear or
// look up in the same set, but not swap or move it.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class set : public detail::bminus::pinned_core<Key, void, Compare, Allocator> {
    using core = detail::bminus::pinned_core<Key, void, Compare, Allocator>;

public:
    VIBES_ORDERED_MEMBERS(set)
};
VIBES_SET_GUIDES(set)

// Equal keys lie next to each other, in the order in which they were added, and count(k)
// reads only the nodes they are in.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class multiset : public detail::bminus::pinned_core<Key, void, Compare, Allocator, true> {
    using core = detail::bminus::pinned_core<Key, void, Compare, Allocator, true>;

public:
    VIBES_ORDERED_MEMBERS(multiset)
};
VIBES_SET_GUIDES(multiset)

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
