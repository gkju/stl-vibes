#pragma once

#include "detail/failure.hpp"
#include "detail/pinned_core.hpp"

#include <memory_resource>
#include <stdexcept>

namespace vibes {

// std::map as of C++23, on a B- tree. Elements never move: references, pointers
// and iterators stay valid until their element is erased. Erased memory is reused,
// and returned to the allocator by clear() and the destructor. If a program uses
// extract, merge or node handles, the maps of that type allocate every element by
// itself, as std does (detail/nodes.hpp). Mapped types may be incomplete where the
// map is declared, keys may not. While an element is made or
// erased, its own code may insert, erase, clear or look up in the same map, but not
// swap or move it.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class map : public detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator> {
    using core = detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator>;

public:
    using key_type = Key; // Some programs write map<const K, T>, though std doesn't ask for that.
    using mapped_type = T;
    using typename core::value_type;
    using typename core::iterator;
    using typename core::const_iterator;

    class value_compare {
        friend class map;
    protected:
        Compare comp;
        explicit value_compare(Compare c) : comp(std::move(c)) {}
    public:
        bool operator()(const value_type& a, const value_type& b) const { return comp(a.first, b.first); }
    };

    using core::core;
    map() = default;
    // The core has the same constructor, but GCC 12 deduces map{...} only from one here.
    map(std::initializer_list<value_type> values, const std::type_identity_t<Compare>& comp = Compare(), const std::type_identity_t<Allocator>& alloc = Allocator())
        : core(values, comp, alloc) {}
    map(const map&) = default;
    map(map&&) = default;
    map(const map& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    map(map&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    map& operator=(const map&) = default;
    map& operator=(map&&) = default;
    map& operator=(std::initializer_list<value_type> values) {
        this->clear();
        this->insert(values);
        return *this;
    }

    value_compare value_comp() const { return value_compare(this->key_comp()); }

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

    void swap(map& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(map& a, map& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    // A pointer comes back in a register, unlike the pair of try_emplace().
    template<class K>
    std::remove_reference_t<T>* value(K&& k) { return std::addressof(try_emplace(std::forward<K>(k)).first->second); }
    template<class Find, class K, class... Args>
    std::pair<iterator, bool> try_at(Find&& find, K&& k, Args&&... args) {
        return this->insert_at(find, k, std::piecewise_construct, std::forward_as_tuple(std::forward<K>(k)), std::forward_as_tuple(std::forward<Args>(args)...));
    }
    template<class Find, class K, class M>
    std::pair<iterator, bool> assign_at(Find&& find, K&& k, M&& m) {
        typename core::cursor c;
        if (find(c, k)) {
            const iterator it = this->here(c);
            it->second = std::forward<M>(m);
            return {it, false};
        }
        return this->template add<true>(c, find, std::piecewise_construct, std::forward_as_tuple(std::forward<K>(k)), std::forward_as_tuple(std::forward<M>(m)));
    }
};

template<detail::guides::iterator I, detail::guides::not_allocator C = std::less<detail::guides::key_of<I>>, detail::guides::allocator A = std::allocator<detail::guides::pair_of<I>>>
map(I, I, C = C(), A = A()) -> map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, C, A>;
template<class K, class T, detail::guides::not_allocator C = std::less<std::remove_const_t<K>>, detail::guides::allocator A = std::allocator<std::pair<const K, T>>>
map(std::initializer_list<std::pair<K, T>>, C = C(), A = A()) -> map<std::remove_const_t<K>, T, C, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
map(I, I, A) -> map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::less<detail::guides::key_of<I>>, A>;
template<class K, class T, detail::guides::allocator A>
map(std::initializer_list<std::pair<K, T>>, A) -> map<std::remove_const_t<K>, T, std::less<std::remove_const_t<K>>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::not_allocator C = std::less<detail::guides::range_key<R>>,
         detail::guides::allocator A = std::allocator<detail::guides::range_pair<R>>>
map(std::from_range_t, R&&, C = C(), A = A()) -> map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, C, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
map(std::from_range_t, R&&, A) -> map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::less<detail::guides::range_key<R>>, A>;
#endif

// std::multimap in the same way. Equal keys lie next to each other, in the order
// in which they were added, and count(k) reads only the nodes they are in.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class multimap : public detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator, true> {
    using core = detail::bminus::pinned_core<std::remove_const_t<Key>, T, Compare, Allocator, true>;

public:
    using key_type = Key;
    using mapped_type = T;
    using typename core::value_type;

    class value_compare {
        friend class multimap;
    protected:
        Compare comp;
        explicit value_compare(Compare c) : comp(std::move(c)) {}
    public:
        bool operator()(const value_type& a, const value_type& b) const { return comp(a.first, b.first); }
    };

    using core::core;
    multimap() = default;
    // The core has the same constructor, but GCC 12 deduces multimap{...} only from one here.
    multimap(std::initializer_list<value_type> values, const std::type_identity_t<Compare>& comp = Compare(), const std::type_identity_t<Allocator>& alloc = Allocator())
        : core(values, comp, alloc) {}
    multimap(const multimap&) = default;
    multimap(multimap&&) = default;
    multimap(const multimap& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    multimap(multimap&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    multimap& operator=(const multimap&) = default;
    multimap& operator=(multimap&&) = default;
    multimap& operator=(std::initializer_list<value_type> values) {
        this->clear();
        this->insert(values);
        return *this;
    }

    value_compare value_comp() const { return value_compare(this->key_comp()); }
    void swap(multimap& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(multimap& a, multimap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::not_allocator C = std::less<detail::guides::key_of<I>>, detail::guides::allocator A = std::allocator<detail::guides::pair_of<I>>>
multimap(I, I, C = C(), A = A()) -> multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, C, A>;
template<class K, class T, detail::guides::not_allocator C = std::less<std::remove_const_t<K>>, detail::guides::allocator A = std::allocator<std::pair<const K, T>>>
multimap(std::initializer_list<std::pair<K, T>>, C = C(), A = A()) -> multimap<std::remove_const_t<K>, T, C, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
multimap(I, I, A) -> multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::less<detail::guides::key_of<I>>, A>;
template<class K, class T, detail::guides::allocator A>
multimap(std::initializer_list<std::pair<K, T>>, A) -> multimap<std::remove_const_t<K>, T, std::less<std::remove_const_t<K>>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::not_allocator C = std::less<detail::guides::range_key<R>>,
         detail::guides::allocator A = std::allocator<detail::guides::range_pair<R>>>
multimap(std::from_range_t, R&&, C = C(), A = A()) -> multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, C, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
multimap(std::from_range_t, R&&, A) -> multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::less<detail::guides::range_key<R>>, A>;
#endif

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
