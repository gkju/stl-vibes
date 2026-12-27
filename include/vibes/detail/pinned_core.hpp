#pragma once

#include "bminus_tree.hpp"

#include <compare>
#include <concepts>
#include <initializer_list>
#include <iterator>
#include <tuple>

// What vibes::set, map, multiset and multimap share. Elements live in blocks that
// never move and the tree orders pointers to them, so references, pointers and
// iterators stay valid as the standard asks. See wiki/bminus.md.
namespace vibes::detail::bminus {

// An element and the leaf that lists it. The end of a container is a link with
// no value, and its home is the tree itself, with bit 0 set.
struct link { void* home; };
template<class T>
struct element : link {
    union { T value; };
    element() noexcept {}
    ~element() {}
};

template<class Key, class Mapped> // void for sets.
struct pinned_value {
    using type = std::pair<const Key, Mapped>;
    static const Key& key(const type& v) noexcept { return v.first; }
};
template<class Key>
struct pinned_value<Key, void> {
    using type = Key;
    static const Key& key(const type& v) noexcept { return v; }
};

template<class Key, class Mapped, class Compare>
struct pinned_layout {
    static constexpr bool pinned = true;
    static constexpr bool items_are_leaves = false;
    // Keys up to this size are copied into the tree. Others are read where they live.
    static constexpr std::size_t largest_copy = 16;
    static constexpr guide leaf_guide = pick_guide<Key, Compare>(largest_copy);
    static constexpr guide inner_guide = leaf_guide;
    static constexpr direction dir = direction_of<Compare, Key>;

    using key_type = Key;
    using end_type = link;
    using traits = pinned_value<Key, Mapped>;
    using value_type = typename traits::type;
    using element = bminus::element<value_type>;
    using inner_slot = typename guide_slot<leaf_guide, Key>::type;
    static constexpr bool decides = leaf_guide == guide::number || leaf_guide == guide::copy;
    using inner_item = std::conditional_t<decides, none, link*>;

    struct alignas(64) leaf {
        guides<inner_slot, leaf_guide == guide::number || leaf_guide == guide::prefix, dir> keys;
        cells<link*> items;
        void* parent;

        void clear() noexcept { keys.clear(); }
        // Iterators may still look at a freed leaf, and must find count == 0.
        void* free_link() const noexcept { return parent; }
        void set_free_link(void* p) noexcept {
            keys.count = 0;
            parent = p;
        }
    };

    static const Key& key_of(const link* e) noexcept { return traits::key(static_cast<const element*>(e)->value); }
    static const Key& key(const leaf& l, int i) noexcept {
        if constexpr (decides) return l.keys[i];
        else return key_of(l.items[i]);
    }
    static const Key& item_key(const auto&, link* e) noexcept { return key_of(e); }
    static inner_slot slot_of(const Key& k) noexcept {
        if constexpr (decides) return k;
        else if constexpr (leaf_guide == guide::prefix) return prefix_of(std::string_view(k));
        else return {};
    }
    static inner_item last_item(const leaf& l, void*) noexcept {
        if constexpr (decides) return {};
        else return l.items[l.keys.count - 1];
    }

    static void put(leaf& l, int p, void* handle, link* e) noexcept {
        l.keys.make(p, slot_of(key_of(e)));
        l.items.make(p, e);
        e->home = handle;
    }
    static void open(leaf& l, int p, int n = 1) noexcept {
        l.keys.move_up(p, l.keys.count, n);
        l.items.move_up(p, l.keys.count, n);
    }
    static void close(leaf& l, int p, int n) noexcept {
        l.keys.move_down(p + n, l.keys.count, n);
        l.items.move_down(p + n, l.keys.count, n);
    }
    static void move(leaf& to, int p, leaf& from, int i, int n, void* to_handle) noexcept {
        to.keys.take(p, from.keys, i, n);
        to.items.take(p, from.items, i, n);
        for (int j = p; j < p + n; ++j) to.items[j]->home = to_handle;
    }
};

template<class Key, class Mapped, class Compare, class Allocator, bool Multi>
class pinned_core;

template<class Layout, bool Const>
class pinned_iterator {
    using leaf = typename Layout::leaf;
    using tree = bminus::tree<Layout>;

public:
    using iterator_category = std::bidirectional_iterator_tag;
    using value_type = typename Layout::value_type;
    using difference_type = std::ptrdiff_t;
    using reference = std::conditional_t<Const, const value_type&, value_type&>;
    using pointer = std::remove_reference_t<reference>*;

    pinned_iterator() = default;
    template<bool C> requires(Const && !C)
    pinned_iterator(const pinned_iterator<Layout, C>& o) noexcept : item_(o.item_), where_(o.where_) {}

    reference operator*() const noexcept { return static_cast<typename Layout::element*>(item_)->value; }
    pointer operator->() const noexcept { return std::addressof(**this); }

    pinned_iterator& operator++() noexcept {
        const int p = (current() ? pos() : relocate()) + 1;
        const leaf* l = at();
        if (p < l->keys.count) [[likely]] {
            item_ = l->items[p];
            ++where_;
        } else *this = after(at());
        return *this;
    }
    pinned_iterator& operator--() noexcept {
        if (!current()) [[unlikely]] {
            if (tree::tagged(item_->home)) { // The end.
                const tree* t = tree::untag(item_->home);
                typename tree::cursor c;
                t->last(c);
                return *this = pinned_iterator(static_cast<leaf*>(c.leaf), c.pos);
            }
            relocate();
        }
        leaf* l = at();
        if (pos() > 0) return *this = pinned_iterator(l, pos() - 1);
        void* top = nullptr;
        l = tree::template beside<false>(l, top);
        return *this = pinned_iterator(l, l->keys.count - 1);
    }
    pinned_iterator operator++(int) noexcept { auto old = *this; ++*this; return old; }
    pinned_iterator operator--(int) noexcept { auto old = *this; --*this; return old; }

    friend bool operator==(const pinned_iterator& a, const pinned_iterator& b) noexcept { return a.item_ == b.item_; }

private:
    template<class, bool> friend class pinned_iterator;
    template<class, class, class, class, bool> friend class pinned_core;

    explicit pinned_iterator(link* end) noexcept : item_(end) {}
    pinned_iterator(link* e, std::uintptr_t where) noexcept : item_(e), where_(where) {}
    pinned_iterator(leaf* l, int p) noexcept
        : item_(l->items[p]), where_(reinterpret_cast<std::uintptr_t>(l) | static_cast<std::uintptr_t>(p)) {}

    // The start of the leaf after l, or the end.
    static pinned_iterator after(leaf* l) noexcept {
        void* top = nullptr;
        if (leaf* next = tree::template beside<true>(l, top)) return pinned_iterator(next, 0);
        return pinned_iterator(tree::untag(top)->end_link());
    }

    leaf* at() const noexcept { return reinterpret_cast<leaf*>(where_ & ~std::uintptr_t{63}); }
    int pos() const noexcept { return static_cast<int>(where_ & 63); }

    // Whether the remembered place still lists this element. Usually it does,
    // and the check is a branch, so the CPU follows the leaf without waiting for
    // the element to arrive from memory. Leaves are not returned to the
    // allocator while an element is alive, so looking is always allowed.
    bool current() const noexcept {
        const leaf* l = at();
        return l && pos() < l->keys.count && l->items[pos()] == item_;
    }
    // The element moved to another place in the tree. Its home knows the leaf.
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold]]
#endif
    int relocate() noexcept {
        auto* l = static_cast<leaf*>(item_->home);
        const int p = find_cell<link*>(l->items.at, l->keys.count, item_);
        where_ = reinterpret_cast<std::uintptr_t>(l) | static_cast<std::uintptr_t>(p);
        return p;
    }

    link* item_ = nullptr;
    std::uintptr_t where_ = 0; // Leaf address, with the position in its low 6 bits.
};

template<class Key, class Mapped, class Compare, class Allocator, bool Multi = false> // Multi allows equal keys.
class pinned_core {
protected:
    using layout = pinned_layout<Key, Mapped, Compare>;
    using tree = bminus::tree<layout>;
    using leaf = typename layout::leaf;
    using cursor = typename tree::cursor;
    using element = typename layout::element;
    using alloc_traits = std::allocator_traits<Allocator>;
    static constexpr bool is_map = !std::is_void_v<Mapped>;

    template<class> friend struct inspect; // Defined by the tests.

public:
    using core_type = pinned_core; // For the tests.
    static constexpr bool multi = Multi;
    using key_type = Key;
    using value_type = typename layout::value_type;
    using key_compare = Compare;
    using allocator_type = Allocator;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = const value_type&;
    using pointer = typename alloc_traits::pointer;
    using const_pointer = typename alloc_traits::const_pointer;
    using const_iterator = pinned_iterator<layout, true>;
    using iterator = pinned_iterator<layout, !is_map>;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

protected:
    // What an insertion without a hint returns.
    using inserted = std::conditional_t<multi, iterator, std::pair<iterator, bool>>;

public:
    // ------------------------------------------------- construction

    pinned_core() noexcept(std::is_nothrow_default_constructible_v<Allocator> && std::is_nothrow_default_constructible_v<Compare>)
        requires std::default_initializable<Compare> && std::default_initializable<Allocator> : comp_(), alloc_() {}
    explicit pinned_core(const Compare& comp, const Allocator& alloc = Allocator()) : comp_(comp), alloc_(alloc) {}
    explicit pinned_core(const Allocator& alloc) : comp_(), alloc_(alloc) {}

    template<input_iterator I>
    pinned_core(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : pinned_core(comp, alloc) { insert(first, last); }
    template<input_iterator I>
    pinned_core(I first, I last, const Allocator& alloc) : pinned_core(first, last, Compare(), alloc) {}
    pinned_core(std::initializer_list<value_type> values, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : pinned_core(values.begin(), values.end(), comp, alloc) {}
    pinned_core(std::initializer_list<value_type> values, const Allocator& alloc) : pinned_core(values, Compare(), alloc) {}

    pinned_core(const pinned_core& o)
        : pinned_core(o.comp_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { append_copy(o); }
    pinned_core(const pinned_core& o, const std::type_identity_t<Allocator>& alloc) : pinned_core(o.comp_, alloc) { append_copy(o); }

    pinned_core(pinned_core&& o) noexcept(std::is_nothrow_copy_constructible_v<Compare>) : comp_(o.comp_), alloc_(std::move(o.alloc_)) { steal(o); }
    pinned_core(pinned_core&& o, const std::type_identity_t<Allocator>& alloc) : pinned_core(o.comp_, alloc) {
        if (same_alloc(o)) steal(o);
        else append_move(o);
    }
    ~pinned_core() { clear(); }

    pinned_core& operator=(const pinned_core& o) {
        if (this == std::addressof(o)) return *this;
        clear();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        comp_ = o.comp_;
        append_copy(o);
        return *this;
    }
    pinned_core& operator=(pinned_core&& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_move_assignable_v<Compare>) {
        if (this == std::addressof(o)) return *this;
        clear();
        comp_ = std::move(o.comp_);
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) {
            alloc_ = std::move(o.alloc_);
            steal(o);
        } else if (same_alloc(o)) steal(o);
        else append_move(o);
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    key_compare key_comp() const { return comp_; }

    // ---------------------------------------------------- iteration

    iterator begin() noexcept { return first<iterator>(); }
    const_iterator begin() const noexcept { return first<const_iterator>(); }
    const_iterator cbegin() const noexcept { return begin(); }
    iterator end() noexcept { return iterator(tree_.end_link()); }
    const_iterator end() const noexcept { return const_iterator(tree_.end_link()); }
    const_iterator cend() const noexcept { return end(); }
    reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
    const_reverse_iterator crbegin() const noexcept { return rbegin(); }
    reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
    const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
    const_reverse_iterator crend() const noexcept { return rend(); }

    [[nodiscard]] bool empty() const noexcept { return tree_.empty(); }
    size_type size() const noexcept { return tree_.size(); }
    size_type max_size() const noexcept { return static_cast<size_type>(std::numeric_limits<difference_type>::max()) / sizeof(element); }

    // ------------------------------------------------------- lookup

    iterator find(const Key& k) { return find_key<iterator>(k); }
    const_iterator find(const Key& k) const { return find_key<const_iterator>(k); }
    bool contains(const Key& k) const { int p; return tree_.lookup(k, comp_, p) != nullptr; }
    size_type count(const Key& k) const {
        if constexpr (multi) return count_like(k);
        else return contains(k);
    }
    iterator lower_bound(const Key& k) { return bound<iterator, false>(k); }
    const_iterator lower_bound(const Key& k) const { return bound<const_iterator, false>(k); }
    iterator upper_bound(const Key& k) { return bound<iterator, true>(k); }
    const_iterator upper_bound(const Key& k) const { return bound<const_iterator, true>(k); }
    std::pair<iterator, iterator> equal_range(const Key& k) { return range<iterator>(k); }
    std::pair<const_iterator, const_iterator> equal_range(const Key& k) const { return range<const_iterator>(k); }

    // A transparent query may match several elements, even with unique keys.
    template<class Q> requires transparent<Compare>
    iterator lower_bound(const Q& q) { return bound<iterator, false>(q); }
    template<class Q> requires transparent<Compare>
    const_iterator lower_bound(const Q& q) const { return bound<const_iterator, false>(q); }
    template<class Q> requires transparent<Compare>
    iterator upper_bound(const Q& q) { return bound<iterator, true>(q); }
    template<class Q> requires transparent<Compare>
    const_iterator upper_bound(const Q& q) const { return bound<const_iterator, true>(q); }
    template<class Q> requires transparent<Compare>
    std::pair<iterator, iterator> equal_range(const Q& q) { return range<iterator>(q); }
    template<class Q> requires transparent<Compare>
    std::pair<const_iterator, const_iterator> equal_range(const Q& q) const { return range<const_iterator>(q); }
    template<class Q> requires transparent<Compare>
    iterator find(const Q& q) { return find_like<iterator>(q); }
    template<class Q> requires transparent<Compare>
    const_iterator find(const Q& q) const { return find_like<const_iterator>(q); }
    template<class Q> requires transparent<Compare>
    bool contains(const Q& q) const { return find(q) != end(); }
    template<class Q> requires transparent<Compare>
    size_type count(const Q& q) const { return count_like(q); }

    // ---------------------------------------------------- insertion

    // Equal keys keep the order in which they came. A hint puts the new element as
    // close as possible before it.
    inserted insert(const value_type& v) { return result(insert_at(anywhere(), layout::traits::key(v), v)); }
    inserted insert(value_type&& v) { return result(insert_at(anywhere(), layout::traits::key(v), std::move(v))); }
    iterator insert(const_iterator hint, const value_type& v) { return insert_at(near(hint), layout::traits::key(v), v).first; }
    iterator insert(const_iterator hint, value_type&& v) { return insert_at(near(hint), layout::traits::key(v), std::move(v)).first; }
    template<class P> requires(is_map && std::constructible_from<value_type, P&&> && !std::same_as<std::remove_cvref_t<P>, value_type>)
    inserted insert(P&& p) { return emplace(std::forward<P>(p)); }
    template<class P> requires(is_map && std::constructible_from<value_type, P&&> && !std::same_as<std::remove_cvref_t<P>, value_type>)
    iterator insert(const_iterator hint, P&& p) { return emplace_hint(hint, std::forward<P>(p)); }
    template<input_iterator I>
    void insert(I first, I last) { for (; first != last; ++first) emplace_hint(end(), *first); }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }

    template<class... Args>
    inserted emplace(Args&&... args) { return result(emplace_at(anywhere(), std::forward<Args>(args)...)); }
    template<class... Args>
    iterator emplace_hint(const_iterator hint, Args&&... args) { return emplace_at(near(hint), std::forward<Args>(args)...).first; }

    // ------------------------------------------------------ removal

    iterator erase(const_iterator pos) noexcept {
        const int p = pos.current() ? pos.pos() : pos.relocate();
        return erase_run(pos.at(), p, 1);
    }
    iterator erase(iterator pos) noexcept requires(is_map) { return erase(const_iterator(pos)); }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        if (first == last) return iterator(last.item_, last.where_);
        if (first == begin() && last == end()) {
            clear();
            return end();
        }
        while (first != last) {
            const int p = first.current() ? first.pos() : first.relocate();
            leaf* l = first.at();
            int e = l->keys.count;
            if (last.item_->home == l) e = last.current() ? last.pos() : last.relocate();
            first = erase_run(l, p, e - p);
        }
        return iterator(first.item_, first.where_);
    }
    size_type erase(const Key& k) {
        if constexpr (multi) {
            const size_type before = size();
            const auto [lo, hi] = range<const_iterator>(k);
            erase(lo, hi);
            return before - size();
        }
        cursor c;
        if (!tree_.locate(c, k, comp_)) return 0;
        destroy(tree_.at(c.leaf).items[c.pos]);
        tree_.erase(c, 1);
        return 1;
    }

    void clear() noexcept {
        constexpr bool by_hand = requires(Allocator& a, value_type* v) { a.destroy(v); };
        if constexpr (!std::is_trivially_destructible_v<value_type> || by_hand) {
            cursor c;
            for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {
                leaf& l = tree_.at(c.leaf);
                for (int i = 0; i < l.keys.count; ++i) destroy(l.items[i]);
            }
        }
        elements_.release(alloc_);
        tree_.release(alloc_);
    }

    void swap(pinned_core& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_swappable_v<Compare>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(comp_, o.comp_);
        swap(elements_, o.elements_);
        swap(tree_, o.tree_);
    }

    friend bool operator==(const pinned_core& a, const pinned_core& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }
    friend auto operator<=>(const pinned_core& a, const pinned_core& b) {
        const auto by = []<class T>(const T& x, const T& y) {
            if constexpr (std::three_way_comparable<T>) return x <=> y;
            else return x < y ? std::weak_ordering::less : y < x ? std::weak_ordering::greater : std::weak_ordering::equivalent;
        };
        return std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end(), [&](const value_type& x, const value_type& y) {
            if constexpr (!is_map) return by(x, y);
            else {
                using result = std::common_comparison_category_t<decltype(by(x.first, y.first)), decltype(by(x.second, y.second))>;
                const result r = by(x.first, y.first);
                return r != 0 ? r : result(by(x.second, y.second));
            }
        });
    }

protected:
    // ------------------------------------------------ finding a place

    // Both kinds of search fill the cursor and return whether the key is there and
    // must not be added again. The path is complete whenever the leaf is full.
    auto anywhere() const noexcept {
        return [this](cursor& c, const Key& k) {
            if constexpr (multi) return place<true>(c, k);
            else return tree_.locate(c, k, comp_);
        };
    }
    // Before the keys equal to k, or with Inclusive after them.
    template<bool Inclusive>
    bool place(cursor& c, const Key& k) const {
        c.leaf = nullptr;
        c.pos = 0;
        if (!tree_.empty()) tree_.template seek<Inclusive>(c, k, comp_);
        return false;
    }

    // Constant time when k belongs immediately before the hint.
    auto near(const_iterator hint) const noexcept {
        return [this, hint](cursor& c, const Key& k) mutable {
            // Whether an element with key b may directly follow one with key a.
            const auto follows = [this](const Key& b, const Key& a) { return multi ? !comp_(b, a) : comp_(a, b); };
            if (tree_.empty()) return anywhere()(c, k);
            if (hint.item_ == tree_.end_link()) {
                tree_.last(c);
                if (!follows(k, tree_.key(c))) return anywhere()(c, k);
                ++c.pos;
                return false;
            }
            if (!follows(key_of(hint), k)) {
                if constexpr (multi) return place<false>(c, k); // All equal keys come after the hint.
                else return anywhere()(c, k);
            }
            if (hint.item_ != first<const_iterator>().item_ && !follows(k, key_of(std::prev(hint)))) return anywhere()(c, k);
            c.pos = hint.current() ? hint.pos() : hint.relocate();
            c.leaf = hint.at();
            if (tree_.full(c.leaf)) tree_.climb(c);
            return false;
        };
    }
    static const Key& key_of(const const_iterator& it) noexcept { return layout::key_of(it.item_); }

    template<class It>
    It first() const noexcept { return empty() ? It(tree_.end_link()) : It(static_cast<leaf*>(tree_.front()), 0); }
    template<class It>
    It find_key(const Key& k) const {
        int p;
        void* l = tree_.lookup(k, comp_, p);
        return l ? It(static_cast<leaf*>(l), p) : It(tree_.end_link());
    }
    template<class It, bool Inclusive, class Q>
    It bound(const Q& q) const {
        if (empty()) return It(tree_.end_link());
        cursor c;
        tree_.template seek<Inclusive>(c, q, comp_);
        tree_.settle(c);
        return c.leaf ? It(static_cast<leaf*>(c.leaf), c.pos) : It(tree_.end_link());
    }
    template<class It, class Q>
    std::pair<It, It> range(const Q& q) const {
        if constexpr (!multi && std::is_same_v<Q, Key>) {
            const It lo = bound<It, false>(q);
            It hi = lo;
            if (lo.item_ != tree_.end_link() && !comp_(q, layout::key_of(lo.item_))) ++hi;
            return {lo, hi};
        } else {
            const auto [lo, hi] = cursors(q);
            const auto at = [&](const cursor& c) { return c.leaf ? It(static_cast<leaf*>(c.leaf), c.pos) : It(tree_.end_link()); };
            return {at(lo), at(hi)};
        }
    }
    // Both ends of the elements equal to q.
    template<class Q>
    std::pair<cursor, cursor> cursors(const Q& q) const {
        std::pair<cursor, cursor> r;
        auto& [lo, hi] = r;
        lo.leaf = hi.leaf = nullptr;
        lo.pos = hi.pos = 0;
        if (empty()) return r;
        tree_.template seek<false>(lo, q, comp_);
        hi = lo;
        tree_.seek_after(hi, q, comp_);
        tree_.settle(lo);
        tree_.settle(hi);
        return r;
    }
    // Reads only the nodes, not the elements.
    template<class Q>
    size_type count_like(const Q& q) const {
        const auto [lo, hi] = cursors(q);
        size_type n = 0;
        tree_.each_leaf(lo, hi, [&](void*, int from, int to) {
            n += static_cast<size_type>(to - from);
            return true;
        });
        return n;
    }
    template<class It, class Q>
    It find_like(const Q& q) const {
        const It it = bound<It, false>(q);
        return it.item_ != tree_.end_link() && !comp_(q, layout::key_of(it.item_)) ? it : It(tree_.end_link());
    }

    // ----------------------------------------------------- elements

    static inserted result(const std::pair<iterator, bool>& r) noexcept {
        if constexpr (multi) return r.first;
        else return r;
    }

    // Nothing here changes the container until every allocation, construction
    // and comparison that can throw has succeeded.
    template<class Find, class... Args>
    std::pair<iterator, bool> insert_at(Find find, const Key& k, Args&&... args) {
        cursor c;
        if (find(c, k)) return {iterator(static_cast<leaf*>(c.leaf), c.pos), false};
        elements_.reserve(alloc_);
        tree_.prepare(alloc_, c);
        put(c, create(std::forward<Args>(args)...));
        return {iterator(static_cast<leaf*>(c.leaf), c.pos), true};
    }
    template<class Find, class... Args>
    std::pair<iterator, bool> emplace_at(Find find, Args&&... args) {
        // When the arguments contain the key, look before constructing anything.
        if constexpr (has_key<std::remove_cvref_t<Args>...>) {
            return insert_at(find, key_in(args...), std::forward<Args>(args)...);
        } else {
            elements_.reserve(alloc_);
            struct guard {
                pinned_core* owner;
                element* e;
                ~guard() { if (e) owner->destroy(e); }
            } made{this, create(std::forward<Args>(args)...)};
            cursor c;
            if (find(c, layout::key_of(made.e))) return {iterator(static_cast<leaf*>(c.leaf), c.pos), false};
            tree_.prepare(alloc_, c);
            put(c, std::exchange(made.e, nullptr));
            return {iterator(static_cast<leaf*>(c.leaf), c.pos), true};
        }
    }
    template<class...> static constexpr bool has_key = false;
    template<class A> requires(!is_map) static constexpr bool has_key<A> = std::is_same_v<A, Key>;
    template<class A, class B> requires(is_map) static constexpr bool has_key<A, B> = std::is_same_v<A, Key>;
    template<class A, class B> requires(is_map) static constexpr bool has_key<std::pair<A, B>> = std::is_same_v<std::remove_const_t<A>, Key>;
    template<class A, class... Rest>
    static const Key& key_in(const A& a, const Rest&...) noexcept {
        if constexpr (std::is_same_v<A, Key>) return a;
        else return a.first;
    }

    template<class... Args>
    element* create(Args&&... args) {
        struct guard {
            pinned_core* owner;
            element* e;
            ~guard() { if (e) owner->elements_.give(e); }
        } raw{this, ::new (elements_.take()) element};
        alloc_traits::construct(alloc_, std::addressof(raw.e->value), std::forward<Args>(args)...);
        return std::exchange(raw.e, nullptr);
    }
    void destroy(link* e) noexcept {
        alloc_traits::destroy(alloc_, std::addressof(static_cast<element*>(e)->value));
        elements_.give(e);
    }
    bool put(cursor& c, element* e) noexcept {
        return tree_.insert(c, [e](leaf& l, int p, void* handle) { layout::put(l, p, handle, e); });
    }
    iterator erase_run(leaf* l, int p, int n) noexcept {
        for (int i = p; i < p + n; ++i) destroy(l->items[i]);
        cursor c;
        c.leaf = l;
        c.pos = p;
        if (!tree_.stays_local(c, n)) tree_.climb(c);
        tree_.erase(c, n);
        l = static_cast<leaf*>(c.leaf);
        if (!l) return end();
        return c.pos < l->keys.count ? iterator(l, c.pos) : iterator::after(l);
    }

    // ------------------------------------------- whole containers

    bool same_alloc(const pinned_core& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    // This container is empty and holds no memory.
    void steal(pinned_core& o) noexcept {
        elements_ = std::exchange(o.elements_, {});
        tree_ = std::move(o.tree_);
    }
    // Add values that are already in order.
    template<class Values>
    void append_all(const pinned_core& o, Values value) {
        if (!o.empty()) elements_.reserve_all(alloc_, o.size());
        cursor from, to;
        for (bool more = o.tree_.first(from), known = false; more; more = o.tree_.next_leaf(from)) {
            const leaf& l = o.tree_.at(from.leaf);
            for (int i = 0; i < l.keys.count; ++i) {
                if (!known) tree_.last(to);
                to.pos += !empty();
                elements_.reserve(alloc_);
                tree_.prepare(alloc_, to);
                known = put(to, create(value(static_cast<element*>(l.items[i])->value)));
            }
        }
    }
    void append_copy(const pinned_core& o) { append_all(o, [](value_type& v) -> const value_type& { return v; }); }
    void append_move(pinned_core& o) {
        append_all(o, [](value_type& v) -> value_type&& { return std::move(v); });
        o.clear();
    }

    [[no_unique_address]] Compare comp_;
    [[no_unique_address]] Allocator alloc_;
    tree tree_;
    element_pool<element> elements_;
};

template<class S, class P>
std::size_t erase_where(S& s, P& pred) {
    const auto before = s.size();
    for (auto it = s.begin(); it != s.end();) {
        if (pred(*it)) it = s.erase(it);
        else ++it;
    }
    return before - s.size();
}

} // namespace vibes::detail::bminus
