#pragma once

#include "fast_unordered.hpp"

#include <functional>
#include <memory>
#include <span>

namespace vibes {

template<class Key, class T, std::size_t N, class Rest>
class smallmap;

namespace detail {

template<class Map, bool Const>
class small_iterator {
    using rest = std::conditional_t<Const, typename Map::rest_type::const_iterator, typename Map::rest_type::iterator>;
    using cell = std::conditional_t<Const, const typename Map::cell, typename Map::cell>;
    using mapped = std::conditional_t<Const, const typename Map::mapped_type, typename Map::mapped_type>;

public:
    using iterator_category = std::input_iterator_tag;
    using iterator_concept = std::forward_iterator_tag;
    using value_type = std::pair<typename Map::key_type, typename Map::mapped_type>;
    using difference_type = std::ptrdiff_t;
    using reference = std::pair<const typename Map::key_type&, mapped&>;
    struct pointer {
        reference value;
        const reference* operator->() const noexcept { return std::addressof(value); }
    };

    small_iterator() = default;
    template<bool C> requires(Const && !C)
    small_iterator(const small_iterator<Map, C>& o) : at_(o.at_), rest_(o.rest_) {}

    reference operator*() const {
        if (at_) [[likely]] return reference(at_->first, at_->second);
        auto&& e = *rest_;
        return reference(e.first, e.second);
    }
    pointer operator->() const { return {**this}; }
    small_iterator& operator++() {
        if (at_) [[likely]] ++at_;
        else ++rest_;
        return *this;
    }
    small_iterator operator++(int) { small_iterator old = *this; ++*this; return old; }
    friend bool operator==(const small_iterator& a, const small_iterator& b) { return a.at_ == b.at_ && (a.at_ || a.rest_ == b.rest_); }

private:
    template<class, class, std::size_t, class> friend class ::vibes::smallmap;
    template<class, bool> friend class small_iterator;
    explicit small_iterator(cell* at) noexcept : at_(at) {}
    explicit small_iterator(rest it) : rest_(std::move(it)) {}

    cell* at_ = nullptr; // Null if there is a table.
    rest rest_{};
};

} // namespace detail

// A map for programs with very many maps that nearly always hold only a few elements, such as the terms of a
// symbolic expression or the edges at a vertex. The first N elements lie in the object itself, so there is nothing
// to allocate, hash or free. With one more all of them move to a Rest, and stay there until clear().
//
// The price: the object is as large as N elements even when it is empty, moving or swapping it moves the elements,
// and any insertion or erasure ends all iterators, pointers and references. erase() returns where to go on.
// The order means nothing. Keys are compared with Rest's key_equal.
template<class Key, class T, std::size_t N = 2, class Rest = fast_unordered_map<Key, T>>
class smallmap {
    static_assert(N > 0 && N < 255);
    static_assert(std::is_nothrow_move_constructible_v<Key> && std::is_nothrow_move_constructible_v<T>, "Elements move, and must not throw then. Use vibes::unordered_map if they can.");
    using equal = typename Rest::key_equal;
    template<class, bool> friend class detail::small_iterator;

public:
    using rest_type = Rest;
    using key_type = Key;
    using mapped_type = T;
    using value_type = std::pair<const Key, T>;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using iterator = detail::small_iterator<smallmap, false>;
    using const_iterator = detail::small_iterator<smallmap, true>;
    static constexpr std::size_t inline_capacity = N;

    smallmap() noexcept {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    smallmap(I first, I last) : smallmap() { insert(first, last); }
    smallmap(std::initializer_list<value_type> values) : smallmap(values.begin(), values.end()) {}
    smallmap(const smallmap& o) : smallmap() {
        if (o.many()) become(o.rest_);
        else for (const cell& c : o.cells()) {
            std::construct_at(cells_ + count_, c);
            ++count_;
        }
    }
    smallmap(smallmap&& o) noexcept(std::is_nothrow_move_constructible_v<Rest>) : smallmap() { take(o); }
    ~smallmap() { drop(); }
    smallmap& operator=(const smallmap& o) {
        if (this != std::addressof(o)) {
            smallmap copy(o);
            drop();
            take(copy);
        }
        return *this;
    }
    smallmap& operator=(smallmap&& o) noexcept(std::is_nothrow_move_constructible_v<Rest>) {
        if (this != std::addressof(o)) {
            drop();
            take(o);
        }
        return *this;
    }
    smallmap& operator=(std::initializer_list<value_type> values) { return *this = smallmap(values); }

    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    size_type size() const noexcept { return many() ? rest_.size() : count_; }
    void clear() noexcept { drop(); }
    void swap(smallmap& o) noexcept(std::is_nothrow_move_constructible_v<Rest>) {
        smallmap old(std::move(o));
        o.take(*this);
        take(old);
    }
    friend void swap(smallmap& a, smallmap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

    iterator begin() { return many() ? iterator(rest_.begin()) : iterator(cells_); }
    const_iterator begin() const { return many() ? const_iterator(rest_.begin()) : const_iterator(cells_); }
    const_iterator cbegin() const { return begin(); }
    iterator end() { return many() ? iterator(rest_.end()) : iterator(cells_ + count_); }
    const_iterator end() const { return many() ? const_iterator(rest_.end()) : const_iterator(cells_ + count_); }
    const_iterator cend() const { return end(); }

    iterator find(const Key& k) { return many() ? iterator(rest_.find(k)) : iterator(cells_ + place(k)); }
    const_iterator find(const Key& k) const { return many() ? const_iterator(rest_.find(k)) : const_iterator(cells_ + place(k)); }
    bool contains(const Key& k) const { return many() ? rest_.contains(k) : place(k) != count_; }
    size_type count(const Key& k) const { return contains(k); }
    T& at(const Key& k) {
        if (many()) return rest_.at(k);
        const std::size_t p = place(k);
        if (p == count_) detail::fail<std::out_of_range>("vibes: no such key");
        return cells_[p].second;
    }
    const T& at(const Key& k) const { return const_cast<smallmap*>(this)->at(k); }
    T& operator[](const Key& k) { return try_emplace(k).first->second; }
    T& operator[](Key&& k) { return try_emplace(std::move(k)).first->second; }
    // f(key, value).
    template<class F>
    void for_each(F f) const { for (const_iterator i = begin(), last = end(); i != last; ++i) f(i->first, i->second); }
    template<class F>
    void for_each(F f) { for (iterator i = begin(), last = end(); i != last; ++i) f(i->first, i->second); }

    template<class... Args>
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return add(k, std::forward<Args>(args)...); }
    template<class... Args>
    std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) { return add(std::move(k), std::forward<Args>(args)...); }
    std::pair<iterator, bool> insert(const value_type& v) { return add(v.first, v.second); }
    std::pair<iterator, bool> insert(value_type&& v) { return add(v.first, std::move(v.second)); }
    template<class P> requires(std::is_constructible_v<std::pair<Key, T>, P &&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    std::pair<iterator, bool> insert(P&& p) { return emplace(std::forward<P>(p)); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) emplace(*first); }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) {
        if constexpr (detail::hashing::first_of_two<Key, Args...>) return add(std::forward<Args>(args)...);
        else {
            std::pair<Key, T> v(std::forward<Args>(args)...);
            return add(std::move(v.first), std::move(v.second));
        }
    }
    template<class K, class M>
    std::pair<iterator, bool> insert_or_assign(K&& k, M&& m) {
        const auto r = add(std::forward<K>(k), std::forward<M>(m));
        if (!r.second) r.first->second = std::forward<M>(m); // Not moved from yet, as nothing was added.
        return r;
    }

    size_type erase(const Key& k) {
        if (many()) return rest_.erase(k);
        const std::size_t p = place(k);
        if (p == count_) return 0;
        erase_cell(p);
        return 1;
    }
    // The element after it, or the end.
    iterator erase(iterator it) {
        if (many()) return iterator(rest_.erase(it.rest_));
        erase_cell(static_cast<std::size_t>(it.at_ - cells_));
        return it;
    }
    // pred takes an element.
    template<class P>
    friend size_type erase_if(smallmap& m, P pred) {
        const size_type before = m.size();
        for (iterator i = m.begin(); i != m.end();) {
            if (pred(*i)) i = m.erase(i);
            else ++i;
        }
        return before - m.size();
    }
    friend bool operator==(const smallmap& a, const smallmap& b) {
        if (a.size() != b.size()) return false;
        for (const auto& [k, v] : a) {
            const const_iterator i = b.find(k);
            if (i == b.end() || !(i->second == v)) return false;
        }
        return true;
    }

private:
    using cell = std::pair<Key, T>;

    bool many() const noexcept { return count_ > N; }
    std::span<cell> cells() noexcept { return {cells_, count_}; }
    std::span<const cell> cells() const noexcept { return {cells_, count_}; }
    // Where k is, or count_.
    std::size_t place(const Key& k) const {
        for (std::size_t i = 0; i < count_; ++i) if (equal()(cells_[i].first, k)) return i;
        return count_;
    }
    template<class K, class... Args>
    std::pair<iterator, bool> add(K&& k, Args&&... args) {
        if (!many()) [[likely]] {
            if (const std::size_t p = place(k); p != count_) return {iterator(cells_ + p), false};
            if (count_ < N) [[likely]] {
                cell* const c = std::construct_at(cells_ + count_, std::piecewise_construct, std::forward_as_tuple(std::forward<K>(k)), std::forward_as_tuple(std::forward<Args>(args)...));
                ++count_;
                return {iterator(c), true};
            }
            return {spill(Key(std::forward<K>(k)), T(std::forward<Args>(args)...)), true};
        }
        const auto r = rest_.try_emplace(std::forward<K>(k), std::forward<Args>(args)...);
        return {iterator(r.first), r.second};
    }
    [[gnu::noinline, gnu::cold]] iterator spill(Key k, T v) {
        smallmap few;
        few.take(*this);
        iterator added;
        VIBES_TRY {
            std::construct_at(std::addressof(rest_));
            count_ = N + 1;
            rest_.reserve(N + 1);
            for (cell& c : few.cells()) rest_.try_emplace(std::move(c.first), std::move(c.second));
            added = iterator(rest_.try_emplace(std::move(k), std::move(v)).first);
        } VIBES_CATCH(...) {
            take_back(few);
            VIBES_THROW_AGAIN;
        }
        return added;
    }
    // Memory ran out on the way to a table. Some elements are there already, and the others still in few.
    void take_back(smallmap& few) noexcept {
        if (!many()) return take(few);
        const std::size_t there = rest_.size();
        if (there > N) return; // The new element is there too, and only the iterator to it could not be made.
        smallmap all;
        const auto keep = [&](const Key& k, T& v) {
            std::construct_at(all.cells_ + all.count_, std::move(const_cast<Key&>(k)), std::move(v));
            ++all.count_;
        };
        if constexpr (requires { rest_.for_each(keep); }) rest_.for_each(keep); // Its iterators may copy keys.
        else for (auto&& e : rest_) keep(e.first, e.second);
        for (std::size_t i = there; i < few.count_; ++i) keep(few.cells_[i].first, few.cells_[i].second);
        drop();
        take_cells(all);
    }
    void erase_cell(std::size_t p) noexcept {
        const std::size_t last = count_ - 1u;
        std::destroy_at(cells_ + p);
        if (p != last) {
            std::construct_at(cells_ + p, std::move(cells_[last]));
            std::destroy_at(cells_ + last);
        }
        --count_;
    }
    void drop() noexcept {
        if (many()) std::destroy_at(std::addressof(rest_));
        else std::destroy_n(cells_, count_);
        count_ = 0;
    }
    template<class R>
    void become(R&& all) {
        std::construct_at(std::addressof(rest_), std::forward<R>(all));
        count_ = N + 1;
    }
    // This map is empty and has no table. Afterwards o is like that.
    void take(smallmap& o) {
        if (o.many()) become(std::move(o.rest_));
        else take_cells(o);
        o.drop();
    }
    void take_cells(smallmap& o) noexcept {
        for (; count_ < o.count_; ++count_) std::construct_at(cells_ + count_, std::move(o.cells_[count_]));
    }

    union {
        cell cells_[N];
        Rest rest_;
    };
    unsigned char count_ = 0; // N + 1 if there is a table.
};

} // namespace vibes
