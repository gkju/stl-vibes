#pragma once

#include "detail/failure.hpp"
#include "detail/lazy_leaves.hpp"
#include "detail/values.hpp"

#include <stdexcept>

namespace vibes {
namespace detail::bminus {

// What fastmap and bare_map add in the same way. The references are valid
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

// fastmap for maps that change far more often than they are walked in order. The rules
// are those of lazyset. Sorting a leaf also moves values, so a reference to one ends when
// anything walks the map, too.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
using lazymap = fastmap<Key, T, Compare, Allocator, detail::bminus::write_layout<Key, T, Compare>>;

// Older names, only here to say what to use now.
template<class Key, class T, class... Rest>
struct fastfastmap : fastmap<Key, T, Rest...> {
    static_assert(detail::bminus::removed<Key>, "vibes::fastfastmap is gone. Use vibes::fastmap: try_emplace() returns a pair, find() and the bounds an iterator to compare with end().");
    using fastmap<Key, T, Rest...>::fastmap;
};
template<class Key, class T, class... Rest>
struct fastwritemap : fastmap<Key, T, Rest...> {
    static_assert(detail::bminus::removed<Key>, "vibes::fastwritemap is gone. Use vibes::lazymap: try_emplace() returns a pair, find() and the bounds an iterator to compare with end().");
    using fastmap<Key, T, Rest...>::fastmap;
};

} // namespace vibes
