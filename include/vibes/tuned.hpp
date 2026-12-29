#pragma once

#include "allocators.hpp"
#include "distmap.hpp"
#include "distset.hpp"
#include "fastmap.hpp"
#include "fastset.hpp"
#ifdef VIBES_RECORD
#include "record.hpp"
#endif

// Sets and maps with a name, whose type pogo++ (tools/profile) picks from a recording.
// Write the names once:
//
//   vibes::tuned_set<"queue", std::pair<int, int>> queue;
//
// - As it is, this is a fastset, and tuned_map a fastmap.
// - Compiled with -DVIBES_RECORD, it records what the program does (record.hpp).
// - Compiled with -include choices.hpp, a file that tools/profile writes from the
//   recording, it is a distset with the distribution that was found under this name,
//   and has the allocator that was fastest.
namespace vibes {

template<std::size_t N>
struct site_name {
    char text[N];
    constexpr site_name(const char (&s)[N]) { std::copy(s, s + N, text); }
};

// Specialised by the file that tools/profile writes. distribution is one of
// vibes::dist, or void to keep the tree. It can also have an allocator, which
// containers with one of their own ignore:
//   template<class T> using allocator = vibes::pool_allocator<T>;
template<site_name Name>
struct choice { using distribution = void; };

namespace detail {

#ifdef VIBES_RECORD
template<site_name Name, class Tree>
struct named_recorder : recorded<Tree> {
    using base = recorded<Tree>;
    named_recorder() : base(base::named(Name.text)) {}
    template<bminus::input_iterator I>
    named_recorder(I first, I last) : named_recorder() { this->insert(first, last); }
    named_recorder(std::initializer_list<typename base::value_type> l) : named_recorder() { this->insert(l); }
};
#endif

// The allocator that was chosen, or else A.
template<class Choice, class A> struct chosen_allocator { using type = A; };
template<class Choice, class T> requires requires { typename Choice::template allocator<T>; }
struct chosen_allocator<Choice, std::allocator<T>> { using type = typename Choice::template allocator<T>; };
template<site_name Name, class A> using allocator_for = typename chosen_allocator<choice<Name>, A>::type;

template<site_name Name, class Tree, class Fitted>
struct tuned {
#ifdef VIBES_RECORD
    using type = named_recorder<Name, Tree>;
#else
    using type = std::conditional_t<std::is_void_v<typename choice<Name>::distribution>, Tree, Fitted>;
#endif
};
// Only named, and not made, when there is no choice.
template<class D> using or_uniform = std::conditional_t<std::is_void_v<D>, dist::uniform<>, D>;

} // namespace detail

template<site_name Name, class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
using tuned_set = typename detail::tuned<Name, fastset<Key, Compare, detail::allocator_for<Name, Allocator>>,
                                         distset<Key, detail::or_uniform<typename choice<Name>::distribution>, Compare, detail::allocator_for<Name, Allocator>>>::type;
template<site_name Name, class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
using tuned_map = typename detail::tuned<Name, fastmap<Key, T, Compare, detail::allocator_for<Name, Allocator>>,
                                         distmap<Key, T, detail::or_uniform<typename choice<Name>::distribution>, Compare, detail::allocator_for<Name, Allocator>>>::type;

} // namespace vibes
