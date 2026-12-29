#pragma once

#include "detail/found.hpp"
#include "detail/lazy_leaves.hpp"

namespace vibes {

// Sorted unique keys, stored inside the nodes of a B- tree. Not a drop-in for
// std::set: any insertion or erasure moves other keys, so the iterators return
// keys by value and pointers to keys do not last.
//
// Iterators are lazy. If the set changed since an iterator last looked and its
// keys are small and plain (up to 16 bytes, no destructor), the iterator
// stands for the first key that is not before its own. It looks near its old
// place first, and searches the whole tree only if its key is not there. With other keys, such as strings, a change ends every iterator.
//
// Unlike in std, ++ and -- may call the comparator, on keys already visited too.
// So do not free or change what it reads during a loop over iterators:
// `for (auto* p : s) delete p;` is only safe if the comparator does not follow the
// pointer. Use for_each for that, which never compares while it walks.
//
// Keys must not use the set from their own constructors or destructors. vibes::set
// allows that.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>, class Layout = detail::bminus::inline_layout<Key, detail::bminus::none, Compare>>
class fastset : public detail::bminus::lazy_core<Key, detail::bminus::none, Compare, Allocator, Layout> {
    using core = detail::bminus::lazy_core<Key, detail::bminus::none, Compare, Allocator, Layout>;

public:
    using typename core::iterator;
    using typename core::const_iterator;

    using core::core;
    fastset() = default;
    template<detail::bminus::input_iterator I>
    fastset(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : core(comp, alloc) { insert(first, last); }
    fastset(std::initializer_list<Key> keys, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : fastset(keys.begin(), keys.end(), comp, alloc) {}
    // Keeps the comparator. Without it, a new container with a default one would be assigned.
    fastset& operator=(std::initializer_list<Key> keys) {
        this->clear();
        insert(keys.begin(), keys.end());
        return *this;
    }

    std::pair<iterator, bool> insert(const Key& k) { return emplace(k); }
    std::pair<iterator, bool> insert(Key&& k) { return emplace(std::move(k)); }
    iterator insert(const_iterator, const Key& k) { return emplace(k).first; } // For std::inserter. The hint is not used.
    iterator insert(const_iterator, Key&& k) { return emplace(std::move(k)).first; }
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) { for (; first != last; ++first) emplace(*first); }
    void insert(std::initializer_list<Key> keys) { insert(keys.begin(), keys.end()); } // Without it, {"a", "b"} would be one string.

    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) {
        typename core::cursor c;
        bool added;
        if constexpr ((std::is_same_v<std::remove_cvref_t<Args>, Key> && ...) && sizeof...(Args) == 1) added = this->add(c, std::forward<Args>(args)...);
        else added = this->add(c, Key(std::forward<Args>(args)...));
        return {this->template at_cursor<iterator>(c), added};
    }
    template<class... Args>
    iterator emplace_hint(const_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }

    template<class P>
    friend std::size_t erase_if(fastset& s, P pred) { return s.remove_if([&](const auto& c) { return pred(s.tree_.key(c)); }); }
    friend void swap(fastset& a, fastset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

// fastset without iterators. Lookups return a pointer to the key, or null, which
// is valid until the next change.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>, class Layout = detail::bminus::inline_layout<Key, detail::bminus::none, Compare>>
class fastfastset : public detail::bminus::inline_core<Key, detail::bminus::none, Compare, Allocator, Layout> {
    using core = detail::bminus::inline_core<Key, detail::bminus::none, Compare, Allocator, Layout>;
    using typename core::cursor;

public:
    using value_type = Key;

    using core::core;
    fastfastset() = default;
    template<detail::bminus::input_iterator I>
    fastfastset(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : core(comp, alloc) { insert(first, last); }
    fastfastset(std::initializer_list<Key> keys, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : fastfastset(keys.begin(), keys.end(), comp, alloc) {}
    // Keeps the comparator. Without it, a new container with a default one would be assigned.
    fastfastset& operator=(std::initializer_list<Key> keys) {
        this->clear();
        insert(keys.begin(), keys.end());
        return *this;
    }

    // Whether k was added.
    bool insert(const Key& k) { cursor c; return this->add(c, k); }
    bool insert(Key&& k) { cursor c; return this->add(c, std::move(k)); }
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) { for (; first != last; ++first) insert(*first); }
    void insert(std::initializer_list<Key> keys) { insert(keys.begin(), keys.end()); }
    // Whether k was there.
    bool erase(const Key& k) { return this->remove(k) != 0; }

    // The searches return something to test and follow, which has no ++.
    [[gnu::always_inline]] found<const Key> find(const Key& k) const {
        int p;
        const auto l = this->locate(k, p);
        if (l == detail::bminus::nowhere) return {};
        const Key* const at = this->tree_.keys(l) + p;
#if defined(__clang__)
        // Without this, Clang tests the address again after an inlined search. Whatever uses
        // the result then waits for the search, and not for a branch that the CPU can guess.
        __builtin_assume(at != nullptr);
#endif
        return found<const Key>(*at);
    }
    [[gnu::always_inline]] found<const Key> lower_bound(const Key& k) const { return at(this->template bound<false>(k)); }
    [[gnu::always_inline]] found<const Key> upper_bound(const Key& k) const { return at(this->template bound<true>(k)); }
    found<const Key> first() const { cursor c; this->tree_.first(c); return at(c); }
    found<const Key> last() const { cursor c; this->tree_.last(c); return at(c); }

    template<class P>
    friend std::size_t erase_if(fastfastset& s, P pred) { return s.remove_if([&](const auto& c) { return pred(s.tree_.key(c)); }); }
    friend void swap(fastfastset& a, fastfastset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    [[gnu::always_inline]] found<const Key> at(const cursor& c) const {
        if (c.leaf == detail::bminus::nowhere) return {};
        return found<const Key>(this->tree_.key(c));
    }
};

// fastfastset for sets that change far more often than they are walked in order.
// Leaves keep new keys in the order they come, and are sorted when for_each, a bound,
// first or last gets to them. That makes two things different:
//
// - Those functions can move keys, so they end the results of earlier lookups.
// - They also write when the set is const, so they need a lock if other threads read
//   it too. So do == and copying. After sort_leaves() they don't, until the next change.
//
// This needs AVX-512 and integers, pointers or floats of 4 or 8 bytes with std::less
// or std::greater. With anything else it works like fastfastset.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
using fastwriteset = fastfastset<Key, Compare, Allocator, detail::bminus::write_layout<Key, detail::bminus::none, Compare>>;

// fastwriteset with the iterators of fastset. Whoever changes the set does nothing for them,
// so changes cost the same as without. The iterators pay instead: the first walk after a
// change sorts the leaves it gets to. The two rules above hold here too, and as in fastset,
// an iterator finds its element again after a change. With keys that lazy leaves can't
// hold it is the same as fastset.
//
// erase(it) returns an iterator that only looks for the next element when it is used, so a
// program that drops it pays nothing. An element inserted between the erased one and the next
// before that is then the next one, while the iterator of a std::set would skip it.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
using lazyset = fastset<Key, Compare, Allocator, detail::bminus::write_layout<Key, detail::bminus::none, Compare>>;

} // namespace vibes
