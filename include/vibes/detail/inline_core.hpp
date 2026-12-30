#pragma once

#include "bminus_tree.hpp"
#include "values.hpp"

#include <cassert>
#include <concepts>
#include <cstdlib>
#include <initializer_list>

// What fastset, fastmap and those without iterators in bare.hpp share. Keys and mapped
// values lie inside the leaves and move whenever the tree changes, so nothing
// that points at them survives a change. See wiki/bminus.md.
namespace vibes::detail::bminus {

template<class> inline constexpr bool removed = false; // For types that are only here to say what to use now.

template<class Key, class Mapped, class Compare> // Mapped is none for sets.
struct inline_layout {
    static constexpr bool pinned = false;
    // Inner nodes copy keys up to this size. Larger ones are read from the leaves.
    static constexpr std::size_t largest_copy = 32;
    static constexpr guide inner_guide = pick_guide<Key, Compare>(largest_copy);
    static constexpr guide leaf_guide = inner_guide == guide::follow ? guide::copy : inner_guide;
    static constexpr direction dir = direction_of<Compare, Key>;
    static constexpr bool tight = inner_guide == guide::copy && !(dir != direction::unknown && order_is_fixed<Key>);
    static constexpr bool items_are_leaves = inner_guide == guide::prefix || inner_guide == guide::follow;
    static constexpr bool all_plain = plain<Key> && plain<Mapped>;

    using key_type = Key;
    using mapped_type = Mapped;
    using end_type = none;
    using storage = absent<3>;
    using inner_slot = typename guide_slot<inner_guide, Key>::type;
    using inner_item = std::conditional_t<items_are_leaves, index, none>; // The leaf that ends with the separator.
    using leaf_slot = typename guide_slot<leaf_guide, Key>::type;
    static constexpr bool prefixed = leaf_guide == guide::prefix;

    // For a set of 32-bit keys this is two cache lines, as in Slotin's tree.
    struct alignas(64) leaf {
        guides<leaf_slot, leaf_guide == guide::number || prefixed, dir> keys;
        [[no_unique_address]] cells<std::conditional_t<prefixed, Key, absent<1>>> whole;
        [[no_unique_address]] cells<std::conditional_t<std::is_same_v<Mapped, none>, absent<2>, Mapped>> mapped;

        void clear() noexcept { keys.clear(); }
        // A free leaf has no keys, so the link can use their space.
        index free_link() const noexcept {
            index i;
            std::memcpy(&i, static_cast<const void*>(this), sizeof i);
            return i;
        }
        void set_free_link(index i) noexcept { std::memcpy(static_cast<void*>(this), &i, sizeof i); }
        void take_all(leaf& o) noexcept {
            keys.count = 0;
            if (o.keys.count) move(*this, 0, o, 0, o.keys.count, 0);
            keys.count = o.keys.count;
            keys.pad(keys.count);
            if (!keys.count) set_free_link(o.free_link()); // Padding wrote over it.
        }
    };

    static const Key& key(const leaf& l, int i) noexcept {
        if constexpr (prefixed) return l.whole[i];
        else return l.keys[i];
    }
    static const Key& item_key(const auto& t, index i) noexcept { return key(t.at(i), t.at(i).keys.count - 1); }
    static inner_slot slot_of(const Key& k) noexcept {
        if constexpr (inner_guide == guide::prefix) return prefix_of(std::string_view(k));
        else if constexpr (inner_guide == guide::follow) return {};
        else return k;
    }
    static inner_item last_item(const leaf&, index i) noexcept {
        if constexpr (items_are_leaves) return i;
        else return {};
    }

    static void open(leaf& l, int p, int n = 1) noexcept {
        l.keys.move_up(p, l.keys.count, n);
        l.whole.move_up(p, l.keys.count, n);
        l.mapped.move_up(p, l.keys.count, n);
    }
    static void close(leaf& l, int p, int n) noexcept {
        l.keys.close_gap(p + n, l.keys.count, n);
        l.whole.close_gap(p + n, l.keys.count, n);
        l.mapped.close_gap(p + n, l.keys.count, n);
    }
    static void move(leaf& to, int p, leaf& from, int i, int n, index) noexcept {
        to.keys.take(p, from.keys, i, n);
        to.whole.take(p, from.whole, i, n);
        to.mapped.take(p, from.mapped, i, n);
    }
    static void put(leaf& l, int p, Key&& k, Mapped&& m) noexcept {
        if constexpr (prefixed) l.keys.make(p, slot_of(k));
        if constexpr (prefixed) l.whole.make(p, std::move(k));
        else l.keys.make(p, std::move(k));
        l.mapped.make(p, std::move(m));
    }
    static void destroy(leaf& l, int p) noexcept {
        if constexpr (prefixed) l.whole.destroy(p);
        else l.keys.destroy(p);
        l.mapped.destroy(p);
    }
};

template<class Key, class Mapped, class Compare, class Allocator, class Layout = inline_layout<Key, Mapped, Compare>>
class inline_core {
    static_assert(std::is_nothrow_move_constructible_v<Key> && std::is_nothrow_destructible_v<Key>, "Keys move inside the tree. Use vibes::set or vibes::map if they cannot.");
    static_assert(std::is_nothrow_move_constructible_v<Mapped> && std::is_nothrow_destructible_v<Mapped>, "Values move inside the tree. Use vibes::map if they cannot.");

protected:
    using layout = Layout;
    using tree = bminus::tree<layout>;
    using leaf = typename layout::leaf;
    using cursor = typename tree::cursor;
    using alloc_traits = std::allocator_traits<Allocator>;
    static constexpr bool is_map = !std::is_same_v<Mapped, none>;

    template<class> friend struct inspect; // Defined by the tests.

    // An argument may lie in this very container. Searching can sort lazy leaves, which
    // moves it, so they keep a copy.
    template<class T>
    using kept = std::conditional_t<tree::lazy && std::copy_constructible<T>, T, const T&>;

public:
    using core_type = inline_core; // For the tests.
    using key_type = Key;
    using key_compare = Compare;
    using allocator_type = Allocator;
    using size_type = std::size_t;

    inline_core() requires std::default_initializable<Compare> && std::default_initializable<Allocator> : comp_(), alloc_() {}
    explicit inline_core(const Compare& comp, const Allocator& alloc = Allocator()) : comp_(comp), alloc_(alloc) {}
    explicit inline_core(const Allocator& alloc) : comp_(), alloc_(alloc) {}
    inline_core(const inline_core& o)
        : inline_core(o.comp_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { copy(o); }
    inline_core(inline_core&& o) noexcept(std::is_nothrow_copy_constructible_v<Compare>) : comp_(o.comp_), alloc_(std::move(o.alloc_)) { steal(o); }
    ~inline_core() { clear(); }

    inline_core& operator=(const inline_core& o) {
        if (this == std::addressof(o)) return *this;
        clear();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        comp_ = o.comp_;
        copy(o);
        return *this;
    }
    inline_core& operator=(inline_core&& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_move_assignable_v<Compare>) {
        if (this == std::addressof(o)) return *this;
        clear();
        comp_ = std::move(o.comp_);
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) {
            alloc_ = std::move(o.alloc_);
            steal(o);
        } else if (same_alloc(o)) steal(o);
        else {
            append_all(o, [](auto& x) -> auto&& { return std::move(x); });
            o.clear();
        }
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    key_compare key_comp() const { return comp_; }
    [[nodiscard]] bool empty() const noexcept { return tree_.empty(); }
    size_type size() const noexcept { return tree_.size(); }

    std::size_t count_present(std::span<const Key> keys) const { return tree_.count_present(keys, comp_); }
    [[gnu::always_inline]] bool contains(const Key& k) const {
        if constexpr (tree::quick && (tree::exact || !tree::branches)) return has(k);
        else if constexpr (tree::quick) return tree_.small() ? has(k) : called_has(k);
        else return called_has(k);
    }
    template<class Q> requires transparent<Compare>
    bool contains(const Q& q) const {
        const kept<Q> copy = q;
        const cursor c = bound<false>(copy);
        return c.leaf != nowhere && !comp_(copy, tree_.key(c));
    }

    // Call f(key), or f(key, value), in order. f may return false to stop. f must
    // not change which keys there are.
    template<class F>
    void for_each(F f) const {
        run_all(f);
    }
    template<class F> requires is_map
    void for_each(F f) {
        run_all(f);
    }
    // The same for keys that are not before lo, but before hi.
    template<class F>
    void for_each(const Key& lo, const Key& hi, F f) const { run_between(lo, hi, f); }
    template<class F> requires is_map
    void for_each(const Key& lo, const Key& hi, F f) { run_between(lo, hi, f); }

    // Put every leaf in order now. After this, any number of threads may read at the
    // same time until the next change.
    void sort_leaves() const noexcept requires(tree::lazy) {
        cursor c;
        for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {}
    }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<Key> || !std::is_trivially_destructible_v<Mapped>) {
            cursor c;
            for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {
                for (int i = 0, n = tree_.count(c.leaf); i < n; ++i) destroy(c.leaf, i);
            }
        }
        tree_.release(alloc_);
        ++version_;
    }
    void swap(inline_core& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_swappable_v<Compare>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(comp_, o.comp_);
        swap(tree_, o.tree_);
        ++version_;
        ++o.version_;
    }

    friend bool operator==(const inline_core& a, const inline_core& b) {
        if (a.size() != b.size()) return false;
        cursor x, y;
        a.tree_.first(x);
        b.tree_.first(y);
        for (; x.leaf != nowhere; a.step(x), b.step(y)) {
            if (!(a.tree_.key(x) == b.tree_.key(y))) return false;
            if constexpr (is_map) if (!(a.value(x) == b.value(y))) return false;
        }
        return true;
    }

protected:
    [[gnu::always_inline]] index lookup(const Key& k, int& p) const {
        if constexpr (tree::quick) return tree_.lookup(k, comp_, p);
        else return called_lookup(k, p);
    }
    // The called_ ones leave it to the compiler whether to inline them.
    index called_lookup(const Key& k, int& p) const { return tree_.lookup(k, comp_, p); }
    [[gnu::always_inline]] bool has(const Key& k) const {
        if constexpr (tree::exact && !tree::lazy) if (!tree_.small()) return !tree_.empty() && tree_.has_exact(k);
        int p;
        return tree_.lookup(k, comp_, p) != nowhere;
    }
    bool called_has(const Key& k) const { return has(k); }
    // lookup() for find(). In a leaf that a set gets from it, the key is always k. Comparing
    // them once more tells the compiler, so that code reading the key through the result
    // uses k and does not wait for the leaf. With a return in place of the trap, GCC
    // turns the comparison into a conditional move, which waits.
    // k is read before the search, as Clang goes on with whichever key it read first.
    [[gnu::always_inline]] index locate(const Key& k, int& p) const {
        if constexpr (!is_map && tree::exact && !tree::lazy) {
            const Key wanted = k;
            const index l = lookup(wanted, p);
            if (l != nowhere && tree_.keys(l)[p] != wanted) {
#if defined(__GNUC__) || defined(__clang__)
                __builtin_trap();
#else
                std::abort();
#endif
            }
            return l;
        } else return lookup(k, p);
    }

    static cursor past_end() noexcept {
        cursor c;
        c.leaf = nowhere;
        c.pos = 0;
        return c;
    }
    const Mapped& value(const cursor& c) const noexcept requires is_map { return tree_.mapped(c.leaf)[c.pos]; }
    // Constness of the container is checked by the public functions.
    Mapped* value_at(index l, int p) const noexcept requires is_map { return tree_.mapped(l) + p; }
    void step(cursor& c) const noexcept {
        ++c.pos;
        tree_.settle(c);
    }

    // Whether the search in a tree is inlined, the compiler decides.
    template<bool Inclusive, class Q>
    [[gnu::always_inline]] cursor bound(const Q& q) const {
        if constexpr (tree::quick) return tree_.small() ? bound_in_few<Inclusive>(q) : bound_in_tree<Inclusive>(q);
        else return called_bound<Inclusive>(q);
    }
    template<bool Inclusive, class Q>
    cursor called_bound(const Q& q) const { return tree_.small() ? bound_in_few<Inclusive>(q) : bound_in_tree<Inclusive>(q); }
    template<bool Inclusive, class Q>
    [[gnu::always_inline]] cursor bound_in_few(const Q& q) const {
        cursor c = past_end();
        const int p = tree_.template rank_few<Inclusive>(q, comp_);
        if (p < static_cast<int>(size())) {
            c.leaf = 0;
            c.pos = p;
        }
        return c;
    }
    template<bool Inclusive, class Q>
    cursor bound_in_tree(const Q& q) const {
        cursor c = past_end();
        if (empty()) return c;
        tree_.template seek<Inclusive>(c, q, comp_);
        tree_.settle(c);
        return c;
    }

    // bound() for a key that was at place p of leaf l before some change.
    template<bool Inclusive>
    cursor bound_near(index l, int p, const Key& k) const {
        cursor c;
        c.leaf = l;
        c.pos = p;
        return tree_.template seek_nearby<Inclusive>(c, k, comp_) ? c : bound<Inclusive>(k);
    }

    // The same without a write, which bound_near() may need to put a leaf in order.
    template<bool Inclusive>
    cursor bound_unsorted(index l, int p, const Key& k) const noexcept requires(tree::lazy) {
        if (tree_.small()) return bound_in_few<Inclusive>(k);
        cursor c = past_end();
        if (empty()) return c;
        c.leaf = l;
        c.pos = p;
        tree_.template seek_unsorted<Inclusive>(c, k, comp_);
        return c;
    }

    static Mapped* values_of([[maybe_unused]] const tree& t, [[maybe_unused]] index l) noexcept {
        if constexpr (is_map) return t.mapped(l);
        else return nullptr;
    }
    // Call f. Only returning false stops the iteration.
    template<class F, class... Args>
    static bool go_on(F& f, Args&&... args) {
        if constexpr (std::is_same_v<std::invoke_result_t<F&, Args...>, bool>) return f(std::forward<Args>(args)...);
        else {
            f(std::forward<Args>(args)...);
            return true;
        }
    }
    template<class F>
    void run_all(F& f) const {
        if (tree_.small()) {
            if (!empty()) run_leaf(0, size_type{0}, size(), f);
            return;
        }
        cursor c;
        for (bool more = tree_.first(c); more; more = tree_.next_leaf(c)) {
            if (!run_leaf(c.leaf, 0, tree_.count(c.leaf), f)) break;
        }
    }
    template<class I, class F>
    bool run_leaf(index i, I p, I last, F& f) const {
        const Key* keys = tree_.keys(i);
        Mapped* values = values_of(tree_, i);
        for (; p < last; ++p) {
            if constexpr (!is_map) {
                if (!go_on(f, keys[p])) return false;
            } else if constexpr (std::is_invocable_v<F&, const Key&, Mapped&>) {
                if (!go_on(f, keys[p], values[p])) return false;
            } else if (!go_on(f, keys[p], std::as_const(values[p]))) return false;
        }
        return true;
    }
    template<class F>
    void run(const cursor& from, const cursor& to, F& f) const {
        tree_.each_leaf(from, to, [&](index i, int p, int last) {
            return run_leaf(i, p, last, f);
        });
    }
    template<class F>
    void run_between(kept<Key> lo, kept<Key> hi, F& f) const {
        if (!comp_(lo, hi)) return;
        if (tree_.small()) { // Without cursors, which would go through memory.
            if (empty()) return;
            int first = 0, last = 1;
            if (size() == 1) {
                const Key& only = *tree_.keys(0);
                if (comp_(only, lo) || !comp_(only, hi)) return;
            } else {
                first = tree_.template rank_few<false>(lo, comp_);
                last = tree_.template rank_few<false>(hi, comp_);
            }
            run_leaf(0, first, last, f);
            return;
        }
        run(bound<false>(lo), bound<false>(hi), f);
    }

    // ------------------------------------------------------- changes

    // Insert k unless it is there. Everything that can throw comes first.
    template<class K, class... Args>
    bool add(cursor& c, K&& k, Args&&... args) {
        if (tree_.small()) return add_few(c, std::forward<K>(k), std::forward<Args>(args)...);
        if (tree_.locate(c, k, comp_)) return false;
        Key key(std::forward<K>(k));
        Mapped mapped(std::forward<Args>(args)...);
        tree_.prepare(alloc_, c, key, comp_);
        place(c, std::move(key), std::move(mapped));
        ++version_;
        return true;
    }
    // The same without a tree. Not inlined, because it would make the way through
    // a tree slower.
    template<class K, class... Args>
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    bool add_few(cursor& c, K&& k, Args&&... args) { return add_few_here(c, std::forward<K>(k), std::forward<Args>(args)...); }
    // Where the value for k is then. With add_few() and value_at(), the place would go through memory.
    template<class K, class... Args>
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    auto* value_in_few(K&& k, Args&&... args) {
        cursor c;
        if (!add_few_here(c, std::forward<K>(k), std::forward<Args>(args)...)) return tree_.few_mapped() + c.pos;
        return value_at(c.leaf, c.pos);
    }
    template<class K, class... Args>
    [[gnu::always_inline]] bool add_few_here(cursor& c, K&& k, Args&&... args) {
        c.leaf = 0;
        if (tree_.find_few(c.pos, k, comp_)) return false;
#if defined(__clang__) // GCC's code for 4 to 16 elements would get up to 20% slower.
        if constexpr (tree::few::fits) if (tree_.room() == 0) return add_first(std::forward<K>(k), std::forward<Args>(args)...), true;
#endif
        Key key(std::forward<K>(k));
        Mapped mapped(std::forward<Args>(args)...);
#if defined(__GNUC__) && !defined(__clang__)
        // Tells GCC that the address of the container is known elsewhere. Otherwise it keeps local containers in
        // registers, and every insertion that isn't inlined stores and loads all of their members.
        asm("" : : "r"(this));
#endif
        if (tree_.prepare_few(alloc_)) {
            tree_.prepare(alloc_, c);
            place(c, std::move(key), std::move(mapped));
        } else tree_.insert_few(c.pos, std::move(key), std::move(mapped));
        ++version_;
        return true;
    }
#if defined(__clang__)
    // The first element, before there is any memory. Nothing has to move, and the compiler
    // knows where in the first block everything is.
    template<class K, class... Args>
    VIBES_OUT_OF_LINE void add_first(K&& k, Args&&... args) {
        Key key(std::forward<K>(k));
        Mapped mapped(std::forward<Args>(args)...);
        tree_.start_few(alloc_);
        tree_.insert_first(std::move(key), std::move(mapped));
        ++version_;
    }
#endif
    bool place(cursor& c, Key&& k, Mapped&& m) noexcept {
        return tree_.insert(c, [&](leaf& l, int p, index) { layout::put(l, p, std::move(k), std::move(m)); });
    }
    void destroy(index l, int p) noexcept {
        std::destroy_at(const_cast<Key*>(tree_.keys(l) + p));
        if constexpr (is_map) std::destroy_at(tree_.mapped(l) + p);
    }
    // A tree without elements goes back to the small form.
    void after_erase() noexcept { if (empty() && !tree_.small()) tree_.release(alloc_); }
    size_type remove(const Key& k) {
        cursor c;
        if (tree_.small()) return remove_few(k);
        if (!tree_.locate(c, k, comp_)) return 0;
        destroy(c.leaf, c.pos);
        tree_.erase(c, 1);
        if constexpr (always_move) tree_.moves_soon(alloc_);
        after_erase();
        ++version_;
        return 1;
    }
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    size_type remove_few(const Key& k) {
        int p;
        if (!tree_.find_few(p, k, comp_)) return 0;
        destroy(0, p);
        tree_.erase_few(p, 1);
        if constexpr (always_move) tree_.moves_soon(alloc_);
        ++version_;
        return 1;
    }
    // Remove n elements from a settled place on. Afterwards c is at the one after
    // them. complete says whether c has its path, on entry and on return.
    void remove_run(cursor& c, size_type n, bool& complete) {
        ++version_;
        while (n) {
            const int k = static_cast<int>(std::min<size_type>(n, static_cast<size_type>(tree_.count(c.leaf) - c.pos)));
            if (!complete && !tree_.stays_local(c, k)) {
                tree_.repair(c, comp_);
                complete = true;
            }
            for (int i = c.pos; i < c.pos + k; ++i) destroy(c.leaf, i);
            if (tree_.small()) tree_.erase_few(c.pos, k);
            else if (!tree_.erase(c, k)) complete = false;
            n -= static_cast<size_type>(k);
            settle(c, complete);
        }
        if constexpr (always_move) tree_.moves_soon(alloc_);
        after_erase();
    }
    void settle(cursor& c, bool& complete) const {
        if (c.leaf == nowhere || c.pos < tree_.count(c.leaf)) return;
        if (!complete) tree_.repair(c, comp_);
        complete = true;
        tree_.settle(c);
    }
    template<class P>
    size_type remove_if(P pred) {
        const size_type before = size();
        cursor c;
        tree_.first(c);
        bool complete = true;
        while (c.leaf != nowhere) {
            if (pred(c)) remove_run(c, 1, complete);
            else {
                ++c.pos;
                settle(c, complete);
            }
        }
        return before - size();
    }

private:
    bool same_alloc(const inline_core& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    // This container is empty and holds no memory.
    void steal(inline_core& o) noexcept {
        tree_ = std::move(o.tree_);
        ++version_;
        ++o.version_;
    }
    struct guard { // Copying can stop with a tree that has nothing in it.
        inline_core* owner;
        ~guard() { owner->after_erase(); }
    };
    void copy(const inline_core& o) {
        const guard undo{this};
        if constexpr (layout::all_plain) tree_.copy(alloc_, o.tree_);
        else append_all(o, [](const auto& x) -> const auto& { return x; });
        ++version_;
    }
    // The same if o has one element and no tree. In append_all(), it would slow GCC's code for the others.
    template<class Other, class Pass>
    VIBES_OUT_OF_LINE void append_only(Other& o, Pass pass) {
        using K = std::conditional_t<std::is_const_v<Other>, const Key, Key>;
        auto& key = const_cast<K&>(*o.tree_.keys(0));
        if constexpr (is_map) tree_.append_one(alloc_, o.tree_, pass(key), pass(*values_of(o.tree_, 0)));
        else tree_.append_one(alloc_, o.tree_, pass(key), none{});
    }
    template<class Other, class Pass>
    void append_all(Other& o, Pass pass) {
        cursor from, to = past_end();
        bool known = false;
        if (o.empty()) return;
        const guard undo{this};
        if constexpr (tree::few::fits) if (o.size() == 1 && o.tree_.small()) return append_only(o, pass);
        if (!tree::few::fits || o.size() > capacity) tree_.plant(alloc_);
        else tree_.grow_few(alloc_, tree::few::room_for(static_cast<int>(o.size())));
        const bool small = tree_.small();
        for (bool more = o.tree_.first(from); more; more = o.tree_.next_leaf(from)) {
            using K = std::conditional_t<std::is_const_v<Other>, const Key, Key>;
            auto* keys = const_cast<K*>(o.tree_.keys(from.leaf));
            Mapped* values = values_of(o.tree_, from.leaf);
            for (int i = 0, n = o.tree_.count(from.leaf); i < n; ++i) {
                const auto value = [&]() -> decltype(auto) {
                    if constexpr (is_map) return pass(values[i]);
                    else return none{};
                };
                if (small) {
                    tree_.append_few(pass(keys[i]), value());
                    continue;
                }
                Key key(pass(keys[i]));
                Mapped mapped(value());
                if (!known) tree_.last(to);
                to.pos += !empty();
                tree_.prepare(alloc_, to);
                known = place(to, std::move(key), std::move(mapped));
            }
        }
    }

protected:
    [[no_unique_address]] Compare comp_;
    [[no_unique_address]] Allocator alloc_;
    tree tree_;
    std::size_t version_ = 0; // Counts changes, so that lazy iterators notice them.
};

// The position of a fastset or fastmap iterator. It remembers its key if that is
// small and plain. After a change it looks for the key where it was, then in the
// rest of that leaf, and searches from the root only if it moved further. It then
// means the first element that is not before the key. With other keys no iterator
// may be used after a change.
template<class Core, bool Const>
class lazy_iterator {
    using Key = typename Core::key_type;
    using Mapped = typename Core::mapped_or_none;
    static constexpr bool is_map = !std::is_same_v<Mapped, none>;
    // Whether leaves get sorted only when they are walked. That moves elements without a change of version, so
    // the iterator then goes by its key and takes its position as a guess.
    static constexpr bool unsorted = Core::tree_type::lazy;
    struct key_only { using value_type = Key; };
    struct both { using value_type = std::pair<Key, Mapped>; };
    // Whether ++ is inlined by force. Clang gains from that for all keys, but GCC loses in sets of narrow ones.
#if defined(__GNUC__) && !defined(__clang__)
    static constexpr bool short_step = is_map || (sizeof(Key) >= 4 && !std::is_same_v<Key, float>);
#else
    static constexpr bool short_step = true;
#endif

public:
    static constexpr bool remembers = plain<Key> && sizeof(Key) <= 16 && std::is_default_constructible_v<Key> && std::is_copy_assignable_v<Key>;

    // Keys lie inside the tree and move, so &*it must not compile. Small keys are
    // returned by value and others as const Key&&, which has no address either.
    using value_type = typename std::conditional_t<is_map, both, key_only>::value_type;
    using reference = std::conditional_t<is_map, std::pair<const Key&, std::conditional_t<Const, const Mapped&, Mapped&>>,
                                         std::conditional_t<remembers, Key, const Key&&>>;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::bidirectional_iterator_tag;
#if defined(_LIBCPP_VERSION) && !VIBES_COMMON_PAIRS
    // The std::reverse_iterator of libc++ asks for this tag or the concept, which some maps only meet from C++23.
    using iterator_category = std::conditional_t<is_map, std::bidirectional_iterator_tag, std::input_iterator_tag>;
#else
    using iterator_category = std::input_iterator_tag; // Older algorithms expect real references from the others.
#endif
    struct pointer {
        reference value;
        std::remove_reference_t<reference>* operator->() noexcept { return std::addressof(value); }
    };

    lazy_iterator() = default;
    template<bool C> requires(Const && !C)
    lazy_iterator(const lazy_iterator<Core, C>& o) noexcept : core_(o.core_), version_(o.version_), leaf_(o.leaf_), pos_(o.pos_), key_(o.key_) {}

    [[gnu::always_inline]] reference operator*() const {
        if constexpr (remembers && !is_map) if (version_ == core_->version_) [[likely]] return key_;
        const auto [l, p] = place();
        const Key& key = core_->tree_.keys(l)[p];
        if constexpr (is_map) return reference(key, *core_->value_at(l, p));
        else return static_cast<reference>(key);
    }
    pointer operator->() const { return pointer{**this}; }

    // Inlined by force, with real calls only for the rare steps. If those saw the
    // iterator's address, it would have to live in memory in every loop.
    [[gnu::always_inline]] lazy_iterator& operator++() {
        if constexpr (unsorted) return step_sorting();
        if constexpr (!short_step) return step();
        if (version_ == core_->version_) [[likely]] {
            if (pos_ + 1 < core_->tree_.count(leaf_)) [[likely]] {
#if defined(__GNUC__) || defined(__clang__)
                if (leaf_ == nowhere) __builtin_unreachable(); // Or GCC asks in every step.
#elif defined(_MSC_VER)
                __assume(leaf_ != nowhere);
#endif
                ++pos_;
                if constexpr (remembers) key_ = here();
                return *this;
            }
            if (core_->tree_.small()) return set(nowhere, 0);
            return set(core_->template bound_in_tree<true>(here()));
        }
        const auto [l, p] = look<true>(core_, leaf_, pos_, remembered());
        return set(l, p);
    }
    lazy_iterator& operator--() {
        if constexpr (unsorted) if (leaf_ != nowhere) set(version_ == erased ? core_->template bound<true>(key_) : core_->template bound<false>(key_));
        const auto [l, p] = place();
        if (l != nowhere && p > 0) return set(l, p - 1);
        auto c = Core::past_end();
        if (l != nowhere) c = core_->template bound<false>(core_->tree_.keys(l)[p]);
        core_->tree_.retreat(c);
        return set(c);
    }
    lazy_iterator& step() {
        if (version_ == core_->version_) [[likely]] {
            if (pos_ + 1 < core_->tree_.count(leaf_)) [[likely]] return set(leaf_, pos_ + 1);
            if (core_->tree_.small()) return set(nowhere, 0);
            return set(core_->template bound<true>(here()));
        }
        const auto [l, p] = look<true>(core_, leaf_, pos_, remembered());
        return set(l, p);
    }
    lazy_iterator operator++(int) { auto old = *this; ++*this; return old; }
    lazy_iterator operator--(int) { auto old = *this; --*this; return old; }

    [[gnu::always_inline]] friend bool operator==(const lazy_iterator& a, const lazy_iterator& b) {
        if constexpr (unsorted) return a.same(b);
        const auto [l, p] = a.place();
        const auto [m, q] = b.place();
#if defined(__clang__)
        // The position at the end is always 0. Without a comparison of it, Clang sees that an
        // iterator into a leaf is not the end. GCC makes loops over one element slower from this.
        return l == m && (l == nowhere || p == q);
#else
        return l == m && p == q;
#endif
    }

private:
    template<class, bool> friend class lazy_iterator;
    template<class, class, class, class, class> friend class lazy_core;
    struct spot { index leaf; int pos; };

    lazy_iterator(const Core* core, index l, int p) : core_(core) { set(l, p); }
    template<class Cursor>
    lazy_iterator(const Core* core, const Cursor& c) : core_(core) { set(c.leaf, c.pos); }

    const Key& here() const noexcept { return core_->tree_.keys(leaf_)[pos_]; }
    const Key& remembered() const noexcept {
        if constexpr (remembers) return key_;
        else {
            assert(!"a fastset or fastmap iterator was used after a change, and its key type is not remembered");
            return here();
        }
    }
    // Where the iterator is now. Leaves it unchanged, so reading stays thread-safe.
    [[gnu::always_inline]] spot place() const {
        if (!core_ || leaf_ == nowhere || (version_ == core_->version_ && here_still())) [[likely]] return {leaf_, pos_};
        if constexpr (unsorted) return look_again(core_, leaf_, pos_, key_, version_);
        else return look<false>(core_, leaf_, pos_, remembered());
    }
    // One call for both cases, so that loops stay small. It can't put a leaf in order. If it could, Clang would read the
    // container again at every step of a loop, because it sees too late that this is never called. GCC gains nothing
    // from knowing, and checks the version more often in walks.
#if defined(__clang__)
    [[gnu::pure]]
#endif
    [[gnu::noinline]] static spot look_again(const Core* core, index l, int p, Key k, std::size_t version) noexcept requires unsorted {
        const auto c = version == erased ? core->template bound_unsorted<true>(l, p, k) : core->template bound_unsorted<false>(l, p, k);
        return {c.leaf, c.pos};
    }
    [[gnu::always_inline]] bool here_still() const noexcept {
        if constexpr (unsorted) return core_->tree_.keys(leaf_)[pos_] == key_;
        else return true;
    }
    [[gnu::always_inline]] lazy_iterator& step_sorting() requires unsorted {
        if (version_ == core_->version_ && here_still()) [[likely]] {
            if (core_->tree_.in_order(leaf_)) [[likely]] {
                if (pos_ + 1 < core_->tree_.count(leaf_)) [[likely]] {
                    key_ = core_->tree_.keys(leaf_)[++pos_];
                    return *this;
                }
                if (core_->tree_.small()) return set(nowhere, 0);
            }
        }
        const auto [l, p] = go_on(core_, leaf_, pos_, key_, version_);
        return set(l, p);
    }
    // The next element, in a leaf that is in order from then on.
    [[gnu::noinline]] static spot go_on(const Core* core, index l, int p, Key k, std::size_t version) requires unsorted {
        const spot next = look<true>(core, l, p, k);
        if (version != erased || next.leaf == nowhere) return next;
        return look<true>(core, next.leaf, next.pos, core->tree_.keys(next.leaf)[next.pos]); // That was only the one it meant.
    }
    // Two valid iterators of one container are equal if their keys are.
    [[gnu::always_inline]] bool same(const lazy_iterator& o) const requires unsorted {
        if (must_look() || o.must_look()) [[unlikely]] return same_after_looking(core_, leaf_, pos_, key_, version_, o.core_, o.leaf_, o.pos_, o.key_, o.version_);
        return leaf_ == nowhere || o.leaf_ == nowhere ? leaf_ == o.leaf_ : key_ == o.key_;
    }
    [[gnu::always_inline]] bool must_look() const noexcept { return core_ && leaf_ != nowhere && version_ != core_->version_; }
    // Everything goes in by value, and nothing comes back but the answer. Otherwise GCC keeps the iterators of
    // a loop in memory, and each step takes up to twice as long.
#if defined(__clang__)
    [[gnu::pure]]
#endif
    [[gnu::noinline]] static bool same_after_looking(const Core* a, index l, int p, Key k, std::size_t v,
                                                     const Core* b, index m, int q, Key j, std::size_t w) noexcept requires unsorted {
        const auto refresh = [](const Core* core, index& leaf, int pos, Key& key, std::size_t version) {
            if (leaf == nowhere || version == core->version_) return;
            const spot at = look_again(core, leaf, pos, key, version);
            leaf = at.leaf;
            if (leaf != nowhere) key = core->tree_.keys(leaf)[at.pos];
        };
        refresh(a, l, p, k, v);
        refresh(b, m, q, j, w);
        return l == nowhere || m == nowhere ? l == m : k == j;
    }
    // Not inlined, and the key is passed by value: otherwise every comparison of
    // iterators carries a search, and loops that change nothing get slower.
    template<bool Inclusive>
    static spot look(const Core* core, index l, int p, std::conditional_t<remembers, Key, const Key&> k) {
        if constexpr (Core::layout::leaf_guide == guide::number && !unsorted) return look_at_numbers<Inclusive>(core, l, p, k);
        else return look_with_comp<Inclusive>(core, l, p, k);
    }
    // Pure, as no comparison of the user's is called. GCC does not see that, because
    // to it a masked load may write. Loops would then check the version at each step.
    template<bool Inclusive>
    [[gnu::noinline, gnu::pure]] static spot look_at_numbers(const Core* core, index l, int p, Key k) noexcept {
        const auto c = core->template bound_near<Inclusive>(l, p, k);
        return {c.leaf, c.pos};
    }
    template<bool Inclusive>
    [[gnu::noinline]] static spot look_with_comp(const Core* core, index l, int p, std::conditional_t<remembers, Key, const Key&> k) {
        const auto c = core->template bound_near<Inclusive>(l, p, k);
        return {c.leaf, c.pos};
    }
    lazy_iterator& set(index l, int p) {
        version_ = core_->version_;
        leaf_ = l;
        pos_ = l == nowhere ? 0 : p;
        if constexpr (remembers) if (l != nowhere) key_ = here();
        return *this;
    }
    template<class Cursor>
    lazy_iterator& set(const Cursor& c) { return set(c.leaf, c.pos); }

    // Stands in for a version: the key was erased, and the iterator means the element after it.
    static constexpr std::size_t erased = ~std::size_t{0};

    const Core* core_ = nullptr;
    std::size_t version_ = 0;
    index leaf_ = nowhere; // nowhere is the end, also after a change.
    int pos_ = 0;
    [[no_unique_address]] std::conditional_t<remembers, Key, none> key_{};
};

// The iterator part of the interface, for fastset and fastmap, and lazyset and lazymap.
template<class Key, class Mapped, class Compare, class Allocator, class Layout = inline_layout<Key, Mapped, Compare>>
class lazy_core : public inline_core<Key, Mapped, Compare, Allocator, Layout> {
    using core = inline_core<Key, Mapped, Compare, Allocator, Layout>;
    template<class, bool> friend class lazy_iterator;

protected:
    using typename core::cursor;

public:
    using mapped_or_none = Mapped;
    using tree_type = typename core::tree;
    using const_iterator = lazy_iterator<lazy_core, true>;
    using iterator = std::conditional_t<core::is_map, lazy_iterator<lazy_core, false>, const_iterator>;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;
    using value_type = typename iterator::value_type;
    using reference = typename iterator::reference;
    using const_reference = typename const_iterator::reference;
    using difference_type = std::ptrdiff_t;
    using typename core::size_type;

    using core::core;

    iterator begin() noexcept { return first<iterator>(); }
    const_iterator begin() const noexcept { return first<const_iterator>(); }
    const_iterator cbegin() const noexcept { return begin(); }
    iterator end() noexcept { return iterator(this, nowhere, 0); }
    const_iterator end() const noexcept { return const_iterator(this, nowhere, 0); }
    const_iterator cend() const noexcept { return end(); }
    reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
    const_reverse_iterator crbegin() const noexcept { return rbegin(); }
    reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
    const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
    const_reverse_iterator crend() const noexcept { return rend(); }

    [[gnu::always_inline]] iterator find(const Key& k) { return find_key<iterator>(k); }
    [[gnu::always_inline]] const_iterator find(const Key& k) const { return find_key<const_iterator>(k); }
    size_type count(const Key& k) const { return this->contains(k); }
    [[gnu::always_inline]] iterator lower_bound(const Key& k) { return iterator(this, this->template bound<false>(k)); }
    [[gnu::always_inline]] const_iterator lower_bound(const Key& k) const { return const_iterator(this, this->template bound<false>(k)); }
    [[gnu::always_inline]] iterator upper_bound(const Key& k) { return iterator(this, this->template bound<true>(k)); }
    [[gnu::always_inline]] const_iterator upper_bound(const Key& k) const { return const_iterator(this, this->template bound<true>(k)); }

    template<class Q> requires transparent<Compare>
    iterator find(const Q& q) { return find_like<iterator>(q); }
    template<class Q> requires transparent<Compare>
    const_iterator find(const Q& q) const { return find_like<const_iterator>(q); }
    template<class Q> requires transparent<Compare>
    iterator lower_bound(const Q& q) { return iterator(this, this->template bound<false>(q)); }
    template<class Q> requires transparent<Compare>
    const_iterator lower_bound(const Q& q) const { return const_iterator(this, this->template bound<false>(q)); }
    template<class Q> requires transparent<Compare>
    iterator upper_bound(const Q& q) { return iterator(this, this->template bound<true>(q)); }
    template<class Q> requires transparent<Compare>
    const_iterator upper_bound(const Q& q) const { return const_iterator(this, this->template bound<true>(q)); }

    size_type erase(const Key& k) { return this->remove(k); }
    iterator erase(const_iterator it) { return erase_from(it, 1); }
    iterator erase(iterator it) requires(core::is_map) { return erase_from(it, 1); }
    iterator erase(const_iterator from, const_iterator to) {
        cursor a = core::past_end(), b = core::past_end();
        if constexpr (core::tree::lazy) {
            // Every search may sort a leaf, so a place is only good until the next one.
            const auto [l, p] = from.place();
            if (l != nowhere) a = this->template bound<false>(Key(this->tree_.keys(l)[p]));
            const auto [m, q] = to.place();
            if (m != nowhere) b = this->template bound<false>(Key(this->tree_.keys(m)[q]));
        } else {
            const auto [l, p] = from.place();
            const auto [m, q] = to.place();
            if (l != nowhere) a = this->template bound<false>(this->tree_.keys(l)[p]);
            if (m != nowhere) b = this->template bound<false>(this->tree_.keys(m)[q]);
        }
        size_type n = 0;
        this->tree_.each_leaf(a, b, [&](index, int first, int last) {
            n += static_cast<size_type>(last - first);
            return true;
        });
        return erase_from(from, n);
    }

protected:
    template<class It>
    It at_cursor(const cursor& c) const noexcept { return It(this, c); }

private:
    template<class It>
    It first() const noexcept {
        if constexpr (core::tree::lazy) {
            cursor c;
            this->tree_.first(c); // Sorts the leaf.
            return It(this, c);
        } else return It(this, this->tree_.front(), 0);
    }
    template<class It>
    [[gnu::always_inline]] It find_key(const Key& k) const {
        int p = 0;
        const index l = this->locate(k, p);
        return It(this, l, p);
    }
    template<class It, class Q>
    It find_like(const Q& q) const {
        const cursor c = this->template bound<false>(q);
        return c.leaf != nowhere && !this->comp_(q, this->tree_.key(c)) ? It(this, c) : It(this, nowhere, 0);
    }
    iterator erase_from(const const_iterator& it, size_type n) {
        if constexpr (core::tree::lazy) if (n == 1 && !this->tree_.small()) return erase_here(it);
        const auto [l, p] = it.place();
        cursor c;
        c.leaf = l;
        c.pos = p;
        bool complete = false;
        this->remove_run(c, n, complete);
        return iterator(this, c);
    }
    // Unless the next element is easy to tell, the result only knows the key that it comes after. Most programs that
    // erase an element they have found drop the result, and shouldn't pay for a sorted leaf.
    iterator erase_here(const const_iterator& it) requires core::tree::lazy {
        // After an erased element, a loop probably goes on. So the leaf gets in order here, or each step would search it.
        const auto [l, p] = it.version_ == const_iterator::erased ? const_iterator::template look<true>(this, it.leaf_, it.pos_, it.key_) : it.place();
        const Key k = this->tree_.keys(l)[p];
        iterator next(this, l, p);
        next.version_ = iterator::erased;
        if (this->tree_.can_erase_here(l)) {
            this->destroy(l, p);
            this->tree_.erase_here(l, p);
            ++this->version_;
            if (this->tree_.in_order(l) && p < this->tree_.count(l)) next.set(l, p);
        } else this->remove(k);
        return next;
    }
};

} // namespace vibes::detail::bminus
