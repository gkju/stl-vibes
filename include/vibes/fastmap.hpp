#pragma once

#include "detail/failure.hpp"
#include "detail/found.hpp"
#include "detail/lazy_leaves.hpp"
#include "detail/values.hpp"

#include <stdexcept>

namespace vibes {
namespace detail::bminus {

// What fastmap and fastfastmap add in the same way. The references are valid
// until the next change of the map.
template<class Core, class Key, class T>
class map_part : public Core {
public:
    using mapped_type = T;
    using Core::Core;

    T& at(const Key& k) { return *existing(k); }
    const T& at(const Key& k) const { return *existing(k); }
    T& operator[](const Key& k) { return *slot(k); }
    T& operator[](Key&& k) { return *slot(std::move(k)); }

protected:
    template<class K, class... Args>
    T* slot(K&& k, Args&&... args) {
        if (this->tree_.small()) {
            if (this->tree_.few_are_only(k)) return this->tree_.few_mapped();
            return this->value_in_few(std::forward<K>(k), std::forward<Args>(args)...);
        }
        typename Core::cursor c;
        this->add(c, std::forward<K>(k), std::forward<Args>(args)...);
        return this->value_at(c.leaf, c.pos);
    }
    // Returns whether k was added. m is assigned otherwise.
    template<class K, class M>
    bool assign(typename Core::cursor& c, K&& k, M&& m) {
        if (this->add(c, std::forward<K>(k), std::forward<M>(m))) return true;
        *this->value_at(c.leaf, c.pos) = std::forward<M>(m); // Not moved from yet, as nothing was added.
        return false;
    }

private:
    T* existing(const Key& k) const {
        int p;
        const index l = this->tree_.lookup(k, this->comp_, p);
        if (l == nowhere) ::vibes::detail::fail<std::out_of_range>("vibes: no such key");
        return this->value_at(l, p);
    }
};

} // namespace detail::bminus

// fastset with a value for each key. Dereferencing an iterator gives a
// std::pair<const Key&, T&>, so `it->second = x` and `auto [k, v] = *it` work,
// and both references are valid until the next change of the map. As in fastset, ++
// and -- may call the comparator, on keys already visited too, so do not free or
// change what it reads during a loop over iterators. for_each never compares while
// it walks. Keys and values must not use the map from their own constructors or
// destructors. vibes::map allows that.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>, class Layout = detail::bminus::inline_layout<Key, T, Compare>>
class fastmap : public detail::bminus::map_part<detail::bminus::lazy_core<Key, T, Compare, Allocator, Layout>, Key, T> {
    using core = detail::bminus::map_part<detail::bminus::lazy_core<Key, T, Compare, Allocator, Layout>, Key, T>;

public:
    using typename core::iterator;
    using typename core::const_iterator;
    using typename core::value_type;

    using core::core;
    fastmap() = default;
    template<detail::bminus::input_iterator I>
    fastmap(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : core(comp, alloc) { insert(first, last); }
    fastmap(std::initializer_list<value_type> values, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : fastmap(values.begin(), values.end(), comp, alloc) {}
    // Keeps the comparator. Without it, a new container with a default one would be assigned.
    fastmap& operator=(std::initializer_list<value_type> values) {
        this->clear();
        insert(values.begin(), values.end());
        return *this;
    }

    std::pair<iterator, bool> insert(const value_type& v) { return try_emplace(v.first, v.second); }
    std::pair<iterator, bool> insert(value_type&& v) { return try_emplace(std::move(v.first), std::move(v.second)); }
    iterator insert(const_iterator, const value_type& v) { return insert(v).first; } // For std::inserter. The hint is not used.
    iterator insert(const_iterator, value_type&& v) { return insert(std::move(v)).first; }
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) {
        for (; first != last; ++first) {
            auto&& v = *first;
            try_emplace(v.first, v.second);
        }
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }

    // Takes what a constructor of std::pair<Key, T> takes.
    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) {
        // When the arguments contain the key, look before constructing anything.
        if constexpr (!detail::bminus::has_key<Key, true, std::remove_cvref_t<Args>...>) return insert(value_type(std::forward<Args>(args)...));
        else if constexpr (sizeof...(Args) == 2) return emplace_at(std::forward<Args>(args)...);
        else return emplace_at(std::get<0>(std::forward<Args>(args))..., std::get<1>(std::forward<Args>(args))...); // One pair.
    }
    template<class... Args>
    iterator emplace_hint(const_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }
    template<class... Args>
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return emplace_at(k, std::forward<Args>(args)...); }
    template<class... Args>
    std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) { return emplace_at(std::move(k), std::forward<Args>(args)...); }
    template<class M>
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) { return assign_at(k, std::forward<M>(m)); }
    template<class M>
    std::pair<iterator, bool> insert_or_assign(Key&& k, M&& m) { return assign_at(std::move(k), std::forward<M>(m)); }

    // pred takes a key and a value.
    template<class P>
    friend std::size_t erase_if(fastmap& m, P pred) { return m.remove_if([&](const auto& c) { return pred(m.tree_.key(c), m.value(c)); }); }
    friend void swap(fastmap& a, fastmap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    template<class K, class... Args>
    std::pair<iterator, bool> emplace_at(K&& k, Args&&... args) {
        typename core::cursor c;
        const bool added = this->add(c, std::forward<K>(k), std::forward<Args>(args)...);
        return {this->template at_cursor<iterator>(c), added};
    }
    template<class K, class M>
    std::pair<iterator, bool> assign_at(K&& k, M&& m) {
        typename core::cursor c;
        const bool added = this->assign(c, std::forward<K>(k), std::forward<M>(m));
        return {this->template at_cursor<iterator>(c), added};
    }
};

// fastmap without iterators. Everything it returns is valid until the next
// change of the map.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>,
         class Layout = detail::bminus::inline_layout<Key, T, Compare>>
class fastfastmap : public detail::bminus::map_part<detail::bminus::inline_core<Key, T, Compare, Allocator, Layout>, Key, T> {
    using core = detail::bminus::map_part<detail::bminus::inline_core<Key, T, Compare, Allocator, Layout>, Key, T>;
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
    fastfastmap() = default;
    template<detail::bminus::input_iterator I>
    fastfastmap(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : core(comp, alloc) { insert(first, last); }
    fastfastmap(std::initializer_list<value_type> values, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : fastfastmap(values.begin(), values.end(), comp, alloc) {}
    // Keeps the comparator. Without it, a new container with a default one would be assigned.
    fastfastmap& operator=(std::initializer_list<value_type> values) {
        this->clear();
        insert(values.begin(), values.end());
        return *this;
    }

    template<detail::bminus::input_iterator I>
    void insert(I first, I last) {
        for (; first != last; ++first) {
            auto&& v = *first;
            try_emplace(v.first, v.second);
        }
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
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
    friend std::size_t erase_if(fastfastmap& m, P pred) { return m.remove_if([&](const auto& c) { return pred(m.tree_.key(c), m.value(c)); }); }
    friend void swap(fastfastmap& a, fastfastmap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    template<class V>
    [[gnu::always_inline]] entry_of<V> at_cursor(const cursor& c) const {
        if (c.leaf == detail::bminus::nowhere) return {};
        return {found<const Key>(this->tree_.key(c)), found<V>(*this->value_at(c.leaf, c.pos))};
    }
    template<class V>
    [[gnu::always_inline]] found<V> value_for(const Key& k) const {
        int p;
        const auto l = this->lookup(k, p);
        if (l == detail::bminus::nowhere) return {};
        return found<V>(*this->value_at(l, p));
    }
};

// fastfastmap for maps that change far more often than they are walked in order. The
// rules are those of fastwriteset, for results that refer to values too.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
using fastwritemap = fastfastmap<Key, T, Compare, Allocator, detail::bminus::write_layout<Key, T, Compare>>;

// fastwritemap with the iterators of fastmap. The rules are those of lazyset. Sorting a leaf also
// moves values, so a reference to one ends when anything walks the map, too.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
using lazymap = fastmap<Key, T, Compare, Allocator, detail::bminus::write_layout<Key, T, Compare>>;

} // namespace vibes
