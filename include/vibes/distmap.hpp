#pragma once

#include "detail/failure.hpp"
#include "detail/fitted.hpp"

namespace vibes {

// distset with a value for each key. Dereferencing an iterator gives a
// std::pair<const Key, T&>. The reference is valid until the next change of the map.
// Values must not use the map from their own constructors or destructors. vibes::map
// allows that.
template<class Key, class T, class Distribution = dist::uniform<>, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
class distmap : public detail::fitted<Key, T, Distribution, Compare, Allocator> {
    using base = detail::fitted<Key, T, Distribution, Compare, Allocator>;

public:
    using mapped_type = T;
    using typename base::iterator;
    using typename base::const_iterator;
    using typename base::value_type;

    using base::base;
    distmap() = default;
    template<detail::bminus::input_iterator I>
    distmap(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : base(comp, alloc) { insert(first, last); }
    distmap(std::initializer_list<value_type> values, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : distmap(values.begin(), values.end(), comp, alloc) {}

    T& at(const Key& k) { return *existing(k); }
    const T& at(const Key& k) const { return *existing(k); }
    T& operator[](const Key& k) {
        const spotted v = value_for(base::code::to(k));
        this->version_ += v.added;
        return *v.value;
    }

    std::pair<iterator, bool> insert(const value_type& v) { return this->add(v.first, v.second); }
    std::pair<iterator, bool> insert(value_type&& v) { return this->add(v.first, std::move(v.second)); }
    iterator insert(const_iterator, const value_type& v) { return insert(v).first; } // The hint is not used.
    iterator insert(const_iterator, value_type&& v) { return insert(std::move(v)).first; }
    template<detail::bminus::input_iterator I>
    void insert(I first, I last) {
        for (; first != last; ++first) {
            auto&& v = *first;
            this->add(v.first, v.second);
        }
    }
    template<class K, class... Args>
    std::pair<iterator, bool> emplace(K&& k, Args&&... args) { return this->add(Key(std::forward<K>(k)), std::forward<Args>(args)...); }
    template<class... Args>
    iterator emplace_hint(const_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }
    template<class... Args>
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return this->add(k, std::forward<Args>(args)...); }
    template<class M>
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) {
        auto r = this->add(k, std::forward<M>(m));
        if (!r.second) r.first->second = std::forward<M>(m); // Not moved from yet, as nothing was added.
        return r;
    }

    // pred takes a key and a value.
    template<class P>
    friend std::size_t erase_if(distmap& m, P pred) {
        return m.remove_if([&](const detail::spot& at) { return pred(base::code::from(m.core_.key(at)), m.core_.value(at)); });
    }
    friend void swap(distmap& a, distmap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    // These come back in registers. The place that add() returns would go through memory.
    struct spotted { T* value; bool added; };
    spotted value_for(typename base::code::bits k) {
        const auto [s, added] = this->core_.add(k);
        return {std::addressof(this->core_.value(s)), added};
    }
    T* existing(const Key& k) const {
        const detail::spot s = this->core_.find(base::code::to(k));
        if (s.at_end()) ::vibes::detail::fail<std::out_of_range>("vibes: no such key");
        return std::addressof(this->core_.value(s));
    }
};

template<class Key, class T, auto... Range>
using uniform_map = distmap<Key, T, dist::uniform<Range...>>;
template<class Key, class T, auto... Range>
using dense_map = distmap<Key, T, dist::dense<Range...>>;

} // namespace vibes
