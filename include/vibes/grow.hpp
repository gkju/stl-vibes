#pragma once

#include "detail/grow_table.hpp"

namespace vibes {

// Hash containers that only grow: there is no erase. Many programs never need one. They
// number the vertices, edges or faces of a mesh, mark what they have visited, or add up the
// entries of a sparse matrix.
//
// Keys are numbers, enums or pointers, or pairs, tuples, arrays and structs of them. The
// containers hash and compare them on their own, so a std::pair<int, int> needs no hash.
// Two keys are equal if their numbers are; -0.0 equals 0.0, and a NaN equals itself.
//
// Keys that are close tend to share a cache line. If a program looks its keys up in about
// their order, that is several times faster than any table that scatters them.
//
// Insertions can move all elements. What get(), at() and operator[] return is good until
// the next insertion. Iterators stay usable and find their element again, but only in the
// container they come from: swapping it or moving from it ends them. *it is a copy of
// the key, and for a map a pair of that and a reference to the value. The order of a walk is
// unspecified.
template<class Key, class Allocator = std::allocator<Key>>
using growset = detail::growing::grow_table<Key, void, Allocator>;

template<class Key, class Mapped, class Allocator = std::allocator<std::pair<const Key, Mapped>>>
using growmap = detail::growing::grow_table<Key, Mapped, Allocator>;

} // namespace vibes
