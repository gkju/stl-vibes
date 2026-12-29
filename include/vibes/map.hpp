#pragma once

#include "detail/failure.hpp"
#include "detail/pinned_core.hpp"

#include <stdexcept>

namespace vibes {

// std::map as of C++11, plus try_emplace, insert_or_assign, contains,
// transparent lookup and erase_if, on a B- tree. Elements never move:
// references, pointers and iterators stay valid until their element is erased.
// There is no extract, merge or node_type. Erased memory is reused, and returned
// to the allocator by clear() and the destructor. While an element is made or
// erased, its own code may insert, erase, clear or look up in the same map, but not
// swap or move it.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class map : public detail::bminus::pinned_core<Key, T, Compare, Allocator> {
    using core = detail::bminus::pinned_core<Key, T, Compare, Allocator>;

public:
    using mapped_type = T;
    using typename core::value_type;
    using typename core::iterator;
    using typename core::const_iterator;

    class value_compare {
        friend class map;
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
    map(map&& o, const std::type_identity_t<Allocator>& alloc) : core(std::move(o), alloc) {}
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
    T& operator[](const Key& k) { return try_emplace(k).first->second; }
    T& operator[](Key&& k) { return try_emplace(std::move(k)).first->second; }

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

    friend void swap(map& a, map& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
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

template<detail::bminus::input_iterator I, class V = typename std::iterator_traits<I>::value_type, class K = std::remove_const_t<typename V::first_type>,
         class T = typename V::second_type, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
    requires(!requires { typename C::value_type; })
map(I, I, C = C(), A = A()) -> map<K, T, C, A>;
template<class K, class T, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
    requires(!requires { typename C::value_type; })
map(std::initializer_list<std::pair<K, T>>, C = C(), A = A()) -> map<std::remove_const_t<K>, T, C, A>;

// std::multimap in the same way. Equal keys lie next to each other, in the order
// in which they were added, and count(k) reads only the nodes they are in.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class multimap : public detail::bminus::pinned_core<Key, T, Compare, Allocator, true> {
    using core = detail::bminus::pinned_core<Key, T, Compare, Allocator, true>;

public:
    using mapped_type = T;
    using typename core::value_type;

    class value_compare {
        friend class multimap;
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
    multimap(multimap&& o, const std::type_identity_t<Allocator>& alloc) : core(std::move(o), alloc) {}
    multimap& operator=(const multimap&) = default;
    multimap& operator=(multimap&&) = default;
    multimap& operator=(std::initializer_list<value_type> values) {
        this->clear();
        this->insert(values);
        return *this;
    }

    value_compare value_comp() const { return value_compare(this->key_comp()); }
    friend void swap(multimap& a, multimap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::bminus::input_iterator I, class V = typename std::iterator_traits<I>::value_type, class K = std::remove_const_t<typename V::first_type>,
         class T = typename V::second_type, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
    requires(!requires { typename C::value_type; })
multimap(I, I, C = C(), A = A()) -> multimap<K, T, C, A>;
template<class K, class T, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
    requires(!requires { typename C::value_type; })
multimap(std::initializer_list<std::pair<K, T>>, C = C(), A = A()) -> multimap<std::remove_const_t<K>, T, C, A>;

template<class K, class T, class C, class A, class P>
std::size_t erase_if(map<K, T, C, A>& m, P pred) { return detail::bminus::erase_where(m, pred); }
template<class K, class T, class C, class A, class P>
std::size_t erase_if(multimap<K, T, C, A>& m, P pred) { return detail::bminus::erase_where(m, pred); }

} // namespace vibes
