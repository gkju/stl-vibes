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

template<class Key, class Mapped> using value_of = typename pinned_value<Key, Mapped>::type;

template<class Key, class Mapped, class Compare>
struct pinned_layout {
    static constexpr bool pinned = true, tight = true;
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

    // The elements of a leaf in order. Every other cell holds something with one of
    // its low 2 bits set, so that iterators notice the end. The last cell is the
    // parent: the tree with bit 0 set, or an inner node with bit 1 set.
    struct listing {
        link* at[slots];

        link*& operator[](int i) noexcept { return at[i]; }
        link* operator[](int i) const noexcept { return at[i]; }
        void make(int i, link* e) noexcept { at[i] = e; }
        void move_up(int from, int last, int d) noexcept {
#if VIBES_BMINUS_AVX512
            if constexpr (moves_as_vectors<link*, capacity>) if (d == 1) {
                if (from != last) open_cell(at, from); // Leaves the last cell alone.
                return;
            }
#endif
            std::memmove(at + from + d, at + from, bytes(last - from));
        }
        void move_down(int from, int last, int d) noexcept { std::memmove(at + from - d, at + from, bytes(last - from)); }
        void take(int to, const listing& o, int from, int n) noexcept { std::memcpy(at + to, o.at + from, bytes(n)); }

    private:
        static std::size_t bytes(int n) noexcept { return static_cast<std::size_t>(n) * sizeof(link*); }
    };
    static link* no_element() noexcept { return reinterpret_cast<link*>(std::uintptr_t{2}); }
    static bool is_element(link* e) noexcept { return !(reinterpret_cast<std::uintptr_t>(e) & 3); }

    struct alignas(64) leaf {
        guides<inner_slot, leaf_guide == guide::number || leaf_guide == guide::prefix, dir> keys;
        listing items;

        void clear() noexcept {
            keys.clear();
            wipe(0, capacity);
        }
        void wipe(int from, int to) noexcept { for (int i = from; i < to; ++i) items[i] = no_element(); }
        link* parent() const noexcept { return items[capacity]; }
        void set_parent(void* p) noexcept {
            const auto bits = reinterpret_cast<std::uintptr_t>(p);
            items[capacity] = reinterpret_cast<link*>(bits & 1 ? bits : bits | 2);
        }
        // Iterators may still look at a freed leaf, whose cells are all wiped.
        void* free_link() const noexcept { return items[capacity]; }
        void set_free_link(void* p) noexcept {
            keys.count = 0;
            items[capacity] = static_cast<link*>(p);
        }
    };
    // What only a container with a tree needs: the elements that came after the
    // small form, and the blocks of that.
    struct storage {
        element_pool<element> elements;
        void* blocks = nullptr;
        int room = 0;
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
    static inner_slot slot_after(const Key& k, std::size_t skip) noexcept requires(leaf_guide == guide::prefix) { return prefix_after(std::string_view(k), skip); }
    static inner_item last_item(const leaf& l, void*) noexcept {
        if constexpr (decides) return {};
        else return l.items[l.keys.count - 1];
    }

    static void put(leaf& l, int p, void* handle, link* e) noexcept {
        if constexpr (leaf_guide == guide::prefix) l.keys.make(p, slot_after(key_of(e), l.keys.skip));
        else l.keys.make(p, slot_of(key_of(e)));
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
    pinned_iterator(const pinned_iterator<Layout, C>& o) noexcept : item_(o.item_), cell_(o.cell_) {}

    reference operator*() const noexcept { return static_cast<typename Layout::element*>(item_)->value; }
    pointer operator->() const noexcept { return std::addressof(**this); }

    pinned_iterator& operator++() noexcept {
        if (!current()) [[unlikely]] relocate();
        link* next = cell_[1];
        if (Layout::is_element(next)) [[likely]] {
            item_ = next;
            ++cell_;
        } else if (tree::tagged(next)) *this = pinned_iterator(tree::untag(next)->end_link());
        else *this = after(static_cast<leaf*>(item_->home));
        return *this;
    }
    pinned_iterator& operator--() noexcept {
        if (!cell_) [[unlikely]] { // The end.
            const tree* t = tree::untag(item_->home);
            if (t->small()) return *this = pinned_iterator(t->list() + t->size() - 1);
            typename tree::cursor c;
            t->last(c);
            return *this = pinned_iterator(static_cast<leaf*>(c.leaf), c.pos);
        }
        if (!current()) [[unlikely]] relocate();
        void* home = item_->home;
        if (few::tagged(home) || cell_ != static_cast<leaf*>(home)->items.at) return *this = pinned_iterator(cell_ - 1);
        void* top = nullptr;
        leaf* l = tree::template beside<false>(static_cast<leaf*>(home), top);
        return *this = pinned_iterator(l, l->keys.count - 1);
    }
    pinned_iterator operator++(int) noexcept { auto old = *this; ++*this; return old; }
    pinned_iterator operator--(int) noexcept { auto old = *this; --*this; return old; }

    friend bool operator==(const pinned_iterator& a, const pinned_iterator& b) noexcept { return a.item_ == b.item_; }

private:
    template<class, bool> friend class pinned_iterator;
    template<class, class, class, class, bool> friend class pinned_core;
    using few = few_layout<Layout>;

    explicit pinned_iterator(link* end) noexcept : item_(end) {}
    pinned_iterator(link* e, link** cell) noexcept : item_(e), cell_(cell) {}
    explicit pinned_iterator(link** cell) noexcept : item_(*cell), cell_(cell) {}
    pinned_iterator(leaf* l, int p) noexcept : pinned_iterator(l->items.at + p) {}

    // The start of the leaf after l, or the end.
    static pinned_iterator after(leaf* l) noexcept {
        void* top = nullptr;
        if (leaf* next = tree::template beside<true>(l, top)) return pinned_iterator(next, 0);
        return pinned_iterator(tree::untag(top)->end_link());
    }

    // Whether the remembered cell still lists this element. Usually it does, and
    // the check is a branch, so the CPU follows the list without waiting for the
    // element to arrive from memory. Lists are not returned to the allocator while
    // an element is alive, so looking is always allowed.
    bool current() const noexcept { return *cell_ == item_; }
    // The element moved to another place in the tree. Its home knows the list.
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold]]
#endif
    void relocate() noexcept {
        if (few::tagged(item_->home)) {
            cell_ = few::find(item_->home, item_);
        } else {
            auto* l = static_cast<leaf*>(item_->home);
            cell_ = l->items.at + find_cell<link*>(l->items.at, l->keys.count, item_);
        }
    }

    link* item_ = nullptr;
    link** cell_ = nullptr; // Where a leaf or the small form lists the element. Null for the end.
};

template<class Key, class Mapped, class Compare, class Allocator, bool Multi = false> // Multi allows equal keys.
class pinned_core {
protected:
    using layout = pinned_layout<Key, Mapped, Compare>;
    using tree = bminus::tree<layout>;
    using leaf = typename layout::leaf;
    using cursor = typename tree::cursor;
    using element = typename layout::element;
    using few = few_layout<layout>;
    using alloc_traits = std::allocator_traits<Allocator>;
    static constexpr bool is_map = !std::is_void_v<Mapped>;
    // Whether nothing of the user's runs while an element is made or destroyed. Asked only
    // inside functions, where the types are complete.
    template<class V = value_of<Key, Mapped>>
    static constexpr bool calm = std_allocator<Allocator> && quiet<V>;
    template<class V = value_of<Key, Mapped>>
    static constexpr bool calm_end = calm<V> || (std::is_trivially_destructible_v<V> && !requires(Allocator& a, V* v) { a.destroy(v); });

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
        : pinned_core(o.comp_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { if (!o.empty()) append_copy(o); }
    pinned_core(const pinned_core& o, const std::type_identity_t<Allocator>& alloc) : pinned_core(o.comp_, alloc) { append_copy(o); }

    pinned_core(pinned_core&& o) noexcept(std::is_nothrow_copy_constructible_v<Compare>) : comp_(o.comp_), alloc_(std::move(o.alloc_)), tree_(std::move(o.tree_)) {}
    pinned_core(pinned_core&& o, const std::type_identity_t<Allocator>& alloc) : pinned_core(o.comp_, alloc) {
        if (same_alloc(o)) steal(o);
        else append_move(o);
    }
    ~pinned_core() { if (tree_.has_memory()) clear(); }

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
        // As in m = map(). An element that is being made or erased keeps its memory.
        if constexpr (!calm<>) if (tree_.restless() && o.empty() && same_alloc(o)) return *this;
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

    [[gnu::always_inline]] iterator find(const Key& k) { return find_key<iterator>(k); }
    [[gnu::always_inline]] const_iterator find(const Key& k) const { return find_key<const_iterator>(k); }
    std::size_t count_present(std::span<const Key> keys) const { return tree_.count_present(keys, comp_); }
    [[gnu::always_inline]] bool contains(const Key& k) const {
        if constexpr (tree::quick && (tree::exact || !tree::branches)) return has(k);
        else if constexpr (tree::quick) return tree_.small() ? has(k) : called_has(k);
        else return called_has(k);
    }
    size_type count(const Key& k) const {
        if constexpr (multi) return count_like(k);
        else return contains(k);
    }
    [[gnu::always_inline]] iterator lower_bound(const Key& k) { return bound<iterator, false>(k); }
    [[gnu::always_inline]] const_iterator lower_bound(const Key& k) const { return bound<const_iterator, false>(k); }
    [[gnu::always_inline]] iterator upper_bound(const Key& k) { return bound<iterator, true>(k); }
    [[gnu::always_inline]] const_iterator upper_bound(const Key& k) const { return bound<const_iterator, true>(k); }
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
    void insert(I first, I last) {
        if constexpr (std::forward_iterator<I>) if (empty() && first != last) {
            const auto n = static_cast<size_type>(std::ranges::distance(first, last));
            if constexpr (std_allocator<Allocator>) expect(n);
            else {
                const watch w(*this);
                expect(n);
            }
        }
        for (; first != last; ++first) emplace_hint(end(), *first);
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }

    template<class... Args>
    inserted emplace(Args&&... args) { return result(emplace_at(anywhere(), std::forward<Args>(args)...)); }
    template<class... Args>
    iterator emplace_hint(const_iterator hint, Args&&... args) { return emplace_at(near(hint), std::forward<Args>(args)...).first; }

    // ------------------------------------------------------ removal

    iterator erase(const_iterator pos) noexcept {
        if (!pos.current()) pos.relocate();
        if constexpr (!calm_end<>) return erase_some<true>(pos, pos);
        else return erase_run(pos, 1);
    }
    iterator erase(iterator pos) noexcept requires(is_map) { return erase(const_iterator(pos)); }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        if (first == last) return iterator(last.item_, last.cell_);
        if (first == begin() && last == end()) {
            clear();
            return end();
        }
        if constexpr (!calm_end<>) {
            while (first != last) {
                if (!first.current()) first.relocate();
                first = erase_some<false>(first, last);
            }
            return iterator(first.item_, first.cell_);
        }
        while (first != last) {
            if (!first.current()) first.relocate();
            link** stop = tree_.small() ? tree_.list() + size() : end_of(static_cast<leaf*>(first.item_->home));
            if (last.item_->home == first.item_->home) {
                if (!last.current()) last.relocate();
                stop = last.cell_;
            }
            first = erase_run(first, static_cast<int>(stop - first.cell_));
        }
        return iterator(first.item_, first.cell_);
    }
    size_type erase(const Key& k) {
        if constexpr (multi) {
            const size_type before = size();
            const auto [lo, hi] = range<const_iterator>(k);
            erase(lo, hi);
            return before - size();
        }
        cursor c;
        if (!anywhere()(c, k)) return 0;
        if constexpr (!calm_end<>) {
            const std::uint16_t before = tree_.swap_state(1);
            link* e = *cell(c);
            unlist(c);
            destroy(e);
            calm_down(before);
        } else {
            destroy(*cell(c));
            note_change();
            if (tree_.small()) tree_.erase_few(c.pos, 1);
            else {
                tree_.erase(c, 1);
                if (empty()) emptied();
            }
        }
        return 1;
    }

    // Destructors must not use the container here, as with std.
    void clear() noexcept {
        if constexpr (!calm<>) if (tree_.restless()) [[unlikely]] return clear_restless();
        constexpr bool by_hand = requires(Allocator& a, value_type* v) { a.destroy(v); };
        if constexpr (!std::is_trivially_destructible_v<value_type> || by_hand) {
            const auto end = [&](link* e) { alloc_traits::destroy(alloc_, std::addressof(static_cast<element*>(e)->value)); };
            if (!tree_.small()) each_in_tree(end);
            else if (const size_type n = size()) {
                link** const l = tree_.list();
                for (size_type i = 0; i < n; ++i) end(l[i]);
            }
        }
        tree_.release(alloc_);
    }

    void swap(pinned_core& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_swappable_v<Compare>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(comp_, o.comp_);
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
    template<class F>
    VIBES_OUT_OF_LINE void each_in_tree(const F& f) noexcept {
        cursor c;
        for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {
            leaf& l = tree_.at(c.leaf);
            for (int i = 0; i < l.keys.count; ++i) f(l.items[i]);
        }
    }

    // ------------------------------------------------ finding a place

    // Both kinds of search fill the cursor and return whether the key is there and
    // must not be added again. The path is complete whenever the leaf is full. Without
    // a tree there is only a position.
    auto anywhere() const noexcept {
        return [this](cursor& c, const Key& k) {
            if constexpr (multi) return place<true>(c, k);
            else {
                if constexpr (tree::skips) if (tree_.leaves_out()) return apart([&] {
                    if (!tree_.small()) return tree_.template locate<starts::mind>(c, k, comp_);
                    c.leaf = nullptr;
                    return tree_.template find_few<starts::mind>(c.pos, k, comp_);
                });
                if (!tree_.small()) return tree_.template locate<starts::ignore>(c, k, comp_);
                c.leaf = nullptr;
                return tree_.template find_few<starts::ignore>(c.pos, k, comp_);
            }
        };
    }
    // Before the keys equal to k, or with Inclusive after them.
    template<bool Inclusive>
    bool place(cursor& c, const Key& k) const {
        c.leaf = nullptr;
        c.pos = 0;
        if (tree_.empty()) {
            if constexpr (!calm<>) if (!tree_.small()) c.leaf = tree_.root();
            return false;
        }
        if (tree_.small()) c.pos = tree_.template rank_few<Inclusive>(k, comp_);
        else tree_.template seek<Inclusive>(c, k, comp_);
        return false;
    }

    // The hint was wrong.
    VIBES_OUT_OF_LINE bool elsewhere(cursor& c, const Key& k) const { return anywhere()(c, k); }
    // Constant time when k belongs immediately before the hint.
    auto near(const_iterator hint) const noexcept {
        return [this, hint](cursor& c, const Key& k) mutable {
            // Whether an element with key b may directly follow one with key a.
            const auto follows = [this](const Key& b, const Key& a) { return multi ? !comp_(b, a) : comp_(a, b); };
            if (tree_.empty()) return elsewhere(c, k);
            if (tree_.small()) {
                c.leaf = nullptr;
                if (hint.item_ == tree_.end_link()) {
                    if (!follows(k, layout::key_of(tree_.list()[size() - 1]))) return elsewhere(c, k);
                    c.pos = static_cast<int>(size());
                    return false;
                }
                if constexpr (!multi) return elsewhere(c, k);
                else {
                    if (!follows(key_of(hint), k)) return place<false>(c, k);
                    if (!hint.current()) hint.relocate();
                    if (hint.cell_ != tree_.list() && !follows(k, layout::key_of(hint.cell_[-1]))) return elsewhere(c, k);
                    c.pos = static_cast<int>(hint.cell_ - tree_.list());
                    return false;
                }
            }
            if (hint.item_ == tree_.end_link()) {
                tree_.last(c);
                if (!follows(k, tree_.key(c))) return elsewhere(c, k);
                ++c.pos;
                return false;
            }
            if (!follows(key_of(hint), k)) {
                if constexpr (multi) return place<false>(c, k); // All equal keys come after the hint.
                else return elsewhere(c, k);
            }
            if (hint.item_ != first<const_iterator>().item_ && !follows(k, key_of(std::prev(hint)))) return elsewhere(c, k);
            if (!hint.current()) hint.relocate();
            c.leaf = hint.item_->home;
            c.pos = static_cast<int>(hint.cell_ - static_cast<leaf*>(c.leaf)->items.at);
            if (tree_.full(c.leaf)) tree_.climb(c);
            return false;
        };
    }
    static const Key& key_of(const const_iterator& it) noexcept { return layout::key_of(it.item_); }

    static link** end_of(leaf* l) noexcept { return l->items.at + l->keys.count; }
    link** cell(const cursor& c) const noexcept { return (c.leaf ? static_cast<leaf*>(c.leaf)->items.at : tree_.list()) + c.pos; }
    iterator here(const cursor& c) const noexcept { return iterator(cell(c)); }

    template<class It>
    It first() const noexcept {
        if (empty()) return It(tree_.end_link());
        return It(tree_.small() ? tree_.list() : static_cast<leaf*>(tree_.front())->items.at);
    }
    template<class It>
    It few_at(int p) const noexcept { return p < static_cast<int>(size()) ? It(tree_.list() + p) : It(tree_.end_link()); }
    // The called_ ones leave it to the compiler whether to inline them.
    template<starts How = starts::ignore>
    [[gnu::always_inline]] bool has(const Key& k) const {
        if constexpr (tree::skips && How == starts::ignore) if (tree_.leaves_out()) return size() == 1 ? tree_.is_only_text(k) : has_apart(k);
        int p;
        if (tree_.small()) return tree_.template lookup_few<How>(p, k, comp_);
        return tree_.template lookup<How>(k, comp_, p) != nullptr;
    }
    // For texts of which nodes leave something out. See starts.
    [[gnu::noinline]] bool has_apart(const Key& k) const { return has<starts::mind>(k); }
    template<class It>
    [[gnu::noinline]] It look_up_apart(const Key& k) const { return look_up<It, starts::mind>(k); }
    template<class It, bool Inclusive, class Q>
    [[gnu::noinline]] It bound_apart(const Q& q) const { return bound_here<It, Inclusive, starts::mind>(q); }
    // Texts take the most code. For other keys a call costs more than it saves.
    static constexpr bool searches_here = layout::leaf_guide != guide::prefix;
    bool called_has(const Key& k) const { return has(k); }
    template<class It>
    [[gnu::always_inline]] It find_key(const Key& k) const {
        if constexpr (searches_here) return look_up<It>(k);
        else return empty() ? It(tree_.end_link()) : called_look_up<It>(k);
    }
    template<class It>
    It called_look_up(const Key& k) const { return look_up<It>(k); }
    template<class It, starts How = starts::ignore>
    [[gnu::always_inline]] It look_up(const Key& k) const {
        if constexpr (tree::skips && How == starts::ignore) if (tree_.leaves_out()) {
            if (size() != 1) return look_up_apart<It>(k);
            return tree_.is_only_text(k) ? first<It>() : It(tree_.end_link());
        }
        int p;
        if (tree_.small()) return tree_.template lookup_few<How>(p, k, comp_) ? It(tree_.list() + p) : It(tree_.end_link());
        void* l = tree_.template lookup<How>(k, comp_, p);
        return l ? It(static_cast<leaf*>(l), p) : It(tree_.end_link());
    }
    template<class It, bool Inclusive, class Q>
    [[gnu::always_inline]] It bound(const Q& q) const {
        if constexpr (searches_here) return bound_here<It, Inclusive>(q);
        else return empty() ? It(tree_.end_link()) : called_bound<It, Inclusive>(q);
    }
    template<class It, bool Inclusive, class Q>
    It called_bound(const Q& q) const { return bound_here<It, Inclusive>(q); }
    template<class It, bool Inclusive, starts How = starts::ignore, class Q>
    [[gnu::always_inline]] It bound_here(const Q& q) const {
        if constexpr (tree::skips && How == starts::ignore) if (tree_.leaves_out() && !(tree_.small() && size() == 1)) return bound_apart<It, Inclusive>(q);
        if (tree_.small()) {
            if (size() > 1) [[likely]] return few_at<It>(tree_.template rank_few<Inclusive, How>(q, comp_));
            if (empty() || tree_.template only_before<Inclusive>(q, comp_)) return It(tree_.end_link());
            return It(tree_.list());
        }
        // For narrow keys the way down is about as short as a call. GCC inlines it by itself.
        if constexpr (sizeof(Key) < 4) return bound_down<It, Inclusive, How>(q);
        else return bound_in_tree<It, Inclusive, How>(q);
    }
    template<class It, bool Inclusive, starts How, class Q>
    It bound_in_tree(const Q& q) const { return bound_down<It, Inclusive, How>(q); }
    template<class It, bool Inclusive, starts How, class Q>
    [[gnu::always_inline]] It bound_down(const Q& q) const {
        if (empty()) return It(tree_.end_link());
        cursor c;
        tree_.template seek<Inclusive, How>(c, q, comp_);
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
            if (tree_.small()) return {few_at<It>(tree_.template rank_few<false>(q, comp_)), few_at<It>(tree_.template rank_few<true>(q, comp_))};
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
        if (tree_.small()) return static_cast<size_type>(tree_.template rank_few<true>(q, comp_) - tree_.template rank_few<false>(q, comp_));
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
        if (find(c, k)) return {here(c), false};
        return add<false>(c, find, std::forward<Args>(args)...);
    }
    template<class Find, class... Args>
    std::pair<iterator, bool> emplace_at(Find find, Args&&... args) {
        // When the arguments contain the key, look before constructing anything.
        if constexpr (has_key<Key, is_map, std::remove_cvref_t<Args>...>) {
            return insert_at(find, key_in(args...), std::forward<Args>(args)...);
        } else if constexpr (calm<> && (quiet<Args> && ...)) {
            reserve_element();
            listing_guard made{this, create(std::forward<Args>(args)...)};
            cursor c;
            if (find(c, layout::key_of(made.e))) return {here(c), false};
            if (!tree_.small()) tree_.prepare(alloc_, c);
            put(c, std::exchange(made.e, nullptr));
            return {here(c), true};
        } else if constexpr (calm<>) {
            value_type made(std::forward<Args>(args)...);
            return insert_at(find, layout::traits::key(made), std::move(made));
        } else {
            cursor c;
            return add_watched<false, false>(c, find, std::forward<Args>(args)...);
        }
    }
    // An element that isn't listed yet.
    struct listing_guard {
        pinned_core* owner;
        element* e;
        ~listing_guard() { if (e) owner->destroy(e); }
    };

    // Add an element at c, which find() has just filled. Making it can change the container
    // if its types aren't quiet. Then the key may be there after all, and with Assign the
    // element that has it takes over the new value.
    template<bool Assign, class Find, class... Args>
    [[gnu::always_inline]] std::pair<iterator, bool> add(cursor& c, Find& find, Args&&... args) {
        if constexpr (calm<> && (quiet<Args> && ...)) {
            if (reserve_element() && !empty()) tree_.place(c, c.pos);
            if (!tree_.small()) tree_.prepare(alloc_, c);
            put(c, create(std::forward<Args>(args)...));
            return {here(c), true};
        } else if constexpr (calm<>) {
            // Only the arguments are the user's, so the value can be moved in when it is done.
            value_type made(std::forward<Args>(args)...);
            if (find(c, layout::traits::key(made))) return {taken<Assign>(c, made), false};
            return add<false>(c, find, std::move(made));
        } else return add_watched<Assign, true>(c, find, std::forward<Args>(args)...);
    }
    template<bool Assign, bool Found, class Find, class... Args>
    std::pair<iterator, bool> add_watched(cursor& c, Find& find, Args&&... args) {
        const watch w(*this);
        const bool planted = reserve_element();
        if constexpr (Found && std_allocator<Allocator>) if (planted) [[unlikely]] {
            find_leaf(c);
            settle();
        }
        listing_guard made{this, create(std::forward<Args>(args)...)};
        // The place holds unless something changed. Arguments may be gone by now.
        if constexpr (!Found) {
            settle();
            if (find(c, layout::key_of(made.e))) return {here(c), false};
        }
        do {
            if (tree_.changed()) [[unlikely]] {
                settle();
                if (find_again(c, find, layout::key_of(made.e))) return {taken<Assign>(c, made.e->value), false};
            }
            if (!tree_.small()) tree_.prepare(alloc_, c);
        } while (!std_allocator<Allocator> && tree_.changed());
        put(c, std::exchange(made.e, nullptr));
        return {here(c), true};
    }
    // The small form has just become a tree.
    VIBES_RARE void find_leaf(cursor& c) noexcept {
        if (empty()) c.leaf = tree_.root();
        else tree_.place(c, c.pos);
    }
    // Without equal keys there is only one right place, which one shared function finds.
    template<class Find>
    bool find_again(cursor& c, Find& find, const Key& k) {
        if constexpr (multi) return find_like_before(c, find, k);
        else return elsewhere(c, k);
    }
    template<class Find>
    VIBES_RARE bool find_like_before(cursor& c, Find& find, const Key& k) { return find(c, k); }
    template<bool Assign>
    iterator taken(const cursor& c, value_type& made) {
        const iterator it = here(c);
        if constexpr (Assign) if constexpr (std::is_move_assignable_v<Mapped>) it->second = std::move(made.second);
        return it;
    }

    // While one exists, the container notes changes and keeps its memory. They nest. There
    // are few reads of the state, since each would wait for the write before it.
    class watch {
        pinned_core& owner_;
        const std::uint16_t before_;

    public:
        explicit watch(pinned_core& owner) noexcept : owner_(owner), before_(owner.tree_.swap_state(1)) {}
        watch(const watch&) = delete;
        ~watch() { owner_.calm_down(before_); }
    };
    // Forget the changes so far. Those outside of this will ask again in any case.
    void settle() noexcept { tree_.swap_state(1); }
    void calm_down(std::uint16_t before) noexcept {
        tree_.swap_state(0);
        if (before || (empty() && !tree_.small())) [[unlikely]] stay_restless(before);
    }
    // Inside another watch, or in a tree without any element left.
    VIBES_RARE void stay_restless(std::uint16_t before) noexcept {
        tree_.swap_state(before);
        if (before) tree_.note_change();
        else tree_.release(alloc_);
    }
    // Inlined into clear(), this would make it eight times as large.
    VIBES_RARE void clear_restless() noexcept {
        while (!empty()) {
            cursor c;
            c.leaf = nullptr;
            c.pos = static_cast<int>(size()) - 1;
            if (!tree_.small()) tree_.last(c);
            const std::uint16_t before = tree_.swap_state(1);
            link* e = *cell(c);
            unlist(c);
            destroy(e);
            calm_down(before);
        }
    }
    void note_change() noexcept { if constexpr (!calm<>) tree_.note_change(); }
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
            ~guard() { if (e) owner->tree_.give_element(e); }
        } raw{this, ::new (tree_.take_element()) element};
        alloc_traits::construct(alloc_, std::addressof(raw.e->value), std::forward<Args>(args)...);
        return std::exchange(raw.e, nullptr);
    }
    void destroy(link* e) noexcept {
        alloc_traits::destroy(alloc_, std::addressof(static_cast<element*>(e)->value));
        tree_.give_element(e);
    }
    // Memory for one more element. Returns whether the small form just became a tree.
    bool reserve_element() {
        const bool planted = tree_.small() && tree_.prepare_few(alloc_);
        if (!tree_.small()) tree_.reserve_element(alloc_);
        return planted;
    }
    // Get the right amount of memory for the first n elements at once.
    void expect(size_type n) {
        if (few::fits && tree_.small() && tree_.room() == 0 && n <= few::limit) tree_.grow_few(alloc_, few::room_for(static_cast<int>(n)));
    }
    bool put(cursor& c, element* e) noexcept {
        if (tree_.small()) {
            tree_.insert_few(c.pos, e);
            return true;
        }
        tree_.admit(layout::key_of(e));
        return put_admitted(c, e);
    }
    // The same in a tree whose keys are known to start like this one.
    bool put_admitted(cursor& c, element* e) noexcept {
        return tree_.insert(c, typename tree::hang{e});
    }
    // Take the element at c out of the list. Returns whether the tree has any left.
    bool unlist(cursor& c) noexcept {
        if (tree_.small()) {
            tree_.erase_few(c.pos, 1);
            return true;
        }
        tree_.erase(c, 1);
        if (!empty()) return true;
        tree_.keep_root();
        return false;
    }
    // The last element of a tree was erased.
    void emptied() noexcept {
        if constexpr (!calm<>) if (tree_.restless()) return tree_.keep_root();
        clear();
    }
    // Erase one element or more from a current iterator on, but not last. A destructor can
    // use the container, so each element is taken out before it is destroyed, and the next one
    // is known by then, as with std. If nothing else changes, the rest of the leaf follows.
    template<bool One>
    iterator erase_some(const const_iterator& it, const const_iterator& last) noexcept {
        const std::uint16_t before = tree_.swap_state(1);
        cursor c;
        if (tree_.small()) {
            c.leaf = nullptr;
            c.pos = static_cast<int>(it.cell_ - tree_.list());
        } else {
            c.leaf = it.item_->home;
            c.pos = static_cast<int>(it.cell_ - static_cast<leaf*>(c.leaf)->items.at);
        }
        while (true) {
            link* e = *cell(c);
            if (!tree_.stays_local(c, 1)) tree_.climb(c);
            const bool left = unlist(c);
            const iterator next = left ? after(c) : end();
            destroy(e);
            if (One || tree_.changed() || next == last || !left || next.cell_ != cell(c)) {
                calm_down(before);
                return next;
            }
        }
    }
    iterator after(const cursor& c) noexcept {
        if (!c.leaf) return few_at<iterator>(c.pos);
        auto* l = static_cast<leaf*>(c.leaf);
        return c.pos < l->keys.count ? iterator(l, c.pos) : iterator::after(l);
    }
    // Erase n elements from a current iterator on, all in the same list.
    iterator erase_run(const const_iterator& it, int n) noexcept {
        void* home = it.item_->home;
        for (int i = 0; i < n; ++i) destroy(it.cell_[i]);
        note_change();
        if (tree_.small()) {
            const int p = static_cast<int>(it.cell_ - tree_.list());
            tree_.erase_few(p, n);
            return few_at<iterator>(p);
        }
        cursor c;
        c.leaf = home;
        c.pos = static_cast<int>(it.cell_ - static_cast<leaf*>(home)->items.at);
        if (!tree_.stays_local(c, n)) tree_.climb(c);
        tree_.erase(c, n);
        auto* l = static_cast<leaf*>(c.leaf);
        if (!l) {
            emptied();
            return end();
        }
        return c.pos < l->keys.count ? iterator(l, c.pos) : iterator::after(l);
    }

    // ------------------------------------------- whole containers

    bool same_alloc(const pinned_core& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    // This container is empty and holds no memory.
    void steal(pinned_core& o) noexcept { tree_ = std::move(o.tree_); }
    // Add values that are already in order.
    template<class Values>
    void append_all(const pinned_core& o, Values value) {
        if (o.empty()) return;
        if constexpr (!calm<>) if (tree_.restless()) [[unlikely]] return append_rest(o.begin(), o.end(), value); // It has memory already.
        tree_.expect_start(o.tree_);
        cursor to;
        to.leaf = nullptr;
        to.pos = 0;
        if (few::fits && o.size() <= few::limit) {
            expect(o.size());
            const auto add = [&](link* e) {
                tree_.insert_few(to.pos, create(value(static_cast<element*>(e)->value)));
                ++to.pos;
            };
            if constexpr (tree::skips && (calm<> || std::is_trivially_copyable_v<value_type>)) if (o.tree_.small()) {
                const int n = static_cast<int>(o.size());
                for (int i = 0; i < n; ++i) tree_.append_same(i, create(value(static_cast<element*>(o.tree_.list()[i])->value)), o.tree_);
                return;
            }
            if constexpr (!calm<> && !std::is_trivially_copyable_v<value_type>) {
                // Copying an element could change o, whose list may be elsewhere then.
                if (o.tree_.small()) {
                    for (size_type i = 0, n = o.size(); i < n; ++i) {
                        link* e = o.tree_.list()[i];
                        add(e);
                        if (o.size() != n || !o.tree_.small() || o.tree_.list()[i] != e) [[unlikely]] {
                            const_iterator it(e, nullptr);
                            it.relocate();
                            return append_rest(++it, o.end(), value);
                        }
                    }
                } else {
                    auto it = o.begin();
                    for (size_type n = o.size(); n && it != o.end(); --n, ++it) add(it.item_);
                    if (it != o.end()) [[unlikely]] append_rest(it, o.end(), value);
                }
            } else if (o.tree_.small()) for (size_type i = 0; i < o.size(); ++i) add(o.tree_.list()[i]);
            else for (auto it = o.begin(); it != o.end(); ++it) add(it.item_);
        } else append_many(o, value);
    }
    // Without a hint, since programs that insert at all have the code for that already.
    template<class Values>
    VIBES_RARE void append_rest(const_iterator it, const const_iterator& last, Values value) {
        for (; it != last; ++it) insert(value(static_cast<element*>(it.item_)->value));
    }
    template<class Values>
    VIBES_OUT_OF_LINE void append_many(const pinned_core& o, Values value) {
        cursor to;
        to.leaf = nullptr;
        to.pos = 0;
        struct guard { // Only with elements in it is this container a valid tree.
            pinned_core* owner;
            ~guard() { if (owner->empty()) owner->clear(); }
        } undo{this};
        tree_.plant(alloc_);
        tree_.reserve_elements(alloc_, o.size());
        bool known = false;
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (!known) tree_.last(to);
            to.pos += !empty();
            tree_.reserve_element(alloc_);
            tree_.prepare(alloc_, to);
            known = put_admitted(to, create(value(static_cast<element*>(it.item_)->value)));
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
