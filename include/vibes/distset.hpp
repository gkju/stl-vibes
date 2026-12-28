#pragma once

#include "detail/fitted.hpp"

namespace vibes {

// A sorted set that is told how its keys are spread, and computes where a key is
// instead of searching for it. Keys that the distribution did not expect go to a
// B- tree inside, so a wrong or outdated one makes the set slower but never wrong.
// distribution.hpp lists the distributions. tools/profile finds one for a program.
//
// Keys are numbers, pointers or pairs of numbers of up to 4 bytes, ordered by std::less
// or std::greater. The iterators are lazy and follow the rules of fastset. An
// insertion can take long when the set grows, as with a hash table.
template<class Key, class Distribution = dist::uniform<>, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
class distset : public detail::fitted<Key, detail::bminus::none, Distribution, Compare, Allocator> {
    using base = detail::fitted<Key, detail::bminus::none, Distribution, Compare, Allocator>;

public:
    using typename base::iterator;
    using typename base::const_iterator;

    using base::base;
    distset() = default;
    template<detail::bminus::input_iterator I>
    distset(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : base(comp, alloc) { insert(first, last); }
    distset(std::initializer_list<Key> keys, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : distset(keys.begin(), keys.end(), comp, alloc) {}

    std::pair<iterator, bool> insert(const Key& k) { return this->add(k); }
    iterator insert(const_iterator, const Key& k) { return this->add(k).first; } // The hint is not used.
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) { for (; first != last; ++first) this->add(*first); }
    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) { return this->add(Key(std::forward<Args>(args)...)); }
    template<class... Args>
    iterator emplace_hint(const_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }

    template<class P>
    friend std::size_t erase_if(distset& s, P pred) {
        return s.remove_if([&](const detail::spot& at) { return pred(base::code::from(s.core_.key(at))); });
    }
    friend void swap(distset& a, distset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<class Key, auto... Range>
using uniform_set = distset<Key, dist::uniform<Range...>>;
template<class Key, auto... Range>
using dense_set = distset<Key, dist::dense<Range...>>;

} // namespace vibes
