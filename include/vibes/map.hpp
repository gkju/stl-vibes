#pragma once

#include "detail/failure.hpp"
#include "detail/pinned_core.hpp"

#include <memory_resource>
#include <stdexcept>

namespace vibes {

// std::map and std::multimap as of C++23. What set.hpp says about sets holds here too.
// Mapped types may be incomplete where the map is declared, keys may not.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class map : public detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator> {
    using core = detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator>;

public:
    using key_type = Key; // Some programs write map<const K, T>, though std doesn't ask for that.
    using mapped_type = T;
    using typename core::iterator;
    using typename core::const_iterator;
    VIBES_ORDERED_MEMBERS(map)

    T& at(const Key& k) { return const_cast<T&>(std::as_const(*this).at(k)); }
    const T& at(const Key& k) const {
        const auto it = this->find(k);
        if (it == this->end()) ::vibes::detail::fail<std::out_of_range>("vibes::map::at");
        return it->second;
    }
    T& operator[](const Key& k) { return this->has_only(k) ? this->only()->second : *value(k); }
    T& operator[](Key&& k) { return this->has_only(k) ? this->only()->second : *value(std::move(k)); }

    template<class... Args>
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return try_at(this->anywhere(), k, std::forward<Args>(args)...); }
    template<class... Args>
    std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) { return try_at(this->anywhere(), std::move(k), std::forward<Args>(args)...); }
    template<class... Args>
    iterator try_emplace(const_iterator hint, const Key& k, Args&&... args) { return try_at(this->near(hint), k, std::forward<Args>(args)...).first; }
    template<class... Args>
    iterator try_emplace(const_iterator hint, Key&& k, Args&&... args) { return try_at(this->near(hint), std::move(k), std::forward<Args>(args)...).first; }

    template<class M>
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) { return assign_at(this->anywhere(), k, std::forward<M>(m)); }
    template<class M>
    std::pair<iterator, bool> insert_or_assign(Key&& k, M&& m) { return assign_at(this->anywhere(), std::move(k), std::forward<M>(m)); }
    template<class M>
    iterator insert_or_assign(const_iterator hint, const Key& k, M&& m) { return assign_at(this->near(hint), k, std::forward<M>(m)).first; }
    template<class M>
    iterator insert_or_assign(const_iterator hint, Key&& k, M&& m) { return assign_at(this->near(hint), std::move(k), std::forward<M>(m)).first; }

private:
    // A pointer comes back in a register, unlike the pair of try_emplace().
    template<class K>
    std::remove_reference_t<T>* value(K&& k) { return std::addressof(try_emplace(std::forward<K>(k)).first->second); }
    template<class Find, class K, class... Args>
    std::pair<iterator, bool> try_at(Find find, K&& k, Args&&... args) {
        return this->insert_at(find, k, std::piecewise_construct, std::forward_as_tuple(std::forward<K>(k)), std::forward_as_tuple(std::forward<Args>(args)...));
    }
    template<class Find, class K, class M>
    std::pair<iterator, bool> assign_at(Find find, K&& k, M&& m) {
        typename core::cursor c;
        if (find(c, k)) {
            const iterator it = this->here(c);
            it->second = std::forward<M>(m);
            return {it, false};
        }
        return this->template add<true>(c, find, std::piecewise_construct, std::forward_as_tuple(std::forward<K>(k)), std::forward_as_tuple(std::forward<M>(m)));
    }
};
VIBES_MAP_GUIDES(map)

template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class multimap : public detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator, true> {
    using core = detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator, true>;

public:
    using key_type = Key;
    using mapped_type = T;
    VIBES_ORDERED_MEMBERS(multimap)
};
VIBES_MAP_GUIDES(multimap)

template<class K, class T, class C, class A, class P>
std::size_t erase_if(map<K, T, C, A>& m, P pred) { return detail::bminus::erase_where(m, pred); }
template<class K, class T, class C, class A, class P>
std::size_t erase_if(multimap<K, T, C, A>& m, P pred) { return detail::bminus::erase_where(m, pred); }

namespace pmr {
template<class Key, class T, class Compare = std::less<Key>>
using map = vibes::map<Key, T, Compare, std::pmr::polymorphic_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using multimap = vibes::multimap<Key, T, Compare, std::pmr::polymorphic_allocator<std::pair<const Key, T>>>;
} // namespace pmr

} // namespace vibes
