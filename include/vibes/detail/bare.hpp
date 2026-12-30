#pragma once

#include "../fastmap.hpp"
#include "found.hpp"
#include "lazy_leaves.hpp"

namespace vibes::detail::bminus {

// A set and a map without iterators, whose functions say what they did and no more.
// fastbufferset and fastbuffermap are built on these, because an iterator would have to
// make the changes that wait. Programs use fastset and lazyset, which cost the same.

// Lookups return a pointer to the key, or null, which is valid until the next change.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>, class Layout = inline_layout<Key, none, Compare>>
class bare_set : public inline_core<Key, none, Compare, Allocator, Layout> {
    using core = inline_core<Key, none, Compare, Allocator, Layout>;
    using typename core::cursor;

public:
    using value_type = Key;

    using core::core;
    bare_set() = default;

    // Whether k was added.
    bool insert(const Key& k) { cursor c; return this->add(c, k); }
    bool insert(Key&& k) { cursor c; return this->add(c, std::move(k)); }
    // Whether k was there.
    bool erase(const Key& k) { return this->remove(k) != 0; }

    // The searches return something to test and follow, which has no ++.
    [[gnu::always_inline]] found<const Key> find(const Key& k) const {
        int p;
        const auto l = this->locate(k, p);
        if (l == nowhere) return {};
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
    friend std::size_t erase_if(bare_set& s, P pred) { return s.remove_if([&](const auto& c) { return pred(s.tree_.key(c)); }); }
    friend void swap(bare_set& a, bare_set& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    [[gnu::always_inline]] found<const Key> at(const cursor& c) const {
        if (c.leaf == nowhere) return {};
        return found<const Key>(this->tree_.key(c));
    }
};

// Everything it returns is valid until the next change of the map.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>,
         class Layout = inline_layout<Key, T, Compare>>
class bare_map : public map_part<inline_core<Key, T, Compare, Allocator, Layout>, Key, T> {
    using core = map_part<inline_core<Key, T, Compare, Allocator, Layout>, Key, T>;
    using typename core::cursor;

public:
    using value_type = std::pair<Key, T>;

    // Both are empty if there is no such entry. Neither has a ++.
    template<class V>
    struct entry_of {
        found<const Key> key;
        found<V> value;
        explicit operator bool() const noexcept { return static_cast<bool>(key); }
    };
    using entry = entry_of<T>;
    using const_entry = entry_of<const T>;

    using core::core;
    bare_map() = default;

    // These return whether k was added. try_emplace leaves an old value alone.
    template<class... Args>
    bool try_emplace(const Key& k, Args&&... args) { cursor c; return this->add(c, k, std::forward<Args>(args)...); }
    template<class... Args>
    bool try_emplace(Key&& k, Args&&... args) { cursor c; return this->add(c, std::move(k), std::forward<Args>(args)...); }
    template<class M>
    bool insert_or_assign(const Key& k, M&& m) { cursor c; return this->assign(c, k, std::forward<M>(m)); }
    template<class M>
    bool insert_or_assign(Key&& k, M&& m) { cursor c; return this->assign(c, std::move(k), std::forward<M>(m)); }
    // Whether k was there.
    bool erase(const Key& k) { return this->remove(k) != 0; }

    // The value for k, if it is there.
    [[gnu::always_inline]] found<T> find(const Key& k) { return value_for<T>(k); }
    [[gnu::always_inline]] found<const T> find(const Key& k) const { return value_for<const T>(k); }
    [[gnu::always_inline]] entry lower_bound(const Key& k) { return at_cursor<T>(this->template bound<false>(k)); }
    [[gnu::always_inline]] const_entry lower_bound(const Key& k) const { return at_cursor<const T>(this->template bound<false>(k)); }
    [[gnu::always_inline]] entry upper_bound(const Key& k) { return at_cursor<T>(this->template bound<true>(k)); }
    [[gnu::always_inline]] const_entry upper_bound(const Key& k) const { return at_cursor<const T>(this->template bound<true>(k)); }
    entry first() { cursor c; this->tree_.first(c); return at_cursor<T>(c); }
    const_entry first() const { cursor c; this->tree_.first(c); return at_cursor<const T>(c); }
    entry last() { cursor c; this->tree_.last(c); return at_cursor<T>(c); }
    const_entry last() const { cursor c; this->tree_.last(c); return at_cursor<const T>(c); }

    // pred takes a key and a value.
    template<class P>
    friend std::size_t erase_if(bare_map& m, P pred) { return m.remove_if([&](const auto& c) { return pred(m.tree_.key(c), m.value(c)); }); }
    friend void swap(bare_map& a, bare_map& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    template<class V>
    [[gnu::always_inline]] entry_of<V> at_cursor(const cursor& c) const {
        if (c.leaf == nowhere) return {};
        return {found<const Key>(this->tree_.key(c)), found<V>(*this->value_at(c.leaf, c.pos))};
    }
    template<class V>
    [[gnu::always_inline]] found<V> value_for(const Key& k) const {
        int p;
        const auto l = this->lookup(k, p);
        if (l == nowhere) return {};
        return found<V>(*this->value_at(l, p));
    }
};

} // namespace vibes::detail::bminus
