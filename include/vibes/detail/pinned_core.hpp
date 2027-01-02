#pragma once

#include "bminus_tree.hpp"
#include "guides.hpp"

#include <atomic>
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
struct VIBES_SHARED link { void* home; };
template<class T>
struct VIBES_SHARED element : link { // Shared, or the flags for it aren't either.
    union { T value; };
    element() noexcept {}
    ~element() {}
};

// Whether merge() has moved elements of this kind yet.
template<class V>
struct VIBES_SHARED merged { static inline std::atomic<bool> any = false; };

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

// Whether containers with these elements can be compared with <.
template<class T>
concept has_less = std::three_way_comparable<T> || requires(const T& a, const T& b) { { a < b } -> std::convertible_to<bool>; };
template<class Key, class Mapped>
concept ordered_values = has_less<Key> && (std::is_void_v<Mapped> || has_less<Mapped>);

// For nodes::linked. Its name is what files and libraries know such containers by.
template<class Key, class Mapped, class Compare, class Allocator>
struct VIBES_SHARED ordered_nodes {
    using element = bminus::element<value_of<Key, Mapped>>;
    static const void* code() noexcept;
};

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
    template<class Allocator> using nodes = ordered_nodes<Key, Mapped, Compare, Allocator>;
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
        const void* alone = nullptr; // Says how, if each element has memory of its own.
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
template<class Key, class Mapped, class Compare, class Allocator>
const void* ordered_nodes<Key, Mapped, Compare, Allocator>::code() noexcept {
    return tree<pinned_layout<Key, Mapped, Compare>>::template alone_code<Allocator>::all();
}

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
        look();
        step();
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
        look();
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

    // ++ for an iterator that is current.
    void step() noexcept {
        link* next = cell_[1];
        if (Layout::is_element(next)) [[likely]] {
            item_ = next;
            ++cell_;
        } else if (tree::tagged(next)) *this = pinned_iterator(tree::untag(next)->end_link());
        else *this = after(static_cast<leaf*>(item_->home));
    }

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
    // Except that merge() moves elements to a container that can outlive their old list. In a
    // program that can do that, a function decides whether to look.
    bool current() const noexcept {
        if (nodes::alone<bminus::element<value_type>>::wanted) [[unlikely]] if (merged_any()) return false;
        return *cell_ == item_;
    }
    // Both are pure, so that a loop over the elements needs to ask for the flag only once.
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold, gnu::pure]]
#endif
    static bool merged_any() noexcept { return merged<value_type>::any.load(std::memory_order_relaxed); }
    // Become current. If the element moved to another place in the tree, its home knows the list.
    void look() noexcept { if (!current()) [[unlikely]] cell_ = place(item_); }
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold, gnu::pure]]
#endif
    static link** place(const link* e) noexcept {
        if (few::tagged(e->home)) return few::find(e->home, e);
        auto* l = static_cast<leaf*>(e->home);
        return l->items.at + find_cell<link*>(l->items.at, l->keys.count, const_cast<link*>(e));
    }

    link* item_ = nullptr;
    link** cell_ = nullptr; // Where a leaf or the small form lists the element. Null for the end.
};

// std::map::value_compare.
template<class Key, class Mapped, class Compare>
class compare_keys {
    template<class, class, class, class, bool> friend class pinned_core;
    using value = value_of<Key, Mapped>;

protected:
    Compare comp;
    explicit compare_keys(Compare c) : comp(std::move(c)) {}

public:
    bool operator()(const value& a, const value& b) const { return comp(a.first, b.first); }
};

// How node handles see an element. The same for all containers with the same elements.
template<class V>
struct node_store {
    static V& value(void* e) noexcept { return static_cast<element<V>*>(e)->value; }
    template<class A> static void free(const A& alloc, void* e) noexcept { lone<element<V>>::deallocate(alloc, e); }
    template<class Handle, class A> static Handle make(link* e, const A& alloc) { return Handle(static_cast<element<V>*>(e), alloc); }
    template<class Handle> static element<V>* look(const Handle& h) noexcept { return static_cast<element<V>*>(h.place_); }
    template<class Handle> static void forget(Handle& h) noexcept { h.forget(); }
};
template<class Key, class Mapped, class Compare, class Allocator, bool Multi = false> // Multi allows equal keys.
class pinned_core {
protected:
    using layout = pinned_layout<Key, Mapped, Compare>;
    using tree = bminus::tree<layout>;
    using leaf = typename layout::leaf;
    using cursor = typename tree::cursor; // Its leaf is null for the end, and always without a tree.
    using element = typename layout::element;
    using few = few_layout<layout>;
    using alloc_traits = std::allocator_traits<Allocator>;
    static constexpr bool is_map = !std::is_void_v<Mapped>;
    // Whether nothing of the user's runs while an element is made or destroyed. Asked only
    // inside functions, where the types are complete.
    template<class V = value_of<Key, Mapped>>
    static constexpr bool calm() { return std_allocator<Allocator> && quiet<V>; } // Clang 22 rejects variable templates here.
    template<class V = value_of<Key, Mapped>>
    static constexpr bool calm_end() { return calm<V>() || (std::is_trivially_destructible_v<V> && !requires(Allocator& a, V* v) { a.destroy(v); }); }

    template<class> friend struct inspect; // Defined by the tests.
    template<class, class, class, class, bool> friend class pinned_core; // To merge.
    using store = node_store<value_of<Key, Mapped>>;

public:
    using core_type = pinned_core; // For the tests.
    static constexpr bool multi = Multi;
    using key_type = Key;
    using value_type = typename layout::value_type;
    using key_compare = Compare;
    using value_compare = std::conditional_t<is_map, compare_keys<Key, Mapped, Compare>, Compare>;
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
    using node_type = nodes::handle<store, Key, Mapped, Allocator>;

protected:
    using inserted = std::conditional_t<multi, iterator, std::pair<iterator, bool>>; // Without a hint.

public:
    // ------------------------------------------------- construction

    pinned_core() noexcept(std::is_nothrow_default_constructible_v<Allocator> && std::is_nothrow_default_constructible_v<Compare>)
        requires std::default_initializable<Compare> && std::default_initializable<Allocator> : comp_(), alloc_() {}
    explicit pinned_core(const Compare& comp, const Allocator& alloc = Allocator()) : comp_(comp), alloc_(alloc) {}
    explicit pinned_core(const Allocator& alloc) : comp_(), alloc_(alloc) {}
    template<input_iterator I>
    pinned_core(I first, I last, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : pinned_core(comp, alloc) { insert(first, last); }
    template<input_iterator I>
    pinned_core(I first, I last, const Allocator& alloc) : pinned_core(first, last, Compare(), alloc) {}
    pinned_core(std::initializer_list<value_type> values, const Compare& comp = Compare(), const Allocator& alloc = Allocator())
        : pinned_core(values.begin(), values.end(), comp, alloc) {}
    pinned_core(std::initializer_list<value_type> values, const Allocator& alloc) : pinned_core(values, Compare(), alloc) {}
#if VIBES_CPP23_RANGES
    template<elements_of<value_type> R>
    pinned_core(std::from_range_t, R&& r, const Compare& comp = Compare(), const Allocator& alloc = Allocator()) : pinned_core(comp, alloc) { insert_range(std::forward<R>(r)); }
    template<elements_of<value_type> R>
    pinned_core(std::from_range_t, R&& r, const Allocator& alloc) : pinned_core(std::from_range, std::forward<R>(r), Compare(), alloc) {}
#endif
    pinned_core(const pinned_core& o) : pinned_core(o, alloc_traits::select_on_container_copy_construction(o.alloc_)) {}
    pinned_core(const pinned_core& o, const std::type_identity_t<Allocator>& alloc) : pinned_core(o.comp_, alloc) { copy(o); }
    pinned_core(pinned_core&& o) noexcept(std::is_nothrow_copy_constructible_v<Compare>) : comp_(o.comp_), alloc_(std::move(o.alloc_)), tree_(std::move(o.tree_)) {}
    pinned_core(pinned_core&& o, const std::type_identity_t<Allocator>& alloc)
        noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_copy_constructible_v<Compare>) : pinned_core(o.comp_, alloc) { take(o); }
    ~pinned_core() { clear(); }

    pinned_core& operator=(const pinned_core& o) {
        if (this == std::addressof(o) || refill(o)) return *this;
        clear();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        comp_ = o.comp_;
        copy(o);
        return *this;
    }
    pinned_core& operator=(pinned_core&& o) noexcept((alloc_traits::is_always_equal::value || alloc_traits::propagate_on_container_move_assignment::value) &&
                                                     std::is_nothrow_move_assignable_v<Compare>) {
        if (this == std::addressof(o)) return *this;
        clear();
        comp_ = std::move(o.comp_);
        // As in m = map(). An element that is being made or erased keeps its memory.
        if constexpr (!calm()) if (tree_.restless() && o.empty() && same_alloc(o)) return *this;
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) {
            alloc_ = std::move(o.alloc_);
            tree_ = std::move(o.tree_);
        } else take(o);
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    key_compare key_comp() const { return comp_; }
    value_compare value_comp() const { return value_compare(comp_); }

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
    size_type max_size() const noexcept {
        return std::min<size_type>(alloc_traits::max_size(alloc_), static_cast<size_type>(std::numeric_limits<difference_type>::max()) / sizeof(element));
    }

    // ------------------------------------------------------- lookup

    // Each for constant containers and others, and for what a transparent comparator takes.
    // That may match several elements, even with unique keys.
#define VIBES_LOOKUP(name, ...) \
    [[gnu::always_inline]] auto name(const Key& k) { using It = iterator; return __VA_ARGS__(k); } \
    [[gnu::always_inline]] auto name(const Key& k) const { using It = const_iterator; return __VA_ARGS__(k); } \
    template<class Q> requires transparent<Compare> auto name(const Q& k) { using It = iterator; return __VA_ARGS__(k); } \
    template<class Q> requires transparent<Compare> auto name(const Q& k) const { using It = const_iterator; return __VA_ARGS__(k); }
    VIBES_LOOKUP(find, this->template find_key<It>)
    VIBES_LOOKUP(lower_bound, this->template bound<It, false>)
    VIBES_LOOKUP(upper_bound, this->template bound<It, true>)
#undef VIBES_LOOKUP
    std::pair<iterator, iterator> equal_range(const Key& k) { return range<iterator>(k); }
    std::pair<const_iterator, const_iterator> equal_range(const Key& k) const { return range<const_iterator>(k); }
    template<class Q> requires transparent<Compare>
    std::pair<iterator, iterator> equal_range(const Q& q) { return range<iterator>(q); }
    template<class Q> requires transparent<Compare>
    std::pair<const_iterator, const_iterator> equal_range(const Q& q) const { return range<const_iterator>(q); }

    std::size_t count_present(std::span<const Key> keys) const { return tree_.count_present(keys, comp_); }
    [[gnu::always_inline]] bool contains(const Key& k) const {
        if constexpr (tree::quick && (tree::exact || !tree::branches)) return has(k);
        else if constexpr (tree::quick) return tree_.small() ? has(k) : called_has(k);
        else return called_has(k);
    }
    template<class Q> requires transparent<Compare>
    bool contains(const Q& q) const { return find(q) != end(); }
    size_type count(const Key& k) const {
        if constexpr (multi) return count_like(k);
        else return contains(k);
    }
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
        if constexpr (std::forward_iterator<I>) if (empty() && first != last) expect(static_cast<size_type>(std::ranges::distance(first, last)));
        for (; first != last; ++first) emplace_hint(end(), *first);
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
#if VIBES_CPP23_RANGES
    template<elements_of<value_type> R>
    void insert_range(R&& r) {
        if constexpr (std::ranges::common_range<R> && input_iterator<std::ranges::iterator_t<R>>) insert(std::ranges::begin(r), std::ranges::end(r));
        else for (auto&& v : r) emplace_hint(end(), std::forward<decltype(v)>(v));
    }
#endif
    template<class... Args>
    inserted emplace(Args&&... args) { return result(emplace_at(anywhere(), std::forward<Args>(args)...)); }
    template<class... Args>
    iterator emplace_hint(const_iterator hint, Args&&... args) { return emplace_at(near(hint), std::forward<Args>(args)...).first; }

    // ------------------------------------------------------ removal

    iterator erase(const_iterator pos) noexcept {
        pos.look();
        if constexpr (!calm_end()) return erase_some<true>(pos, pos);
        else return erase_run(pos, 1);
    }
    iterator erase(iterator pos) noexcept requires(is_map) { return erase(const_iterator(pos)); }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        if (first != last && first == begin() && last == end()) {
            clear();
            return end();
        }
        while (first != last) {
            first.look();
            if constexpr (!calm_end()) first = erase_some<false>(first, last);
            else {
                link** stop = tree_.small() ? tree_.list() + size() : end_of(static_cast<leaf*>(first.item_->home));
                if (last.item_->home == first.item_->home) {
                    last.look();
                    stop = last.cell_;
                }
                first = erase_run(first, static_cast<int>(stop - first.cell_));
            }
        }
        return iterator(first.item_, first.cell_);
    }
    size_type erase(const Key& k) {
        if constexpr (multi) return erase_like(k);
        cursor c;
        if (!anywhere()(c, k)) return 0;
        link* e = *cell(c);
        if constexpr (!calm_end()) {
            const std::uint16_t before = tree_.swap_state(1);
            unlist(c, 1);
            destroy(e);
            calm_down(before);
        } else {
            destroy(e);
            note_change();
            if (!unlist(c, 1)) emptied();
        }
        return 1;
    }
#if __cplusplus > 202002L
    // Not for what converts to an iterator, which means the element there.
    template<class Q> requires(transparent<Compare> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    size_type erase(Q&& q) { return erase_like(q); }
#endif

    // ------------------------------------------------- node handles

    // An element leaves with its memory and can go to any container with the same elements
    // and an equal allocator. See nodes.hpp.
    node_type extract(const_iterator pos) {
        want();
        if (!tree_.alone()) nodes::refuse();
        pos.look();
        node_type node = store::template make<node_type>(pos.item_, alloc_);
        detach(pos);
        return node;
    }
    node_type extract(iterator pos) requires(is_map) { return extract(const_iterator(pos)); }
    node_type extract(const Key& k) {
        const const_iterator it = lower_bound(k);
        return it == end() || comp_(k, key_of(it)) ? node_type() : extract(it);
    }
#if __cplusplus > 202002L
    template<class Q> requires(transparent<Compare> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    node_type extract(Q&& q) {
        const const_iterator it = std::as_const(*this).find(q);
        return it == end() ? node_type() : extract(it);
    }
#endif
    using insert_return_type = std::conditional_t<multi, none, nodes::insert_result<iterator, node_type>>;
    auto insert(node_type&& node) {
        if constexpr (multi) return insert(end(), std::move(node));
        else {
            insert_return_type r;
            r.position = end();
            if (node) {
                std::tie(r.position, r.inserted) = adopt_node(anywhere(), node);
                r.node = std::move(node);
            }
            return r;
        }
    }
    iterator insert(const_iterator hint, node_type&& node) { return node ? adopt_node(near(hint), node).first : end(); }
    template<class C, bool M>
    void merge(pinned_core<Key, Mapped, C, Allocator, M>& o) {
        want();
        o.want();
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(o)>, pinned_core>) if (this == std::addressof(o)) return;
        if (o.empty()) return;
        if (!o.tree_.alone()) nodes::refuse();
        merged<value_type>::any.store(true, std::memory_order_relaxed);
        for (auto it = o.cbegin(); it != o.cend();) {
            it.look();
            const auto next = std::next(it);
            adopt(near(end()), static_cast<element*>(it.item_), [&] { o.detach(it); });
            it = next;
        }
    }
    template<class C, bool M>
    void merge(pinned_core<Key, Mapped, C, Allocator, M>&& o) { merge(o); }

    // Destructors must not use the container here, as with std.
    void clear() noexcept {
        if constexpr (!calm()) if (tree_.restless()) [[unlikely]] return clear_restless();
        end_all();
        tree_.release(alloc_);
    }
    // Allocators don't throw when they are swapped, and unequal ones that stay behind are not allowed.
    void swap(pinned_core& o) noexcept(std::is_nothrow_swappable_v<Compare>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(comp_, o.comp_);
        swap(tree_, o.tree_);
    }

    friend bool operator==(const pinned_core& a, const pinned_core& b) { return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin()); }
    friend auto operator<=>(const pinned_core& a, const pinned_core& b) requires ordered_values<Key, Mapped> {
        const auto by = []<class T>(const T& x, const T& y) {
            if constexpr (std::three_way_comparable<T>) return x <=> y;
            else return x < y ? std::weak_ordering::less : y < x ? std::weak_ordering::greater : std::weak_ordering::equivalent;
        };
        return std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end(), [&](const value_type& x, const value_type& y) {
            if constexpr (!is_map) return by(x, y);
            else {
                using order = std::common_comparison_category_t<decltype(by(x.first, y.first)), decltype(by(x.second, y.second))>;
                const order r = by(x.first, y.first);
                return r != 0 ? r : order(by(x.second, y.second));
            }
        });
    }

protected:
    // ---------------------------------------------------- positions

    static const Key& key_of(const const_iterator& it) noexcept { return layout::key_of(it.item_); }
    static link** end_of(leaf* l) noexcept { return l->items.at + l->keys.count; }
    link** list_of(void* l) const noexcept { return l ? static_cast<leaf*>(l)->items.at : tree_.list(); }
    link** cell(const cursor& c) const noexcept { return list_of(c.leaf) + c.pos; }
    iterator here(const cursor& c) const noexcept { return iterator(cell(c)); }
    // From an iterator that is current. The path is missing.
    void find_cursor(cursor& c, const const_iterator& it) const noexcept {
        c.leaf = tree_.small() ? nullptr : it.item_->home;
        c.pos = static_cast<int>(it.cell_ - list_of(c.leaf));
    }
    template<class It>
    It few_at(int p) const noexcept { return p < static_cast<int>(size()) ? It(tree_.list() + p) : It(tree_.end_link()); }
    template<class It>
    It at(const cursor& c) const noexcept {
        if (c.leaf) return It(static_cast<leaf*>(c.leaf), c.pos);
        return tree_.small() ? few_at<It>(c.pos) : It(tree_.end_link());
    }
    // The same if c can be one past the end of a leaf.
    iterator after(const cursor& c) const noexcept {
        auto* l = static_cast<leaf*>(c.leaf);
        return l && c.pos == l->keys.count ? iterator::after(l) : at<iterator>(c);
    }
    template<class It>
    It first() const noexcept {
        if (empty()) return It(tree_.end_link());
        return It(list_of(tree_.small() ? nullptr : tree_.front()));
    }

    // All searches for a place fill the cursor and return whether the key is there and must
    // not be added again. The path is complete whenever the leaf is full.
    auto anywhere() const noexcept {
        return [this](cursor& c, const Key& k) {
            if constexpr (multi) return place<true>(c, k);
            else {
                if (!tree_.small()) return tree_.locate(c, k, comp_);
                c.leaf = nullptr;
                return tree_.find_few(c.pos, k, comp_);
            }
        };
    }
    // Before the keys equal to k, or with Inclusive after them.
    template<bool Inclusive>
    bool place(cursor& c, const Key& k) const {
        c.leaf = nullptr;
        c.pos = 0;
        if (tree_.empty()) c.leaf = tree_.small() ? nullptr : tree_.root();
        else if (tree_.small()) c.pos = tree_.template rank_few<Inclusive>(k, comp_);
        else tree_.template seek<Inclusive>(c, k, comp_);
        return false;
    }
    // After all others.
    void back(cursor& c) const noexcept {
        if (!tree_.small() && tree_.last(c)) ++c.pos;
        else {
            c.leaf = tree_.small() ? nullptr : tree_.root();
            c.pos = static_cast<int>(size());
        }
    }
    // The hint was wrong.
    VIBES_OUT_OF_LINE bool elsewhere(cursor& c, const Key& k) const { return anywhere()(c, k); }
    // Constant time when k belongs immediately before the hint.
    auto near(const_iterator hint) const noexcept {
        return [this, hint](cursor& c, const Key& k) mutable {
            // Whether an element with key b may directly follow one with key a.
            const auto follows = [this](const Key& b, const Key& a) { return multi ? !comp_(b, a) : comp_(a, b); };
            if (tree_.empty()) return elsewhere(c, k);
            if (hint.item_ == tree_.end_link()) {
                back(c);
                --c.pos;
                if (!follows(k, c.leaf ? tree_.key(c) : layout::key_of(*cell(c)))) return elsewhere(c, k);
                ++c.pos;
                return false;
            }
            if (!multi && tree_.small()) return elsewhere(c, k);
            if (!follows(key_of(hint), k)) return multi ? place<false>(c, k) : elsewhere(c, k); // All equal keys come after the hint.
            if (hint.item_ != first<const_iterator>().item_ && !follows(k, key_of(std::prev(hint)))) return elsewhere(c, k);
            hint.look();
            find_cursor(c, hint);
            if (c.leaf && tree_.full(c.leaf)) tree_.climb(c);
            return false;
        };
    }

    // ------------------------------------------------------- lookup

    // Whether k is the only key, for ++m[k]. With Clang, which calls insert_at(), asking here
    // would cost the other sizes as much as it gains with one element.
    [[gnu::always_inline]] bool has_only([[maybe_unused]] const Key& k) const noexcept {
#if defined(__clang__)
        return false;
#else
        return tree_.size() == 1 && tree_.small() && tree_.few_are_only(k);
#endif
    }
    iterator only() const noexcept { return iterator(tree_.list()); }
    [[gnu::always_inline]] bool has(const Key& k) const {
        int p;
#if (VIBES_BMINUS_AVX512 || VIBES_NARROW) && !defined(__clang__)
        // GCC would compute the answer from the last comparison of the texts. After a branch,
        // the CPU goes on with its guess and need not wait until it has read the element.
        // Clang makes a branch by itself, and would wait with this.
        if constexpr (layout::leaf_guide == guide::prefix) {
            if (tree_.small() ? !tree_.lookup_few(p, k, comp_) : !tree_.lookup(k, comp_, p)) return false;
            return one_by_one(true);
        }
#endif
        if (tree_.small()) return tree_.lookup_few(p, k, comp_);
        return tree_.lookup(k, comp_, p) != nullptr;
    }
    // The called_ ones leave it to the compiler whether to inline them.
    bool called_has(const Key& k) const { return has(k); }
    template<class It, class Q>
    [[gnu::always_inline]] It find_key(const Q& q) const {
        if constexpr (!std::is_same_v<Q, Key>) {
            const It it = bound<It, false>(q);
            return it.item_ != tree_.end_link() && !comp_(q, key_of(it)) ? it : It(tree_.end_link());
        } else if constexpr (tree::quick) return look_up<It>(q);
        else return called_look_up<It>(q);
    }
    template<class It>
    It called_look_up(const Key& k) const { return look_up<It>(k); }
    template<class It>
    [[gnu::always_inline]] It look_up(const Key& k) const {
        int p;
        if (tree_.small()) return tree_.lookup_few(p, k, comp_) ? It(tree_.list() + p) : It(tree_.end_link());
        void* l = tree_.lookup(k, comp_, p);
        return l ? It(static_cast<leaf*>(l), p) : It(tree_.end_link());
    }
    template<class It, bool Inclusive, class Q>
    [[gnu::always_inline]] It bound(const Q& q) const {
        if constexpr (tree::quick) return bound_here<It, Inclusive>(q);
        else return called_bound<It, Inclusive>(q);
    }
    template<class It, bool Inclusive, class Q>
    It called_bound(const Q& q) const { return bound_here<It, Inclusive>(q); }
    template<class It, bool Inclusive, class Q>
    [[gnu::always_inline]] It bound_here(const Q& q) const {
        if (tree_.small()) return few_at<It>(tree_.template rank_few<Inclusive>(q, comp_));
        return bound_in_tree<It, Inclusive>(q);
    }
    template<class It, bool Inclusive, class Q>
    It bound_in_tree(const Q& q) const {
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
            if (lo.item_ != tree_.end_link() && !comp_(q, key_of(lo))) ++hi;
            return {lo, hi};
        } else {
            cursor lo, hi;
            find_range(lo, hi, q);
            return {at<It>(lo), at<It>(hi)};
        }
    }
    // Both ends of the elements equal to q.
    template<class Q>
    void find_range(cursor& lo, cursor& hi, const Q& q) const {
        lo.leaf = hi.leaf = nullptr;
        lo.pos = hi.pos = 0;
        if (empty()) return;
        if (tree_.small()) {
            lo.pos = tree_.template rank_few<false>(q, comp_);
            hi.pos = tree_.template rank_few<true>(q, comp_);
            return;
        }
        tree_.template seek<false>(lo, q, comp_);
        hi = lo;
        tree_.seek_after(hi, q, comp_);
        tree_.settle(lo);
        tree_.settle(hi);
    }
    // Reads only the nodes, not the elements.
    template<class Q>
    size_type count_like(const Q& q) const {
        cursor lo, hi;
        find_range(lo, hi, q);
        if (tree_.small()) return static_cast<size_type>(hi.pos - lo.pos);
        size_type n = 0;
        tree_.each_leaf(lo, hi, [&](void*, int from, int to) {
            n += static_cast<size_type>(to - from);
            return true;
        });
        return n;
    }

    // ------------------------------------------------ adding elements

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
#if defined(__clang__)
        return add_apart(c, find, std::forward<Args>(args)...);
#else
        return add<false>(c, find, std::forward<Args>(args)...);
#endif
    }
    // Searching and adding together are too large for Clang to inline, and the iterator of a key
    // that is there then comes back through memory. GCC's insertions would get slower.
    template<class Find, class... Args>
    VIBES_OUT_OF_LINE std::pair<iterator, bool> add_apart(cursor& c, Find& find, Args&&... args) { return add<false>(c, find, std::forward<Args>(args)...); }
    template<class Find, class... Args>
    std::pair<iterator, bool> emplace_at(Find find, Args&&... args) {
        // When the arguments contain the key, look before constructing anything.
        if constexpr (has_key<Key, is_map, std::remove_cvref_t<Args>...>) {
            return insert_at(find, key_in(args...), std::forward<Args>(args)...);
        } else if constexpr (calm() && (quiet<Args> && ...)) {
            reserve_element();
            listing_guard made{this, create(std::forward<Args>(args)...)};
            cursor c;
            if (find(c, layout::key_of(made.e))) return {here(c), false};
            if (!tree_.small()) tree_.prepare(alloc_, c);
            put(c, std::exchange(made.e, nullptr));
            return {here(c), true};
        } else if constexpr (calm()) {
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
        if constexpr (calm() && (quiet<Args> && ...)) {
            if constexpr (std_allocator<Allocator> && few::fits) if (tree_.blank(alloc_)) return {add_first(std::forward<Args>(args)...), true};
            if (reserve_element() && !empty()) tree_.place(c, c.pos);
            if (!tree_.small()) tree_.prepare(alloc_, c);
            put(c, create(std::forward<Args>(args)...));
            return {here(c), true};
        } else if constexpr (calm()) {
            // Only the arguments are the user's, so the value can be moved in when it is done.
            value_type made(std::forward<Args>(args)...);
            if (find(c, layout::traits::key(made))) return {taken<Assign>(c, made), false};
            return add<false>(c, find, std::move(made));
        } else return add_watched<Assign, true>(c, find, std::forward<Args>(args)...);
    }
    // The first element, before the container has any memory. Nothing has to move, and the
    // compiler knows where in the first block everything is.
    template<class... Args>
    VIBES_OUT_OF_LINE iterator add_first(Args&&... args) {
        tree_.start_few(alloc_);
#if defined(__GNUC__)
        if (!tree_.small()) __builtin_unreachable(); // Or GCC warns about reading a tree in the block.
#endif
        tree_.insert_first(create(std::forward<Args>(args)...));
        return iterator(tree_.list());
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
        if (!hold_place(c, find, layout::key_of(made.e))) return {taken<Assign>(c, made.e->value), false};
        put(c, std::exchange(made.e, nullptr));
        return {here(c), true};
    }
    // Get the memory to list k at c. If something changed, look again. Returns whether k
    // still isn't there.
    template<class Find>
    bool hold_place(cursor& c, Find& find, const Key& k) {
        do {
            if (tree_.changed()) [[unlikely]] {
                settle();
                if (find_again(c, find, k)) return false;
            }
            if (!tree_.small()) tree_.prepare(alloc_, c);
        } while (!std_allocator<Allocator> && tree_.changed());
        return true;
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
    // Memory for one more element. Returns whether the small form just became a tree.
    bool reserve_element() {
        const bool planted = tree_.small() && tree_.prepare_few(alloc_);
        if (!tree_.small()) tree_.reserve_element(alloc_);
        return planted;
    }
    // Get the right amount of memory for the first n elements at once.
    void expect(size_type n) {
        if (!few::fits || !tree_.small() || tree_.room() != 0 || n > few::limit) return;
        const int room = few::room_for(static_cast<int>(n));
        if constexpr (std_allocator<Allocator>) grow(room, n);
        else {
            const watch w(*this);
            grow(room, n);
        }
    }
    void grow(int room, size_type n) {
        if (const auto* code = tree_.becomes_alone(alloc_)) [[unlikely]] code->expect(tree_, alloc_, room, n);
        else tree_.grow_few(alloc_, room);
    }
    // Returns whether the path in c still holds.
    bool put(cursor& c, element* e) noexcept {
        if (!tree_.small()) return tree_.insert(c, typename tree::hang{e});
        tree_.insert_few(c.pos, e);
        return true;
    }

    // --------------------------------- while the program's code runs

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
    // Writes the state once on each path. GCC 13 to 15 drop a write before stay_restless() also
    // where that isn't called, if an exception is on its way.
    void calm_down(std::uint16_t before) noexcept {
        if (before || (empty() && !tree_.small())) [[unlikely]] stay_restless(before);
        else tree_.swap_state(0);
    }
    // Inside another watch, or in a tree without any element left.
    VIBES_RARE void stay_restless(std::uint16_t before) noexcept {
        tree_.swap_state(before);
        if (before) tree_.note_change();
        else tree_.release(alloc_);
    }
    // All elements leave the container before the first is destroyed. Erasing one at a time
    // would put the code that balances a tree into every program that destroys one.
    VIBES_RARE void clear_restless() noexcept {
        link* e = tree_.unlist_all();
        if (tree_.restless()) tree_.keep_root();
        note_change();
        while (e) {
            auto* next = static_cast<link*>(e->home);
            destroy(e);
            e = next;
        }
    }
    void note_change() noexcept { if constexpr (!calm()) tree_.note_change(); }

    // ------------------------------------------------- node handles

    // Whatever uses node handles has to say so.
    static void want() noexcept { nodes::want<typename layout::template nodes<Allocator>>(); }
    // Take the element at a current iterator out, but leave it as it is.
    void detach(const const_iterator& it) noexcept {
        cursor c;
        find_cursor(c, it);
        if (!c.leaf) --tree_.made();
        else if (!tree_.stays_local(c, 1)) tree_.climb(c);
        note_change();
        if (!unlist(c, 1)) emptied();
    }
    template<class Find>
    std::pair<iterator, bool> adopt_node(Find find, node_type& node) {
        want();
        return adopt(find, store::look(node), [&] { store::forget(node); });
    }
    // Add an element that has memory of its own, unless its key is here. Calls leave() once
    // nothing can fail any more.
    template<class Find, class Leave>
    std::pair<iterator, bool> adopt(Find find, element* e, Leave leave) {
        if (!tree_.alone()) {
            if (!empty() || tree_.restless()) nodes::refuse();
            tree_.release(alloc_);
        }
        cursor c;
        const Key& k = layout::key_of(e);
        if (find(c, k)) return {here(c), false};
        const watch w(*this);
        if (tree_.small() && tree_.prepare_alone(alloc_, false)) find_leaf(c);
        settle();
        if (!hold_place(c, find, k)) return {here(c), false};
        leave();
        put(c, e);
        if (tree_.small()) ++tree_.made();
        else tree_.drop_spare(alloc_);
        return {here(c), true};
    }

    // ---------------------------------------------- removing elements

    void end_value(link* e) noexcept { alloc_traits::destroy(alloc_, std::addressof(static_cast<element*>(e)->value)); }
    void destroy(link* e) noexcept {
        end_value(e);
        tree_.give_element(e);
    }
    // Destroys all values, and nothing else.
    void end_all() noexcept {
        if constexpr (!std::is_trivially_destructible_v<value_type> || requires(Allocator& a, value_type* v) { a.destroy(v); }) {
            if (!tree_.small()) end_tree();
            else if (const size_type n = size()) for (link **l = tree_.list(), **const last = l + n; l != last; ++l) end_value(*l);
        }
    }
    VIBES_OUT_OF_LINE void end_tree() noexcept {
        cursor c;
        for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {
            leaf& l = tree_.at(c.leaf);
            for (int i = 0; i < l.keys.count; ++i) end_value(l.items[i]);
        }
    }
    // Take n elements at c out of the list. Returns false if a tree has none left.
    bool unlist(cursor& c, int n) noexcept {
        if (tree_.small()) return tree_.erase_few(c.pos, n), true;
        tree_.erase(c, n);
        if (!empty()) return true;
        tree_.keep_root();
        return false;
    }
    // The last element of a tree was erased.
    void emptied() noexcept {
        if (!tree_.restless()) clear();
    }
    template<class Q>
    size_type erase_like(const Q& q) {
        const size_type before = size();
        const auto [lo, hi] = range<const_iterator>(q);
        erase(lo, hi);
        return before - size();
    }
    // Erase one element or more from a current iterator on, but not last. A destructor can
    // use the container, so each element is taken out before it is destroyed, and the next one
    // is known by then, as with std. If nothing else changes, the rest of the leaf follows.
    template<bool One>
    iterator erase_some(const const_iterator& it, const const_iterator& last) noexcept {
        const std::uint16_t before = tree_.swap_state(1);
        cursor c;
        find_cursor(c, it);
        while (true) {
            link* e = *cell(c);
            if (!tree_.stays_local(c, 1)) tree_.climb(c);
            const bool left = unlist(c, 1);
            const iterator next = left ? after(c) : end();
            destroy(e);
            if (One || tree_.changed() || next == last || !left || next.cell_ != cell(c)) {
                calm_down(before);
                return next;
            }
        }
    }
    // Erase n elements from a current iterator on, all in the same list.
    iterator erase_run(const const_iterator& it, int n) noexcept {
        cursor c;
        find_cursor(c, it);
        for (int i = 0; i < n; ++i) destroy(it.cell_[i]);
        note_change();
        if (!tree_.stays_local(c, n)) tree_.climb(c);
        if (unlist(c, n)) return after(c);
        emptied();
        return end();
    }

    // ------------------------------------------- whole containers

    bool same_alloc(const pinned_core& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    // This container is empty and holds no memory. With interchangeable allocators a
    // move-only key need never move from const.
    void take(pinned_core& o) {
        if (same_alloc(o)) tree_ = std::move(o.tree_);
        else if constexpr (!alloc_traits::is_always_equal::value) {
            append<true>(o);
            o.clear();
        }
    }
    // Add the elements of o to this container, which has none. They are in order already.
    template<bool Move>
    void append(const pinned_core& o) {
        expect(o.size());
        const watch w(*this);
        cursor c;
        bool known = false;
        for (auto it = o.begin(); it != o.end(); ++it) {
            const bool planted = reserve_element();
            if (planted || !known) back(c);
            if (std_allocator<Allocator> && planted) settle(); // Nothing else can have changed.
            auto& v = static_cast<element*>(it.item_)->value;
            listing_guard made{this, create(static_cast<std::conditional_t<Move, value_type&&, const value_type&>>(v))};
            if constexpr (calm()) { // Without the comparator, as in std.
                if (!tree_.small()) tree_.prepare(alloc_, c);
                known = true;
            } else {
                auto find = anywhere();
                known = hold_place(c, find, layout::key_of(made.e));
            }
            if (known) known = put(c, std::exchange(made.e, nullptr));
            ++c.pos;
        }
    }
    // Calls would take longer than copying small elements.
    [[gnu::flatten]] void append_fast(const pinned_core& o) { append<false>(o); }
    void copy(const pinned_core& o) {
        if constexpr (!calm()) append_fast(o);
        else if (tree_.becomes_alone(alloc_)) [[unlikely]] append<false>(o);
        else remake(o);
    }
    // The same if that runs no code of the program. A small form may have elements.
    void remake(const pinned_core& o) {
        if (o.empty()) return;
        struct guard {
            pinned_core* owner;
            element *first = nullptr, *next = nullptr;
            ~guard() {
                if (!owner) return;
                while (next != first) owner->end_value(--next);
                owner->tree_.release(owner->alloc_);
            }
        } now{nullptr};
        const auto make = [&](void* place, const link* e) {
            auto* made = ::new (place) element;
            alloc_traits::construct(alloc_, std::addressof(made->value), static_cast<const element*>(e)->value);
            return made;
        };
        if (o.tree_.small()) return tree_.copy_few(alloc_, o.tree_, make, [&](link* e) { end_value(e); });
        now.owner = this;
        tree_.copy(alloc_, o.tree_, [&](void* place, const link* e) {
            constexpr bool undo = !std::is_trivially_destructible_v<value_type>;
            if (undo && !now.first) now.first = now.next = static_cast<element*>(place);
            auto* made = make(place, e);
            if (undo) now.next = made + 1;
            return made;
        });
        now.owner = nullptr;
    }
    // Become a copy of o in the memory that is there, as std does, if that fits.
    bool refill(const pinned_core& o) {
        if constexpr (!few::fits || !std::is_nothrow_copy_assignable_v<Compare>) return false;
        else {
            if (!tree_.can_refill(o.tree_) || tree_.restless()) return false;
            if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) {
                if (!same_alloc(o)) return false;
                alloc_ = o.alloc_;
            }
            comp_ = o.comp_;
            link* old = nullptr; // The elements of a small form, without values.
            if (!calm() || !tree_.small()) {
                end_all();
                old = tree_.unlist_all(true);
            }
            if constexpr (calm()) remake(o);
            else {
                while (old) tree_.give_element(std::exchange(old, static_cast<link*>(old->home)));
                tree_.keep_root();
                append_fast(o);
            }
            return true;
        }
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

// What set, multiset, map and multimap each need under their own name. GCC 12 deduces
// map{...} only from a constructor in the class itself.
#define VIBES_ORDERED_MEMBERS(type) \
    using core::core; \
    type() = default; \
    type(std::initializer_list<typename core::value_type> values, const std::type_identity_t<Compare>& comp = Compare(), \
         const std::type_identity_t<Allocator>& alloc = Allocator()) : core(values, comp, alloc) {} \
    type(const type& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {} \
    type(type&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {} \
    type& operator=(std::initializer_list<typename core::value_type> values) { \
        this->clear(); \
        this->insert(values); \
        return *this; \
    } \
    friend void swap(type& a, type& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

// V is the type of the values given. After the element type come key and mapped type.
#define VIBES_ORDERED_GUIDES(type, element, key, ...) \
    template<detail::guides::iterator I, detail::guides::not_allocator C = std::less<key<detail::guides::element_t<I>>>, \
             detail::guides::allocator A = std::allocator<element<detail::guides::element_t<I>>>, class V = detail::guides::element_t<I>> \
    type(I, I, C = C(), A = A()) -> type<__VA_ARGS__, C, A>; \
    template<detail::guides::iterator I, detail::guides::allocator A, class V = detail::guides::element_t<I>> \
    type(I, I, A) -> type<__VA_ARGS__, std::less<key<V>>, A>; \
    template<class V, detail::guides::not_allocator C = std::less<key<V>>, detail::guides::allocator A = std::allocator<element<V>>> \
    type(std::initializer_list<V>, C = C(), A = A()) -> type<__VA_ARGS__, C, A>; \
    template<class V, detail::guides::allocator A> \
    type(std::initializer_list<V>, A) -> type<__VA_ARGS__, std::less<key<V>>, A>; \
    VIBES_RANGE_GUIDES(type, element, key, __VA_ARGS__)
#if VIBES_CPP23_RANGES
#define VIBES_RANGE_GUIDES(type, element, key, ...) \
    template<std::ranges::input_range R, detail::guides::not_allocator C = std::less<key<std::ranges::range_value_t<R>>>, \
             detail::guides::allocator A = std::allocator<element<std::ranges::range_value_t<R>>>, class V = std::ranges::range_value_t<R>> \
    type(std::from_range_t, R&&, C = C(), A = A()) -> type<__VA_ARGS__, C, A>; \
    template<std::ranges::input_range R, detail::guides::allocator A, class V = std::ranges::range_value_t<R>> \
    type(std::from_range_t, R&&, A) -> type<__VA_ARGS__, std::less<key<V>>, A>;
#else
#define VIBES_RANGE_GUIDES(...)
#endif
#define VIBES_SET_GUIDES(type) VIBES_ORDERED_GUIDES(type, std::type_identity_t, std::type_identity_t, V)
#define VIBES_MAP_GUIDES(type) VIBES_ORDERED_GUIDES(type, detail::guides::pair_t, detail::guides::key_t, detail::guides::key_t<V>, detail::guides::mapped_t<V>)
