#pragma once

#include "bucket_core.hpp"
#include "dense_core.hpp"

#include <initializer_list>
#include <iterator>
#include <stdexcept>

// The interface that distset and distmap share, over either core.
namespace vibes::detail {

template<class Dist> constexpr bool is_dense = false;
template<auto... V> constexpr bool is_dense<dist::dense<V...>> = true;

template<class Key, class Mapped, class Dist, class Compare, class Allocator>
struct core_for { using type = bucket_core<Key, Mapped, Dist, Compare, Allocator>; };
template<class Key, class Mapped, class Dist, class Compare, class Allocator> requires is_dense<Dist>
struct core_for<Key, Mapped, Dist, Compare, Allocator> {
    static_assert(!std::is_floating_point_v<Key>, "dist::dense is for whole numbers");
    using type = dense_core<Key, Mapped, Dist, Compare, Allocator>;
};

template<class Owner, bool Const>
class fitted_iterator {
    using core = typename Owner::core_type;
    using code = typename core::code;
    using bits = typename core::bits;
    using Key = typename Owner::key_type;
    using Mapped = typename Owner::mapped_or_none;
    static constexpr bool is_map = core::is_map;
    struct key_only { using value_type = Key; };
    struct both { using value_type = std::pair<Key, Mapped>; };

public:
    using value_type = typename std::conditional_t<is_map, both, key_only>::value_type;
    using reference = std::conditional_t<is_map, std::pair<const Key, std::conditional_t<Const, const Mapped&, Mapped&>>, Key>;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::bidirectional_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    struct pointer {
        reference value;
        std::remove_reference_t<reference>* operator->() noexcept { return std::addressof(value); }
    };

    fitted_iterator() = default;
    template<bool C> requires(Const && !C)
    fitted_iterator(const fitted_iterator<Owner, C>& o) noexcept : owner_(o.owner_), version_(o.version_), at_(o.at_), key_(o.key_) {}

    reference operator*() const {
        if constexpr (is_map) {
            const spot s = now();
            return reference(code::from(owner_->core_.key(s)), owner_->core_.value(s));
        } else {
            if (version_ == owner_->version_) [[likely]] return code::from(key_);
            return code::from(owner_->core_.key(now()));
        }
    }
    pointer operator->() const { return pointer{**this}; }

    fitted_iterator& operator++() {
        if (version_ == owner_->version_) [[likely]] return set(owner_->core_.next(at_));
        return set(owner_->core_.template bound<true>(key_));
    }
    fitted_iterator& operator--() {
        const spot s = now();
        return set(s.at_end() ? owner_->core_.last() : owner_->core_.before(owner_->core_.key(s)));
    }
    fitted_iterator operator++(int) { auto old = *this; ++*this; return old; }
    fitted_iterator operator--(int) { auto old = *this; --*this; return old; }

    friend bool operator==(const fitted_iterator& a, const fitted_iterator& b) { return a.now() == b.now(); }

private:
    template<class, bool> friend class fitted_iterator;
    template<class, class, class, class, class> friend class fitted;

    fitted_iterator(const Owner* owner, const spot& s) : owner_(owner) { set(s); }
    fitted_iterator(const Owner* owner, const spot& s, bits k) noexcept : owner_(owner), version_(owner->version_), at_(s), key_(k) {}
    fitted_iterator& set(const spot& s) {
        version_ = owner_->version_;
        at_ = s;
        if (!s.at_end()) key_ = owner_->core_.key(s);
        return *this;
    }
    // Where it is after any changes. The end stays the end.
    spot now() const {
        if (!owner_ || at_.at_end() || version_ == owner_->version_) [[likely]] return at_;
        return look(owner_, key_);
    }
    [[gnu::noinline]] static spot look(const Owner* o, bits k) { return o->core_.template bound<false>(k); }

    const Owner* owner_ = nullptr;
    std::size_t version_ = 0;
    spot at_;
    bits key_ = 0;
};

template<class Key, class Mapped, class Dist, class Compare, class Allocator>
class fitted {
    static_assert(has_order_code<Key>, "Distributions need numbers, pointers or pairs of numbers of up to 4 bytes.");
    static_assert(sorts_up<Compare, Key> || sorts_down<Compare, Key>, "Distributions need std::less or std::greater.");
    static_assert(std::is_nothrow_move_constructible_v<Mapped> && std::is_nothrow_destructible_v<Mapped>, "Values move inside the container.");
    template<class, bool> friend class fitted_iterator;
    using alloc_traits = std::allocator_traits<Allocator>;

protected:
    using core_type = typename core_for<Key, Mapped, Dist, Compare, Allocator>::type;
    using code = typename core_type::code;
    using bits = typename core_type::bits;
    static constexpr bool is_map = core_type::is_map;

public:
    using mapped_or_none = Mapped;
    using key_type = Key;
    using key_compare = Compare;
    using allocator_type = Allocator;
    using distribution_type = Dist;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using const_iterator = fitted_iterator<fitted, true>;
    using iterator = std::conditional_t<is_map, fitted_iterator<fitted, false>, const_iterator>;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;
    using value_type = typename iterator::value_type;
    using reference = typename iterator::reference;
    using const_reference = typename const_iterator::reference;

    fitted() = default;
    explicit fitted(const Compare&, const Allocator& alloc = Allocator()) : core_(alloc) {}
    explicit fitted(const Allocator& alloc) : core_(alloc) {}
    fitted(const fitted& o) : core_(alloc_traits::select_on_container_copy_construction(o.core_.allocator())) { core_.copy(o.core_); }
    fitted(fitted&& o) noexcept : core_(o.core_.allocator()) { take(o); }
    fitted& operator=(const fitted& o) {
        if (this == std::addressof(o)) return *this;
        VIBES_TRY {
            if (refill(o)) return *this;
            clear();
            if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) core_.set_allocator(o.core_.allocator());
            core_.copy(o.core_);
        } VIBES_CATCH(...) {
            core_.clear(); // What a copy that stopped halfway leaves is no valid container.
            VIBES_THROW_AGAIN;
        }
        return *this;
    }
    fitted& operator=(fitted&& o) noexcept(alloc_traits::is_always_equal::value) {
        if (this == std::addressof(o)) return *this;
        clear();
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) core_.set_allocator(o.core_.allocator());
        else if constexpr (!alloc_traits::is_always_equal::value) if (!(core_.allocator() == o.core_.allocator())) {
            o.core_.walk(o.core_.first(), nullptr, [&](bits k, auto&... value) { core_.add(k, std::move(value)...); });
            o.clear();
            return *this;
        }
        take(o);
        return *this;
    }

    allocator_type get_allocator() const noexcept { return core_.allocator(); }
    key_compare key_comp() const { return {}; }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    size_type size() const noexcept { return core_.size(); }
    // How many keys the distribution did not expect. They are kept in a tree.
    size_type outside() const noexcept { return core_.outside(); }

    bool contains(const Key& k) const { return core_.contains(code::to(k)); }
    size_type count(const Key& k) const { return contains(k); }
    iterator find(const Key& k) { return found<iterator>(k); }
    const_iterator find(const Key& k) const { return found<const_iterator>(k); }
    iterator lower_bound(const Key& k) { return iterator(this, core_.template bound<false>(code::to(k))); }
    const_iterator lower_bound(const Key& k) const { return const_iterator(this, core_.template bound<false>(code::to(k))); }
    iterator upper_bound(const Key& k) { return iterator(this, core_.template bound<true>(code::to(k))); }
    const_iterator upper_bound(const Key& k) const { return const_iterator(this, core_.template bound<true>(code::to(k))); }

    iterator begin() { return iterator(this, core_.first()); }
    const_iterator begin() const { return const_iterator(this, core_.first()); }
    const_iterator cbegin() const { return begin(); }
    iterator end() noexcept { return iterator(this, spot{}, 0); }
    const_iterator end() const noexcept { return const_iterator(this, spot{}, 0); }
    const_iterator cend() const noexcept { return end(); }
    reverse_iterator rbegin() { return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const { return const_reverse_iterator(end()); }
    const_reverse_iterator crbegin() const { return rbegin(); }
    reverse_iterator rend() { return reverse_iterator(begin()); }
    const_reverse_iterator rend() const { return const_reverse_iterator(begin()); }
    const_reverse_iterator crend() const { return rend(); }

    // Call f(key), or f(key, value), in order. f may return false to stop. Faster than
    // iterators. The second form is for keys that are not before lo, but before hi.
    template<class F>
    void for_each(F f) const { run<true>(core_.first(), nullptr, f); }
    template<class F> requires is_map
    void for_each(F f) { run<false>(core_.first(), nullptr, f); }
    template<class F>
    void for_each(const Key& lo, const Key& hi, F f) const { run_between<true>(lo, hi, f); }
    template<class F> requires is_map
    void for_each(const Key& lo, const Key& hi, F f) { run_between<false>(lo, hi, f); }

    size_type erase(const Key& k) {
        const bool gone = core_.remove(code::to(k));
        version_ += gone;
        return gone;
    }
    iterator erase(const_iterator it) {
        const bits k = core_.key(it.now());
        core_.remove(k);
        ++version_;
        return iterator(this, core_.template bound<true>(k));
    }
    iterator erase(iterator it) requires is_map { return erase(const_iterator(it)); }
    iterator erase(const_iterator from, const_iterator to) {
        const spot s = to.now(), start = from.now();
        const bool open = s.at_end();
        const bits hi = open ? 0 : core_.key(s);
        spot at = start;
        while (!at.at_end()) {
            const bits k = core_.key(at);
            if (!open && k >= hi) break;
            core_.remove(k);
            at = core_.template bound<true>(k);
        }
        ++version_;
        return iterator(this, at);
    }
    void clear() noexcept {
        core_.clear();
        ++version_;
    }
    // Make room for n keys at once, instead of growing on the way.
    void reserve(size_type n) {
        core_.reserve(n);
        ++version_;
    }
    void swap(fitted& o) noexcept(alloc_traits::is_always_equal::value) {
        fitted t(std::move(o));
        o = std::move(*this);
        *this = std::move(t);
    }

    friend bool operator==(const fitted& a, const fitted& b) {
        if (a.size() != b.size()) return false;
        spot s = b.core_.first();
        bool equal = true;
        a.core_.walk(a.core_.first(), nullptr, [&](bits k, auto&... value) {
            equal = k == b.core_.key(s);
            if constexpr (is_map) equal = equal && ((value == b.core_.value(s)) && ...);
            if (equal) s = b.core_.next(s);
            return equal;
        });
        return equal;
    }

    const core_type& inspect() const noexcept { return core_; } // For tests and tuning.

protected:
    template<class... Args>
    std::pair<iterator, bool> add(const Key& k, Args&&... args) {
        const bits b = code::to(k);
        const auto [s, added] = core_.add(b, std::forward<Args>(args)...);
        version_ += added;
        return {iterator(this, s, b), added};
    }
    template<class P>
    size_type remove_if(P pred) {
        const size_type before = size();
        spot s = core_.first();
        while (!s.at_end()) {
            const bits k = core_.key(s);
            if (pred(s)) {
                core_.remove(k);
                s = core_.template bound<true>(k);
            } else s = core_.next(s);
        }
        ++version_;
        return before - size();
    }

    core_type core_;
    std::size_t version_ = 0; // Counts changes, so that iterators notice them.

private:
    template<class It>
    It found(const Key& k) const {
        const bits b = code::to(k);
        return It(this, core_.find(b), b);
    }
    // Become a copy of o in the memory that is there, if that is possible.
    bool refill(const fitted& o) {
        if constexpr (requires { core_.refill(o.core_); }) {
            // An allocator that also has to be copied is rare.
            if constexpr (!alloc_traits::is_always_equal::value || !std::is_empty_v<Allocator>) if (alloc_traits::propagate_on_container_copy_assignment::value || !(core_.allocator() == o.core_.allocator())) return false;
            ++version_;
            return core_.refill(o.core_);
        } else return false;
    }
    void take(fitted& o) noexcept {
        core_.steal(o.core_);
        ++version_;
        ++o.version_;
    }
    template<bool Const, class F>
    void run(const spot& s, const bits* hi, F& f) const {
        core_.walk(s, hi, [&](bits k, auto&... value) -> decltype(auto) {
            if constexpr (Const) return f(code::from(k), std::as_const(value)...);
            else return f(code::from(k), value...);
        });
    }
    template<bool Const, class F>
    void run_between(const Key& lo, const Key& hi, F& f) const {
        const bits a = code::to(lo), b = code::to(hi);
        if (a < b) run<Const>(core_.template bound<false>(a), &b, f);
    }
};

} // namespace vibes::detail
