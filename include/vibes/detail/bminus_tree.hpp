#pragma once

#include "bminus_nodes.hpp"

#include <cassert>
#include <span>

// The tree itself, for any Layout of leaves. It knows nothing about iterators,
// allocation of elements or std::set. Invariants, which tests/ordered checks:
//
// - Every leaf is at the same depth. A leaf holds 1 to 31 elements and an inner
//   node 2 to 31 children. Below the root both hold at least 15, except that
//   ascending input can leave the last leaf with fewer.
// - Separator i of an inner node is not less than anything under child i and
//   less than everything under child i + 1. The last child has no separator.
// - Unused cells of number and prefix guides hold padding().
// - Layout::tight: separator i equals the last key under child i. Otherwise erasing
//   may leave a separator too high, which is a key that was erased, so the order of
//   the keys must never change.
// - Layout::pinned: tight, every node knows its parent, and the parent of the root
//   is the tree, with bit 0 set.
// - A container with few elements has no tree but a block, see few_layout and
//   row_layout. height_ is then -1. So a tree has a root, except while it is made.
// - Lazy layouts choose their own size of leaf and may leave its keys in any order.
//   Whatever takes a cursor to a place in the order puts that leaf in order first,
//   even in a const function. Only locate() and lookup() leave it alone.
// - If a container allows equal keys, "less than" above becomes "not greater
//   than". seek<false> still ends at the first of them and seek<true> after the
//   last. Only repair() of a tree that is not pinned would find the wrong one.
// - The first leaf stays the same node until the tree is empty. Splits and
//   merges always keep the left node.
//
// Nodes are named by 32-bit index into a growing array. Pinned layouts name them
// by address instead, because their iterators have to work without the container.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized" // Cursors are filled only as far as the tree is high.
#endif
namespace vibes::detail::bminus {

inline void prefetch_line([[maybe_unused]] const void* p) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    __builtin_prefetch(p);
#elif VIBES_BMINUS_AVX512
    _mm_prefetch(static_cast<const char*>(p), _MM_HINT_T0);
#endif
}

// A position, with the way down to it. Level 0 is the parent of the leaf.
template<class Handle>
struct path {
    Handle leaf; // tree::null means past the end.
    int pos;
    Handle node[max_height];
    std::uint8_t slot[max_height];
};

template<class Layout>
class tree {
public:
    using Key = typename Layout::key_type;
    using leaf = typename Layout::leaf;
    using slot = typename Layout::inner_slot;
    using item = typename Layout::inner_item;
    static constexpr bool pinned = Layout::pinned;
    using handle = std::conditional_t<pinned, void*, index>;
    using cursor = path<handle>;
    using link = typename Layout::end_type;
    using few = std::conditional_t<pinned, few_layout<Layout>, row_layout<Layout>>;
    static constexpr handle null = [] { if constexpr (pinned) return nullptr; else return nowhere; }();
    static constexpr guide inner_guide = Layout::inner_guide;
    static constexpr direction dir = Layout::dir;
    static constexpr bool lazy = requires { typename Layout::lazy_leaves; };
    static constexpr int leaf_capacity = [] { if constexpr (lazy) return Layout::leaf_capacity; else return capacity; }();
    static constexpr int leaf_least = [] { if constexpr (lazy) return Layout::leaf_least; else return half; }();
    static constexpr bool padded_inner = inner_guide == guide::number || inner_guide == guide::prefix;

    // For 32-bit keys this is four cache lines, of which a search reads three.
    struct alignas(64) inner {
        guides<slot, padded_inner, dir> keys; // keys.count separators, one fewer than children.
        [[no_unique_address]] cells<item> items;
        handle children[slots];               // The last cell is the parent in pinned layouts.

        void clear() noexcept { keys.clear(); }
        handle free_link() const noexcept { return children[0]; }
        void set_free_link(handle i) noexcept { children[0] = i; }
        void take_all(inner& o) noexcept {
            keys.count = o.keys.count;
            keys.take(0, o.keys, 0, keys.count);
            keys.pad(keys.count);
            items.take(0, o.items, 0, keys.count);
            std::memcpy(children, o.children, sizeof(children));
        }
    };

    tree() = default;
    // Not through the assignment, which would write each member twice.
    tree(tree&& o) noexcept : nodes_(o.nodes_), inners_(o.inners_), rest_(o.rest_), size_(o.size_), root_(o.root_), height_(o.height_), room_(o.room_) { settle(o); }
    tree& operator=(tree&& o) noexcept {
        rest_ = o.rest_;
        room_ = o.room_;
        nodes_ = o.nodes_;
        inners_ = o.inners_;
        root_ = o.root_;
        height_ = o.height_;
        size_ = o.size_;
        settle(o);
        return *this;
    }

    bool empty() const noexcept { return size_ == 0; }
    std::size_t size() const noexcept { return size_; }
    // Whether there is no tree, because the elements are few.
    bool small() const noexcept { return height_ < 0; }
    leaf& at(handle i) noexcept {
        if constexpr (pinned) return *static_cast<leaf*>(i);
        else return static_cast<leaf*>(nodes_)[i];
    }
    const leaf& at(handle i) const noexcept { return const_cast<tree*>(this)->at(i); }
    inner& inner_at(handle i) noexcept {
        if constexpr (pinned) return *static_cast<inner*>(i);
        else return inners_[i];
    }
    const inner& inner_at(handle i) const noexcept { return const_cast<tree*>(this)->inner_at(i); }

    // Leaf 0 of an inline container without a tree is its block, so that cursors
    // and iterators need not know the difference.
    int count(handle l) const noexcept {
        if constexpr (!pinned) if (small()) return static_cast<int>(size_);
        return at(l).keys.count;
    }
    const Key* keys(handle l) const noexcept requires(!pinned) {
        // Without prefixes the keys come first in a leaf and in the block, so
        // walking need not ask which it is. The block is leaf 0.
        if constexpr (!few::with_slots) return reinterpret_cast<const Key*>(reinterpret_cast<std::uintptr_t>(nodes_) + sizeof(leaf) * l);
        else return small() ? few::keys(nodes_, room_) : std::addressof(Layout::key(at(l), 0));
    }
    auto* few_mapped() const noexcept requires(!pinned) { return few::mapped(nodes_, room_); }
    auto* mapped(handle l) const noexcept requires(!pinned) { return small() ? few_mapped() : std::addressof(const_cast<tree*>(this)->at(l).mapped[0]); }
    const Key& key(const cursor& c) const noexcept {
        if constexpr (pinned) return Layout::key(at(c.leaf), c.pos);
        else return keys(c.leaf)[c.pos];
    }

    // --------------------------------------------------------- searching

#if VIBES_BMINUS_AVX512 || VIBES_NARROW
    // Keys for which "equal" needs no rank in the leaf. Not floats, as -0.0 == 0.0.
    static constexpr bool exact = inner_guide == guide::number && Layout::leaf_guide == guide::number
        && std::is_integral_v<Key> && (sizeof(Key) == 4 || (sizeof(Key) == 8 && VIBES_NARROW != 16));
#else
    static constexpr bool exact = false;
#endif
    // Whether a search takes so few instructions that a call would cost more. Containers
    // inline it by force then. Other keys, such as text, need a lot of code for it.
    static constexpr bool quick = Layout::leaf_guide == guide::number;
    // GCC makes a branch of an inlined contains() if the leaf is searched by rank. The CPU
    // guesses it wrong when only some of the keys are there. In a function of its own it doesn't.
#if defined(__GNUC__) && !defined(__clang__)
    static constexpr bool branches = true;
#else
    static constexpr bool branches = false;
#endif

    // lookup() for them. The tree is not empty. Inlined by force too, or GCC calls it once
    // the part for few elements is inlined.
    [[gnu::always_inline]] handle lookup_exact(const Key& k, int& pos) const requires(exact && !lazy) {
        handle n = root_;
        for (int h = height_; h-- > 0;) n = inner_at(n).children[rank_number<false>(inner_at(n).keys, k)];
        const auto& keys = at(n).keys;
        const std::uint32_t mask = matching_keys(keys, k);
        pos = std::countr_zero(mask);
        return mask ? n : null;
    }
    // The same for contains(). It returns the comparison itself, or GCC branches on it.
    [[gnu::always_inline]] bool has_exact(const Key& k) const requires(exact && !lazy) {
        handle n = root_;
        for (int h = height_; h-- > 0;) n = inner_at(n).children[rank_number<false>(inner_at(n).keys, k)];
        const auto& keys = at(n).keys;
#if VIBES_NARROW == 32
        if constexpr (pinned && sizeof(Key) == 8) {
            return narrow::has_qword(keys.at, k, keys.count);
        }
#endif
        return matching_keys(keys, k) != 0;
    }
    // How many of these keys are in the tree. Up to 32 searches go down side by side, so
    // that they wait for the memory at the same time.
    template<class Compare>
    std::size_t count_present(std::span<const Key> keys, const Compare& comp) const {
        if (size_ == 0) return 0;
        std::size_t total = 0;
        if (small()) {
            int p;
            for (const Key& k : keys) total += lookup_few(p, k, comp);
            return total;
        }
        if constexpr (exact) {
            constexpr std::size_t fewest = 16, most = 32;
            handle nodes[most];
            const auto down = [&](const inner& in, int i, bool to_leaf) {
                const handle n = nodes[i] = in.children[rank_number<false>(in.keys, keys[i])];
                const Key* next = to_leaf ? at(n).keys.at : inner_at(n).keys.at;
                const int cells = to_leaf ? leaf_capacity + 1 : slots;
                for (int j = 0; j < cells; j += 64 / static_cast<int>(sizeof(Key))) prefetch_line(next + j);
            };
            while (keys.size() >= fewest && height_ > 0) {
                const int batch = static_cast<int>(std::min(most, keys.size()));
                // All start in the same node, so nothing has to be looked up for the first step.
                const inner& root = inner_at(root_);
                for (int i = 0; i < batch; ++i) down(root, i, height_ == 1);
                for (int h = height_ - 1; h-- > 0;) {
                    for (int i = 0; i < batch; ++i) down(inner_at(nodes[i]), i, h == 0);
                }
                for (int i = 0; i < batch; ++i) {
                    const leaf& l = at(nodes[i]);
                    if constexpr (lazy) total += Layout::find(l, keys[i]) >= 0;
                    else total += matching_keys(l.keys, keys[i]) != 0;
                }
                keys = keys.subspan(static_cast<std::size_t>(batch));
            }
        }
        for (const Key& k : keys) {
            int pos;
            total += lookup(k, comp, pos) != null;
        }
        return total;
    }

    // To the first position not before q, or with Inclusive the first after it.
    // The position can be one past the end of a leaf. The tree is not empty.
    template<bool Inclusive, class Q, class Compare>
    void seek(cursor& c, const Q& q, const Compare& comp) const {
        if constexpr (!pinned) if (small()) {
            c.leaf = 0;
            c.pos = rank_few<Inclusive>(q, comp);
            return;
        }
        const auto code = code_of(q);
        walk_down<Inclusive>(c, q, code, comp);
        c.pos = rank_leaf<Inclusive>(c.leaf, q, code, comp);
    }
    // From where seek<false> ended to where seek<true> would.
    template<class Q, class Compare>
    void seek_after(cursor& c, const Q& q, const Compare& comp) const {
        c.pos = rank_leaf<true>(c.leaf, q, code_of(q), comp);
        if (c.pos == at(c.leaf).keys.count) seek<true>(c, q, comp); // Equal keys may go on in the next leaf.
    }
    // seek() for a key that was at c before the tree changed. Looks only at the
    // old place and the rest of its leaf, and returns false if they cannot tell.
    // c may be left over from any earlier state of the tree, or of another one.
    template<bool Inclusive, class Compare>
    bool seek_nearby(cursor& c, const Key& k, const Compare& comp) const requires(!pinned) {
        if (height_ <= 0 || !rest().leaves.holds(c.leaf)) return false; // With one leaf, seek() is as short.
        const leaf& l = at(c.leaf);
        const auto same = [&](int p) { return holds(c.leaf, p, k, code_of(k), comp); };
        if (same(c.pos) && !comp(Layout::key(l, c.pos), k)) c.pos += Inclusive;
        else {
            c.pos = rank_leaf<Inclusive>(c.leaf, k, code_of(k), comp);
            // Before all of this leaf, k may belong to the one before it.
            if (c.pos == 0 && (Inclusive || !same(0))) return false;
        }
        return c.pos < l.keys.count; // Otherwise the answer is in another leaf.
    }
    // To k, or to where insert() wants it. The path is complete unless the tree is empty.
    // A full lazy leaf stays as it is, since k may refer into it. prepare() then finds the place.
    template<class Compare>
    bool locate(cursor& c, const Key& k, const Compare& comp) const {
        if constexpr (!few::fits) if (root_ == null) {
            c.leaf = null;
            c.pos = 0;
            return false;
        }
        const auto code = code_of(k);
        walk_down<false>(c, k, code, comp);
        if constexpr (lazy) {
            const leaf& l = at(c.leaf);
            c.pos = Layout::find(l, k);
            if (c.pos >= 0) return true;
            c.pos = l.keys.count;
            return false;
        } else return find_in_leaf<true>(c.leaf, k, code, comp, c.pos);
    }
    // The same without keeping the path. Returns the leaf, or null on a miss.
    // Inlined by force: with the part for few elements it is too long for GCC's
    // taste, and a call costs about 1 ns.
    template<class Compare>
    [[gnu::always_inline]] handle lookup(const Key& k, const Compare& comp, int& pos) const {
        if constexpr (!pinned) if (small()) [[unlikely]] {
            if constexpr (!exact) return lookup_few(pos, k, comp) ? handle{0} : null;
            else {
                // Copies, because this may be a real call. If that saw the address of k,
                // the caller would have to read k again. See inline_core::locate().
                const Key copy = k;
                int p = 0;
                const bool there = lookup_few(p, copy, comp);
                pos = p;
                return there ? handle{0} : null;
            }
        }
        if constexpr (!few::fits) if (root_ == null) return null;
        if constexpr (exact && !lazy) return lookup_exact(k, pos);
        const auto code = code_of(k);
        handle n = root_;
        for (int h = height_; h-- > 0;) {
            const inner& in = inner_at(n);
            n = in.children[rank<inner_guide, false, true>(in.keys, k, code, comp, [&](int s) -> const Key& { return separator(in, s); })];
        }
        if constexpr (lazy) return (pos = Layout::find(at(n), k)) >= 0 ? n : null;
        else return find_in_leaf<false>(n, k, code, comp, pos) ? n : null;
    }

    // ------------------------------------------- changes in several steps

    // How far the search for one key has come. Other changes can happen before it goes
    // on, so it is only a guess, and settles() says if it was right.
    struct hint {
        index node = nowhere;
        int height = -1; // 0 is a leaf, 1 the parent of leaves. Below 0 there is no guess.
    };
    // Go down to the parent of the leaf and ask the memory for it.
    template<class Compare>
    hint approach(const Key& k, const Compare& comp) const noexcept requires(lazy) {
        if (root_ == null) return {};
        hint t{root_, height_};
        for (; t.height > 1; --t.height) t.node = child_for(t.node, k, comp);
        fetch(t);
        return t;
    }
    // Go on to the leaf and ask for that.
    template<class Compare>
    void advance(hint& t, const Key& k, const Compare& comp) const noexcept requires(lazy) {
        if (t.height != 1) return;
        t.node = child_for(t.node, k, comp);
        t.height = rest().leaves.holds(t.node) ? 0 : -1;
        fetch(t);
    }
    // Whether the guess holds, which the leaf itself can tell: it has k, or keys on both
    // sides of it. pos is where k is, or -1. A leaf that was given back has no keys.
    bool settles(const hint& t, const Key& k, int& pos) const noexcept requires(lazy) {
        if (t.height != 0) return false;
        const leaf& l = at(t.node);
        pos = Layout::find(l, k);
        if (pos >= 0) return true;
        const int before = Layout::template rank<false>(l, k);
        return before > 0 && before < l.keys.count;
    }
    // Add or remove in one leaf, for which the caller has checked that no other changes.
    template<class Fill>
    void insert_here(handle i, Fill fill) noexcept requires(lazy) {
        leaf& l = at(i);
        fill(l, l.keys.count);
        ++l.keys.count;
        ++size_;
    }
    bool can_erase_here(handle i) const noexcept requires(lazy) { return at(i).keys.count > leaf_least; }
    void erase_here(handle i, int p) noexcept requires(lazy) {
        leaf& l = at(i);
        Layout::close(l, p, 1);
        --l.keys.count;
        --size_;
    }

    // ------------------------------------------------- moving a cursor

    bool first(cursor& c) const noexcept {
        c.leaf = null;
        c.pos = 0;
        if (size_ == 0) return false;
        if constexpr (!pinned) if (small()) return c.leaf = 0, true;
        down<false>(c, height_, root_);
        return true;
    }
    bool last(cursor& c) const noexcept {
        c.leaf = null;
        c.pos = 0;
        if (size_ == 0) return false;
        if constexpr (!pinned) if (small()) {
            c.leaf = 0;
            c.pos = static_cast<int>(size_) - 1;
            return true;
        }
        down<true>(c, height_, root_);
        c.pos = at(c.leaf).keys.count - 1;
        return true;
    }
    // To the first element of the next leaf, or past the end.
    bool next_leaf(cursor& c) const noexcept {
        int h = 0;
        while (h < height_ && c.slot[h] == inner_at(c.node[h]).keys.count) ++h;
        c.pos = 0;
        if (h >= height_ || h == max_height) { // The second is for the compiler's benefit.
            c.leaf = null;
            return false;
        }
        ++c.slot[h];
        down<false>(c, h, inner_at(c.node[h]).children[c.slot[h]]);
        return true;
    }
    // Back by one element. The cursor is not at the first one.
    void retreat(cursor& c) const noexcept {
        if (c.leaf == null) {
            last(c);
            return;
        }
        if (c.pos > 0) {
            --c.pos;
            return;
        }
        int h = 0;
        while (c.slot[h] == 0) ++h;
        --c.slot[h];
        down<true>(c, h, inner_at(c.node[h]).children[c.slot[h]]);
        c.pos = at(c.leaf).keys.count - 1;
    }
    // Turn a position one past the end of a leaf into a real one.
    void settle(cursor& c) const noexcept {
        if (c.leaf != null && c.pos == count(c.leaf)) next_leaf(c);
    }
    bool in_last_leaf(const cursor& c) const noexcept {
        for (int h = 0; h < height_; ++h) if (c.slot[h] != inner_at(c.node[h]).keys.count) return false;
        return true;
    }
    // Rebuild the path from the leaf upwards. Needs parents, not comparisons.
    void climb(cursor& c) const noexcept requires(pinned) {
        if (c.leaf == null) return;
        handle child = c.leaf, parent = above(at(child));
        for (int h = 0; h < height_; ++h) {
            const inner& in = inner_at(parent);
            c.node[h] = parent;
            c.slot[h] = static_cast<std::uint8_t>(find_cell(in.children, in.keys.count + 1, child));
            child = parent;
            parent = in.children[slots - 1];
        }
    }
    // Rebuild the path after insert() or erase() reported that it changed.
    template<class Compare>
    void repair(cursor& c, const Compare& comp) const {
        if constexpr (pinned) climb(c);
        else if (c.leaf != null && height_ > 0) {
            const leaf& l = at(c.leaf);
            const bool past = c.pos == l.keys.count;
            seek<false>(c, Layout::key(l, past ? c.pos - 1 : c.pos), comp);
            c.pos += past;
        }
    }

    // The leaf after or before l, or null, without knowing the tree. top is the
    // parent of the root if there is no such leaf.
    template<bool Next>
    static leaf* beside(leaf* l, void*& top) noexcept requires(pinned) {
        void* child = l;
        void* up = above(*l);
        for (int h = 0;; ++h) {
            if (tagged(up)) {
                top = up;
                return nullptr;
            }
            inner& in = *static_cast<inner*>(up);
            const int i = find_cell(in.children, in.keys.count + 1, child);
            if (Next ? i < in.keys.count : i > 0) {
                child = in.children[Next ? i + 1 : i - 1];
                while (h-- > 0) {
                    inner& below = *static_cast<inner*>(child);
                    child = below.children[Next ? 0 : below.keys.count];
                }
                return static_cast<leaf*>(child);
            }
            child = up;
            up = in.children[slots - 1];
        }
    }
    // The parent of a leaf, which marks it when it is an inner node. See pinned_layout.
    static void* above(const leaf& l) noexcept requires(pinned) {
        const auto p = reinterpret_cast<std::uintptr_t>(l.parent());
        return reinterpret_cast<void*>(p & ~std::uintptr_t{2});
    }
    static bool tagged(void* p) noexcept { return reinterpret_cast<std::uintptr_t>(p) & 1; }
    static const tree* untag(void* p) noexcept { return reinterpret_cast<const tree*>(reinterpret_cast<std::uintptr_t>(p) - 1); }
    void* tag() const noexcept { return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(this) + 1); }
    // The first leaf.
    handle front() const noexcept {
        if constexpr (!pinned) if (small()) return size_ ? 0 : null;
        return rest().front;
    }

    // Call f(leaf, begin, end) for each leaf in [from, to). Both are settled.
    template<class F>
    void each_leaf(cursor from, const cursor& to, F f) const {
        while (from.leaf != to.leaf) {
            if (!f(from.leaf, from.pos, count(from.leaf))) return;
            next_leaf(from);
        }
        if (from.leaf != null) f(from.leaf, from.pos, to.pos);
    }

    // --------------------------------------------------------- inserting

    bool full(handle l) const noexcept { return at(l).keys.count == leaf_capacity; }

    // Reserve all memory that insert(c) could need. Only this can throw.
    template<class Allocator>
    void prepare(const Allocator& alloc, const cursor& c) {
        if constexpr (!pinned) if (root_ == null) return reserve_leaf(alloc); // Small fast containers fill faster this way.
        if (root_ != null && !full(c.leaf)) [[likely]] return moves_soon(alloc);
        prepare_split(alloc, c);
    }
    // Also for the first leaf of a pinned tree. Clang inlined that into every insertion, small forms included.
    template<class Allocator>
    VIBES_OUT_OF_LINE void prepare_split(const Allocator& alloc, const cursor& c) {
        reserve_leaf(alloc);
        if (root_ == null) return;
        int h = 0;
        while (h < height_ && inner_at(c.node[h]).keys.count == capacity - 1) ++h;
        const int inners = h + (h == height_);
        if (!inners) return;
        rest().inners.reserve(alloc, static_cast<index>(inners));
        if constexpr (!pinned) inners_ = rest().inners.data();
    }
    // The same for the key k, which locate() didn't find. A full lazy leaf is put in order
    // to be split, so neither k nor its value may refer into the tree any more.
    template<class Allocator, class Compare>
    void prepare(const Allocator& alloc, cursor& c, const Key& k, const Compare& comp) {
        prepare(alloc, c);
        if constexpr (lazy) if (c.leaf != null && full(c.leaf)) [[unlikely]] c.pos = rank_leaf<false>(c.leaf, k, code_of(k), comp);
    }

    // For the checked build: elements may move at any change.
    template<class Allocator>
    void moves_soon(const Allocator& alloc) {
        if constexpr (always_move && !pinned) {
            if (!small()) reserve_leaf(alloc, 0);
            else if (nodes_) grow_few(alloc, room_);
        }
    }

    // Lists an element of a pinned container. A named type, so that all callers share the
    // code for splitting a leaf.
    struct hang {
        link* e;
        void operator()(leaf& l, int p, handle h) const noexcept { Layout::put(l, p, h, e); }
    };
    // Add an element at c. fill(leaf, pos, handle) writes it into a free place.
    // Returns whether the path in c still holds. Leaf and position always do.
    template<class Fill>
    bool insert(cursor& c, Fill fill) noexcept {
        ++size_;
        if (root_ == null) {
            rest().front = c.leaf = rest().leaves.take();
            set_root(c.leaf, 0);
            c.pos = 0;
            fill(at(root_), 0, root_);
            at(root_).keys.count = 1;
            return true;
        }
        if (!full(c.leaf)) [[likely]] {
            add_here(c, c.leaf, c.pos, fill);
            return true;
        }
        split(c, fill);
        return false;
    }

private:
    template<class Fill>
    void add_here(cursor& c, handle i, int p, Fill& fill) noexcept {
        leaf& l = at(i);
        Layout::open(l, p);
        fill(l, p, i);
        ++l.keys.count;
        c.leaf = i;
        c.pos = p;
    }
    template<class Fill>
    VIBES_OUT_OF_LINE void split(cursor& c, Fill& fill) noexcept {
        // Halve the leaf, except that ascending input leaves full leaves behind.
        const handle left = c.leaf, right = rest().leaves.take();
        const bool ascending = c.pos == leaf_capacity && in_last_leaf(c);
        constexpr int middle = (leaf_capacity + 1) / 2;
        const bool goes_left = c.pos < middle;
        const int keep = ascending ? leaf_capacity : goes_left ? middle - 1 : middle;
        shift(right, 0, left, keep, leaf_capacity - keep);
        if (goes_left) add_here(c, left, c.pos, fill);
        else add_here(c, right, c.pos - keep, fill);
        // What pointed at the old leaf as the last one below it now means the right half.
        if constexpr (Layout::items_are_leaves) set_separator(c, 0, c.slot[0], right);
        add_child(c, 0, last_slot(left), last_item(left), right);
    }

public:

    // ----------------------------------------------------------- erasing

    // Whether erasing n elements at c changes nothing but its leaf, so that c
    // does not need a path.
    bool stays_local(const cursor& c, int n) const noexcept {
        if (small()) return true;
        const int count = at(c.leaf).keys.count;
        return height_ == 0 || (count - n >= leaf_least && !(Layout::tight && c.pos + n == count));
    }
    // Close the gap that n destroyed elements left at c, which then refers to
    // the element after them. Returns whether the path in c still holds.
    bool erase(cursor& c, int n) noexcept {
        size_ -= static_cast<std::size_t>(n);
        leaf& l = at(c.leaf);
        const int count = l.keys.count - n;
        Layout::close(l, c.pos, n);
        l.keys.count = static_cast<std::uint8_t>(count);
        l.keys.pad(count, n);
        if constexpr (pinned) l.wipe(count, count + n);
        if (height_ == 0) {
            if (count == 0) {
                rest().leaves.give(root_);
                root_ = rest().front = c.leaf = null;
            }
            return true;
        }
        if (count >= leaf_least) [[likely]] {
            if constexpr (Layout::tight) if (c.pos == count) set_separator(c, 0, c.slot[0], c.leaf);
            return true;
        }
        balance_leaf(c);
        return false;
    }

    // ------------------------------------------------------- whole trees

    // Become a copy. This container is new and its elements are plain data. If this
    // throws, release() has to follow.
    template<class Allocator>
    void copy(const Allocator& alloc, const tree& o) requires(!pinned) {
        if (o.size_ == 0) return;
        if (o.small()) {
            const int n = static_cast<int>(o.size_);
            if constexpr (constexpr int room = few::room_for(1); few::fits) if (n <= room) {
                nodes_ = few::allocate(alloc, room);
                room_ = room;
                return copy_places<room>(o);
            }
            grow_few(alloc, few::room_for(n));
            return copy_places(o, n);
        }
        plant(alloc);
        rest().leaves.copy(alloc, o.rest().leaves);
        rest().inners.copy(alloc, o.rest().inners);
        copy_root(o);
    }
    bool can_refill_tree(const tree& o) const noexcept requires(!pinned) {
        // Erasing most of a tree can leave large arrays behind.
        return size_ && size_ == o.size_ && (small() ? !o.small() : !rest().leaves.sparse());
    }
    // A row or a leaf can have the same number of elements as a tree.
    // Keep the destination's leaf boundaries and renew its separators.
    void refill_tree(const tree& o) requires(!pinned && !lazy) {
        if constexpr (Layout::all_plain && std::is_trivially_copyable_v<Key> && std::is_trivially_copyable_v<typename Layout::mapped_type>) {
            if (!small() && !o.small() && rest().leaves.fits(o.rest().leaves) && rest().inners.fits(o.rest().inners)) {
                rest().leaves.refill(o.rest().leaves);
                rest().inners.refill(o.rest().inners);
                return copy_root(o);
            }
        }
        cursor from, to;
        o.first(from);
        first(to);
        do {
            const int end = count(to.leaf);
            auto* const dst = const_cast<Key*>(keys(to.leaf));
            std::destroy_n(dst, end);
            if constexpr (few::with_mapped) std::destroy_n(mapped(to.leaf), end);
            // On failure clear() must see just the completed copies in this leaf.
            const auto mark = [&](int n) {
                if (small()) size_ = static_cast<std::size_t>(n);
                else at(to.leaf).keys.count = static_cast<std::uint8_t>(n);
            };
            mark(0);
            do {
                const int last = o.count(from.leaf);
                const int n = std::min(last - from.pos, end - to.pos);
                if constexpr (few::with_slots) {
                    const auto* in = o.small() ? few::slots_of(o.nodes_) : o.at(from.leaf).keys.at;
                    auto* out = small() ? few::slots_of(nodes_) : at(to.leaf).keys.at;
                    std::uninitialized_copy_n(in + from.pos, n, out + to.pos);
                }
                std::uninitialized_copy_n(o.keys(from.leaf) + from.pos, n, dst + to.pos);
                if constexpr (few::with_mapped) {
                    const auto* values = o.mapped(from.leaf);
                    VIBES_TRY {
                        std::uninitialized_copy_n(values + from.pos, n, mapped(to.leaf) + to.pos);
                    } VIBES_CATCH(...) {
                        std::destroy_n(dst + to.pos, n);
                        VIBES_THROW_AGAIN;
                    }
                }
                to.pos += n;
                mark(to.pos);
                from.pos += n;
                if (from.pos == last) o.next_leaf(from);
            } while (to.pos != end);
            if (height_ > 0) set_separator(to, 0, to.slot[0], to.leaf);
        } while (next_leaf(to));
    }
    // The same into the memory that is there, if can_refill().
    void refill(const tree& o) noexcept requires(!pinned) {
        const int n = static_cast<int>(o.size_);
        if constexpr (constexpr int room = few::room_for(1); few::fits) if (n <= room) return copy_places<room>(o);
        copy_places(o, n);
    }
    // Copy all places of the smallest block. A length that the compiler knows needs no call.
    template<int Places>
    void copy_places(const tree& o) noexcept requires(!pinned) {
        std::memcpy(static_cast<void*>(few::keys(nodes_, room_)), few::keys(o.nodes_, o.room_), sizeof(Key) * Places);
        if constexpr (few::with_slots) std::memcpy(static_cast<void*>(few::slots_of(nodes_)), few::slots_of(o.nodes_), sizeof(typename few::slot) * Places);
        if constexpr (few::with_mapped) std::memcpy(static_cast<void*>(few::mapped(nodes_, room_)), few::mapped(o.nodes_, o.room_), sizeof(typename few::Mapped) * Places);
        size_ = o.size_;
    }
    void copy_places(const tree& o, int n) noexcept requires(!pinned) {
#if defined(__GNUC__) && !defined(__clang__)
        // If GCC sees that n is small, it copies with rep movs unless it tunes for one CPU. That takes about 20 cycles to start.
        asm("" : "+r"(n));
#endif
        std::uninitialized_copy_n(few::keys(o.nodes_, o.room_), n, few::keys(nodes_, room_));
        if constexpr (few::with_slots) std::uninitialized_copy_n(few::slots_of(o.nodes_), n, few::slots_of(nodes_));
        if constexpr (few::with_mapped) std::uninitialized_copy_n(few::mapped(o.nodes_, o.room_), n, few::mapped(nodes_, room_));
        size_ = o.size_;
    }
    // Return all memory. The elements are already destroyed.
    template<class Allocator>
    void release(const Allocator& alloc) noexcept {
        if constexpr (pinned) {
            if (small()) {
                void* const blocks = root_;
                if (!blocks) return; // Without memory it has nothing to forget either.
                if (!few::alone(blocks)) [[likely]] {
                    const int room = room_;
                    forget(); // First, as another allocator may use the container again.
                    return release_blocks(alloc, blocks, room);
                }
            }
        }
        release_memory(alloc);
    }
    template<class Allocator>
    VIBES_OUT_OF_LINE void release_memory(const Allocator& alloc) noexcept {
        if constexpr (pinned) {
            if (alone()) [[unlikely]] return code_for(alloc)->release(*this, alloc, nullptr);
            void* blocks = root_;
            int room = room_;
            remainder* r = small() ? nullptr : &rest();
            forget();
            if (r) {
                blocks = r->more.blocks;
                room = r->more.room;
                release_rest(alloc, *r);
            }
            if (blocks) release_blocks(alloc, blocks, room);
        } else {
            if (small()) few::deallocate(alloc, nodes_, room_);
            else release_rest(alloc, rest());
            forget();
        }
    }

    // A pinned container has to notice when it is changed while it makes or destroys an
    // element, or allocates, because the user's code can do that. It is restless meanwhile,
    // and keeps all memory, since an element may be in it that isn't listed.
    bool restless() const noexcept { return state_ != 0; }
    bool changed() const noexcept { return state_ & 2; }
    void note_change() noexcept { state_ = static_cast<std::uint16_t>((state_ & 1) * 3); }
    std::uint16_t swap_state(std::uint16_t s) noexcept { return std::exchange(state_, s); }
    // Searches expect a leaf when there is a tree, even without elements. Usually an empty
    // container has none, but a restless one can't go back to that.
    void keep_root() noexcept requires(pinned) {
        if constexpr (few::fits) if (root_ == null) {
            set_root(rest().front = rest().leaves.take(), 0);
        }
    }
    // Empties a restless container, which keeps its memory. Returns its elements from the last
    // to the first, each with the next one as its home.
    link* unlist_all() noexcept requires(pinned) {
        link* all = nullptr;
        if (size_ == 0) return all;
        if (small()) {
            for (std::size_t i = 0; i < size_; ++i) all = chain(std::exchange(list()[i], no_element()), all);
            list()[size_] = no_element();
            size_ = 0;
            seal();
        } else {
            take_apart(root_, height_, all);
            size_ = 0;
            height_ = 0;
            root_ = rest().front = null;
            keep_root();
        }
        return all;
    }
    handle root() const noexcept { return root_; }

private:
    void copy_root(const tree& o) noexcept requires(!pinned) {
        nodes_ = rest().leaves.data();
        inners_ = rest().inners.data();
        root_ = o.root_;
        rest().front = o.rest().front;
        height_ = o.height_;
        size_ = o.size_;
    }
    void give_inners(handle n, int h) noexcept requires(pinned) {
        if (h > 1) for (int i = 0; i <= inner_at(n).keys.count; ++i) give_inners(inner_at(n).children[i], h - 1);
        rest().inners.give(n);
    }
    static std::size_t inners_above(std::size_t leaves) noexcept {
        std::size_t all = 0;
        for (std::size_t n = leaves; n > 1; all += n) n = (n + capacity - 1) / capacity;
        return all;
    }
    // Builds the inner nodes above leaves that name the next one in place of their parent.
    template<class Allocator>
    void raise(const Allocator& alloc, handle child, std::size_t count) requires(pinned) {
        rest().inners.reserve(alloc, inners_above(count));
        int h = 0;
        for (; count > 1; ++h) {
            const std::size_t parents = (count + capacity - 1) / capacity;
            handle first = null, before = null;
            for (std::size_t i = 0; i < parents; ++i) {
                const handle made = rest().inners.take();
                inner& in = inner_at(made);
                const int last = static_cast<int>(count / parents + (i < count % parents)) - 1;
                for (int k = 0; k <= last; ++k) {
                    const handle next = h ? inner_at(child).children[slots - 1] : at(child).items[capacity];
                    in.children[k] = child;
                    set_parent(h, child, made);
                    if (k < last) {
                        for (int d = h; d-- > 0;) child = inner_at(child).children[inner_at(child).keys.count];
                        in.keys.make(k, last_slot(child));
                        in.items.make(k, last_item(child));
                    }
                    child = next;
                }
                in.keys.count = static_cast<std::uint8_t>(last);
                in.children[slots - 1] = null;
                (i ? inner_at(before).children[slots - 1] : first) = made;
                before = made;
            }
            child = first;
            count = parents;
        }
        height_ = static_cast<std::int8_t>(h);
        set_root(child, h);
    }
    struct remainder;
    // The small blocks, the newest first.
    template<class Allocator>
    static void release_blocks(const Allocator& alloc, void* blocks, int room) noexcept {
        do {
            const int before = few::room_before(blocks);
            void* next = few::block_before(blocks);
            few::block(blocks, room, room - before).deallocate(alloc);
            blocks = next;
            room = before;
        } while (blocks);
    }
    static link* chain(link* e, link* next) noexcept requires(pinned) {
        e->home = next;
        return e;
    }
    VIBES_RARE void take_apart(handle n, int h, link*& all) noexcept requires(pinned) {
        if (h) {
            inner& in = inner_at(n);
            for (int i = 0; i <= in.keys.count; ++i) take_apart(in.children[i], h - 1, all);
            return rest().inners.give(n);
        }
        leaf& l = at(n);
        const int count = l.keys.count;
        for (int i = 0; i < count; ++i) all = chain(l.items[i], all);
        l.wipe(0, count);
        rest().leaves.give(n);
    }
    template<class Allocator>
    VIBES_OUT_OF_LINE static void release_rest(const Allocator& alloc, remainder& r) noexcept {
        r.leaves.release(alloc);
        r.inners.release(alloc);
        if constexpr (pinned) r.more.elements.release(alloc);
        remainder_block(&r).deallocate(alloc);
    }
    // While one exists, memory is allocated. Says whether the allocator changed the container.
    template<class Allocator>
    class allocating {
        tree& tree_;
        const std::uint16_t before_;

    public:
        explicit allocating(tree& t) noexcept : tree_(t), before_(t.swap_state(1)) {}
        allocating(const allocating&) = delete;
        bool disturbed() const noexcept { return tree_.changed(); }
        bool was_restless() const noexcept { return before_; }
        ~allocating() { tree_.state_ = static_cast<std::uint16_t>(before_ ? before_ | tree_.state_ : 0); }
    };
    template<class T>
    struct allocating<std::allocator<T>> {
        const tree& tree_;
        explicit allocating(const tree& t) noexcept : tree_(t) {}
        static constexpr bool disturbed() noexcept { return false; }
        bool was_restless() const noexcept { return tree_.restless(); }
    };

public:

    // ------------------------------------------------- without a tree

    // Few elements need no tree, only a block that is searched like a leaf.
    // Inline containers have the elements in it. When it is full they move to a
    // larger one. In a pinned container the block has the first few elements and a
    // list of all in order. A block with a longer list and more places can follow.
    // The old one stays, because elements never move, and iterators may still look
    // at its list.

    int room() const noexcept { return room_; }
    const slot* few_keys() const noexcept requires(pinned) { return few::keys(root_, room_); }
    static link* no_element() noexcept requires(pinned) { return Layout::no_element(); }
    link** list() const noexcept requires(pinned) { return few::list(root_); }

    template<bool Inclusive, class Q, class Compare>
    [[gnu::always_inline]] int rank_few(const Q& q, const Compare& comp) const {
        constexpr guide g = Layout::leaf_guide;
        const int n = static_cast<int>(size_);
        const auto* keys = few_slots();
        const auto stored = [&](int i) -> const Key& { return few_key(i); };
        if constexpr (coded<Q> && g == guide::number) return rank_some<Inclusive, dir, few::limit>(keys, n, q);
        else if constexpr (coded<Q> && g == guide::prefix) {
            const auto code = code_of(q);
            const int lo = rank_some<false, dir, few::limit>(keys, n, code);
            if (lo == n || keys[lo] != code) return lo;
            const int hi = rank_some<true, dir, few::limit>(keys, n, code);
            // Mostly they are all the same key, and then the one at this end is.
            if (same_text(std::string_view(stored(Inclusive ? hi - 1 : lo)), std::string_view(q))) [[likely]] return Inclusive ? hi : lo;
            return rank_compare_few<Inclusive>(lo, hi, q, comp, stored);
        }
        else if constexpr (g == guide::number || g == guide::copy) return rank_compare_few<Inclusive>(0, n, q, comp, [&](int i) -> const Key& { return keys[i]; });
        else return rank_compare_few<Inclusive, g == guide::follow && is_text<Key>>(0, n, q, comp, stored);
    }
    // Whether k is there. Otherwise p is where it belongs, for an insertion.
    template<class Compare>
    bool find_few(int& p, const Key& k, const Compare& comp) const { return find_few_here(p, k, comp); }
    template<class Compare>
    [[gnu::always_inline]] bool find_few_here(int& p, const Key& k, const Compare& comp) const {
        const int n = static_cast<int>(size_);
        p = 0;
        if (n == 0) return false;
        if constexpr (Layout::leaf_guide == guide::number) {
            // One key needs no search. This is a branch, so the CPU need not wait for the answer.
            if (n == 1) {
                const auto only = few_slots()[0];
                if (only == k) return true;
                p = dir == direction::up ? only < k : only > k;
                return false;
            }
            p = rank_fresh<false, dir, few::limit>(few_slots(), n, k);
            return p < n && few_slots()[p] == k;
        } else if constexpr (Layout::leaf_guide == guide::prefix) {
            const auto code = code_of(k);
            const auto* codes = few_slots();
#if !defined(__clang__)
            // Programs often add a text again that is the only one so far. Without a search, the
            // CPU need not wait for the answer before it reads the element. Clang puts this in
            // the way of the other sizes, and gains little from it.
            if (n == 1) {
                const auto only = codes[0];
                if (only != code) {
                    p = dir == direction::up ? only < code : only > code;
                    return false;
                }
                if (same_text(std::string_view(few_key(0)), std::string_view(k))) return true;
                p = comp(few_key(0), k);
                return false;
            }
#endif
            p = rank_fresh<false, dir, few::limit>(codes, n, code);
            return find_text<true>(codes, n, p, k, code, comp, [this](int i) -> const Key& { return few_key(i); });
        } else p = rank_few<false>(k, comp);
        return p < n && !comp(k, few_key(p));
    }
    // Whether k is the only key, for a program that changes an element again and again. This
    // answers false whenever it isn't cheap to tell. There is no tree.
    [[gnu::always_inline]] bool few_are_only(const Key& k) const noexcept {
        if constexpr (Layout::leaf_guide == guide::number) return size_ == 1 && few_slots()[0] == k;
        else return false;
    }
    // Whether k is there. p is its place, if so.
    template<class Compare>
    [[gnu::always_inline]] bool lookup_few(int& p, const Key& k, const Compare& comp) const {
        const int n = static_cast<int>(size_);
        if (n == 0) return false;
        if constexpr (Layout::leaf_guide == guide::number) p = find_some<few::limit>(few_slots(), n, k);
        else if constexpr (Layout::leaf_guide == guide::prefix) {
            const auto code = code_of(k);
            const auto* codes = few_slots();
            p = find_some<few::limit>(codes, n, code); // The first of those with the same prefix.
            return find_text<false>(codes, n, p, k, code, comp, [this](int i) -> const Key& { return few_key(i); });
        } else return find_few_here(p, k, comp); // Clang doesn't inline find_few, which costs over 1 ns.
        return p < n;
    }

    // Make room for one more. Returns whether there is a tree now, in which place()
    // gives the old positions. Changes nothing if it throws.
    template<class Allocator>
#if defined(__GNUC__)
    [[gnu::always_inline]] // Else it inlines this one's caller instead, and insertions get too large to inline.
#endif
    bool prepare_few(const Allocator& alloc) {
        // Another allocator may use the container meanwhile, so that nothing or more was done.
        constexpr bool again = pinned && !std_allocator<Allocator>;
        do {
            // In a pinned container an element that isn't listed yet can have a place.
            if (pinned ? rest_ != nullptr : size_ < room_) [[likely]] return moves_soon(alloc), false;
            if (few::fits && room_ == 0) {
                if constexpr (pinned) if (const auto* code = starts_alone(alloc)) [[unlikely]] return code->prepare(*this, alloc);
                start_few(alloc);
                if constexpr (!again) return false;
                continue;
            }
            // Here and not in becomes_alone(), so that it is one test.
            if constexpr (pinned) if (few::fits ? few::alone(root_) : becomes_alone(alloc) != nullptr) [[unlikely]] return becomes_alone(alloc)->prepare(*this, alloc);
            if (few::fits && room_ < few::limit) {
                grow_few(alloc, few::room_after(room_));
                if constexpr (!again) return false;
            } else {
                plant(alloc);
                if constexpr (!again) return true;
            }
        } while (small());
        return true;
    }
    // Whether there is no memory yet, and the first element will get a place in a block.
    template<class Allocator>
    bool blank(const Allocator& alloc) const noexcept requires(pinned) { return rest_ == nullptr && room_ == 0 && small() && !starts_alone(alloc); }
    // The first block. Its size is known when compiling, which makes this short.
    template<class Allocator>
    void start_few(const Allocator& alloc) {
        if constexpr (pinned) {
            const allocating<Allocator> now(*this);
            void* b = few::allocate(alloc, few::first_room, few::first_room);
            if (now.disturbed()) return few::block(b, few::first_room, few::first_room).deallocate(alloc);
            few::fill(b, few::first_room, nullptr, 0, rest_);
            root_ = b;
            room_ = few::first_room;
            seal();
            if constexpr (!std_allocator<Allocator>) note_change(); // Even if the caller fails after that.
        } else {
            nodes_ = few::allocate(alloc, few::first_room);
            room_ = few::first_room;
        }
    }
    template<class Allocator>
    void grow_few(const Allocator& alloc, int room) requires(!pinned) {
        void* b = few::allocate(alloc, room);
        const int n = static_cast<int>(size_);
        if (nodes_) {
            if constexpr (few::with_slots) few::transfer(few::slots_of(b), few::slots_of(nodes_), n);
            few::transfer(few::keys(b, room), few::keys(nodes_, room_), n);
            few::transfer(few::mapped(b, room), few::mapped(nodes_, room_), n);
            few::deallocate(alloc, nodes_, room_);
        }
        nodes_ = b;
        room_ = static_cast<std::uint8_t>(room);
    }
    template<bool Alone = false, class Allocator>
    VIBES_OUT_OF_LINE void grow_few(const Allocator& alloc, int room) requires(pinned) {
        const allocating<Allocator> now(*this);
        void* b;
        if constexpr (Alone) {
            b = few::allocate_alone(alloc, room);
            if (now.disturbed()) return few::alone_block(b, room).deallocate(alloc);
            few::fill_alone(b, room, root_, room_, alone_code<Allocator>::all());
        } else {
            const int places = room - room_;
            b = few::allocate(alloc, room, places);
            if (now.disturbed()) return few::block(b, room, places).deallocate(alloc);
            few::fill(b, room, root_, room_, rest_);
        }
        const int n = static_cast<int>(size_);
        if (root_) {
            few::copy_keys(few::keys(b, room), few::keys(root_, room_), n);
            link **from = few::list(root_), **to = few::list(b);
            for (int i = 0; i < n; ++i) {
                to[i] = from[i];
                to[i]->home = few::tag(b, room);
                from[i] = no_element();
            }
        }
        root_ = b;
        room_ = static_cast<std::uint8_t>(room);
        seal();
        if constexpr (!std_allocator<Allocator>) note_change();
    }

    // The same with every element in memory of its own, for programs that use node handles.
    // rest_ has free elements. A container decides when it
    // gets its first memory, and its memory remembers that, so that moving or destroying a
    // container without any takes no extra step.
    bool alone() const noexcept requires(pinned) {
        if (!small()) return rest().more.alone;
        return root_ && few::alone(root_);
    }
    // What else such a container does differently. Its memory refers to this. See nodes::linked.
    template<class Allocator>
    struct alignas(8) alone_code {
        bool (*prepare)(tree&, const Allocator&);
        void (*expect)(tree&, const Allocator&, int room, std::size_t n);
        void (*reserve)(tree&, const Allocator&);
        void (*release)(tree&, const Allocator&, void (*end)(const Allocator&, link*)) noexcept;

        static const alone_code* all() noexcept {
            static constexpr alone_code code{
                [](tree& t, const Allocator& alloc) { return t.prepare_alone(alloc, true); },
                [](tree& t, const Allocator& alloc, int room, std::size_t n) {
                    t.template grow_few<true>(alloc, room);
                    t.expect_alone(alloc, n);
                },
                [](tree& t, const Allocator& alloc) { t.give_element(lone<typename few::element>::allocate(alloc)); },
                [](tree& t, const Allocator& alloc, void (*end)(const Allocator&, link*)) noexcept { t.release_alone(alloc, end); }};
            return &code;
        }
    };
    template<class Allocator>
    const alone_code<Allocator>* code_for(const Allocator&) const noexcept requires(pinned) {
        return static_cast<const alone_code<Allocator>*>(small() ? few::code_of(root_) : rest().more.alone);
    }
    // Asked when it needs its first memory.
    template<class Allocator>
#if defined(__GNUC__)
    [[gnu::always_inline]] // One load and one test, which take less than a call.
#endif
    static const alone_code<Allocator>* starts_alone(const Allocator&) noexcept requires(pinned) {
        return static_cast<const alone_code<Allocator>*>(nodes::wanted_code<typename Layout::template nodes<Allocator>>());
    }
    // Asked when it needs more.
    template<class Allocator>
    const alone_code<Allocator>* becomes_alone(const Allocator& alloc) const noexcept requires(pinned) {
        if (small() && room_ == 0) return starts_alone(alloc);
        return alone() ? code_for(alloc) : nullptr;
    }
    // How many elements the small form has memory for. Whoever brings one or takes one away changes it.
    int& made() noexcept requires(pinned) { return few::earlier_of(root_, room_).made; }
    // As prepare_few(). Without fresh the element comes from elsewhere, and only needs a place
    // in the list.
    template<class Allocator>
    VIBES_RARE bool prepare_alone(const Allocator& alloc, bool fresh) requires(pinned) {
        using memory = lone<typename few::element>;
        while (small()) {
            if (rest_) {
                if (!fresh) drop_spare(alloc);
                return false;
            }
            if (room_ == 0 || made() == room_) {
                if (few::fits && room_ < few::limit) grow_few<true>(alloc, few::room_after(room_));
                else plant(alloc);
            } else if (fresh) {
                void* p = [&] {
                    const allocating<Allocator> now(*this);
                    return memory::allocate(alloc);
                }();
                if (small() && (rest_ || room_ == 0 || made() == room_)) memory::deallocate(alloc, p); // The allocator used the container.
                else {
                    if (small()) ++made();
                    give_element(p);
                }
            } else return false;
        }
        return true;
    }
    // One free element fewer for each that comes from elsewhere. Otherwise a container that
    // gets elements by merge() and erases them would keep the memory of all.
    template<class Allocator>
    void drop_spare(const Allocator& alloc) noexcept requires(pinned) {
        free_place* spare = nullptr;
        if (!small()) spare = rest().more.elements.one_free();
        else if (rest_) {
            spare = static_cast<free_place*>(take_element());
            --made();
        }
        if (spare) lone<typename few::element>::deallocate(alloc, spare);
    }
    // Memory for the first n elements, of a container without any.
    template<class Allocator>
    VIBES_RARE void expect_alone(const Allocator& alloc, std::size_t n) requires(pinned) {
        for (; n; --n) {
            const allocating<Allocator> now(*this);
            void* p = lone<typename few::element>::allocate(alloc);
            if (now.disturbed()) return lone<typename few::element>::deallocate(alloc, p);
            ++made();
            give_element(p);
        }
    }
    // end destroys an element, if that is still to be done.
    template<class Allocator>
    VIBES_RARE void release_alone(const Allocator& alloc, void (*end)(const Allocator&, link*)) noexcept requires(pinned) {
        const auto free = [&](link* e) {
            if (end) end(alloc, e);
            lone<typename few::element>::deallocate(alloc, e);
        };
        if (small()) for (std::size_t i = 0; i < size_; ++i) free(list()[i]);
        else {
            cursor c;
            for (bool more = first(c); more; more = next_leaf(c))
                for (int i = 0; i < at(c.leaf).keys.count; ++i) free(at(c.leaf).items[i]);
        }
        remainder* r = small() ? nullptr : &rest();
        void* blocks = r ? r->more.blocks : root_;
        int room = r ? r->more.room : room_;
        auto* spare = r ? r->more.elements.all_free() : static_cast<free_place*>(rest_);
        forget();
        lone<typename few::element>::deallocate_all(alloc, spare);
        if (r) release_rest(alloc, *r);
        while (blocks) {
            const auto next = few::earlier_of(blocks, room);
            few::alone_block(blocks, room).deallocate(alloc);
            blocks = next.block;
            room = next.room;
        }
    }
    // Copy a few elements, given with their keys. This has no memory yet, so the places in its
    // block can be used one after the other. make() puts a copy at a place, and may throw.
    template<class Allocator, class Make>
    void copy_few(const Allocator& alloc, link* const* from, const slot* keys, int n, Make make) requires(pinned) {
        const int room = few::room_for(n);
        void* b = few::allocate(alloc, room, room);
        ::new (b) std::uintptr_t(0);
        struct guard {
            tree& t;
            void* b;
            int room, made = 0;
            ~guard() { // The other places are free.
                t.rest_ = nullptr;
                for (int i = room; i > made; --i) t.rest_ = ::new (few::place(b, room, i - 1)) free_place{static_cast<free_place*>(t.rest_)};
                t.root_ = b;
                t.room_ = static_cast<std::uint8_t>(room);
                t.size_ = static_cast<std::size_t>(made);
                t.seal();
            }
        } done{*this, b, room};
        void* home = few::tag(b, room);
        do {
            const int i = done.made;
            link* e = make(few::place(b, room, i), from[i]);
            e->home = home;
            few::list(b)[i] = e;
            if constexpr (few::has_keys) ::new (static_cast<void*>(few::keys(b, room) + i)) slot(keys[i]);
        } while (++done.made < n);
    }
    // The same for one element. The compiler knows all places in its block.
    template<class Allocator, class Make>
    void copy_one(const Allocator& alloc, link* from, const slot* keys, Make make) requires(pinned) {
        constexpr int room = few::rooms[0];
        static_assert(room == 1);
        struct guard {
            const Allocator& alloc;
            void* b;
            ~guard() { if (b) few::block(b, room, room).deallocate(alloc); }
        } made{alloc, few::allocate(alloc, room, room)};
        link* e = make(few::place(made.b, room, 0), from);
        void* b = std::exchange(made.b, nullptr);
        ::new (b) std::uintptr_t(0);
        e->home = few::tag(b, room);
        few::list(b)[0] = e;
        if constexpr (few::has_keys) ::new (static_cast<void*>(few::keys(b, room))) slot(*keys);
        rest_ = nullptr;
        root_ = b;
        room_ = room;
        size_ = 1;
        seal();
    }
    // Whether a copy of o can take the memory that is there. If it is far too much, a new block is better.
    bool can_refill(const tree& o) const noexcept {
        if (!few::fits || !small() || !o.small() || o.size_ - 1 >= room_ || (room_ > 4 * o.size_ && room_ > few::first_room)) return false;
        if constexpr (pinned) if (few::alone(root_)) [[unlikely]] return o.size_ <= static_cast<std::size_t>(few::earlier_of(root_, room_).made);
        return true;
    }
    // Replace the elements by copies of n others, given with their keys. end() destroys the value
    // of an element, and make() is that of copy_few(). If it throws, the copies so far are left.
    template<class Make, class End>
    void refill(link* const* from, const slot* keys, int n, Make make, End end) requires(pinned) {
        if (n == 1 && size_ == 1) { // Nearly as short as in std.
            link** const l = list();
            void* const at = l[0];
            end(l[0]);
            VIBES_TRY { l[0] = make(at, from[0]); } VIBES_CATCH(...) {
                size_ = 0;
                seal();
                give_element(at);
                VIBES_THROW_AGAIN;
            }
            l[0]->home = few::tag(root_, room_);
            if constexpr (few::has_keys) ::new (static_cast<void*>(few::keys(root_, room_))) slot(keys[0]);
            return;
        }
        struct guard {
            tree& t;
            End& end;
            const int old;
            int ended = 0, made = 0;
            void* place = nullptr;
            ~guard() {
                if (place) t.give_element(place);
                link** l = t.list();
                for (int i = old; i-- > ended;) {
                    end(l[i]);
                    t.give_element(l[i]);
                }
                for (int i = made + 1; i < old; ++i) l[i] = no_element();
                t.size_ = static_cast<std::size_t>(made);
                t.seal();
            }
        } now{*this, end, static_cast<int>(size_)};
        link** l = list();
        slot* to = few::keys(root_, room_);
        void* home = few::tag(root_, room_);
        do {
            const int i = now.made;
            if (i < now.old) {
                end(l[i]);
                ++now.ended;
                now.place = l[i];
            } else now.place = take_element();
            link* e = make(now.place, from[i]);
            now.place = nullptr;
            e->home = home;
            l[i] = e;
            if constexpr (few::has_keys) ::new (static_cast<void*>(to + i)) slot(keys[i]);
        } while (++now.made < n);
    }
    // Whether a copy of o, which has a tree, can take the memory of the tree that is here.
    bool can_refill_tree(const tree& o) const noexcept requires(pinned) {
        if (small() || o.small() || alone() || o.size_ <= few::limit) return false;
        return rest().more.elements.places() <= 2 * o.size_; // Otherwise it gives memory back.
    }
    // Whether the elements lie one after the other in memory, more or less. Looks at one leaf under each child of the root.
    bool in_a_row() const noexcept requires(pinned) {
        if (height_ == 0) return true;
        const inner& top = inner_at(root_);
        int far = 0;
        for (int i = 0; i <= top.keys.count; ++i) {
            handle n = top.children[i];
            for (int h = height_; --h > 0;) n = inner_at(n).children[0];
            const auto& items = at(n).items;
            far += reinterpret_cast<std::uintptr_t>(items[1]) - reinterpret_cast<std::uintptr_t>(items[0]) != sizeof(typename few::element);
        }
        return 2 * far <= top.keys.count;
    }
    // Replaces the elements of a tree, or adds the first ones, by copies of those in o, which has a tree too. The leaves that
    // are here are written from the front, never before they were read, since new ones are full. If Reuse is set, an element
    // takes the place of an old one: renew(old, from) does that, and with Assigns the old one stays if that throws.
    // Otherwise make(place, from) puts them side by side, and no old one is destroyed. After an exception all are gone.
    template<bool Reuse, bool Assigns, class Allocator, class Make, class Renew, class End>
    VIBES_OUT_OF_LINE void copy_tree(const Allocator& alloc, const tree& o, Make make, Renew renew, End end) requires(pinned) {
        const std::size_t n = o.size_;
        std::size_t leaves = (n + capacity - 1) / capacity;
        struct guard {
            tree& t;
            const Allocator& alloc;
            End& end;
            cursor old; // Leaves with old elements, if Reuse is set.
            int at = 0, last = 0;
            handle first = null, leaf = null; // The new ones.
            int made = 0;
            bool done = false;

            link* next_old() noexcept { return at == last && !next_leaf() ? nullptr : t.at(old.leaf).items[at]; }
            bool next_leaf() noexcept {
                if (old.leaf == null || !t.next_leaf(old)) return false;
                at = 0;
                last = t.at(old.leaf).keys.count;
                return true;
            }
            ~guard() { if (!done) [[unlikely]] undo(); }
            VIBES_RARE void undo() noexcept {
                if constexpr (Reuse) for (; link* e = next_old(); ++at) end(e);
                for (handle l = first; l != null; l = next_of(l)) {
                    const int count = l == leaf ? made : capacity;
                    for (int i = 0; i < count; ++i) end(t.at(l).items[i]);
                    if (l == leaf) break;
                }
                t.release_memory(alloc);
            }
            static handle next_of(handle l) noexcept { return static_cast<tree::leaf*>(l)->items[capacity]; }
        } now{*this, alloc, end, {}};
        cursor to; // The next leaf that is here.
        first(to);
        if constexpr (Reuse) {
            now.old = to;
            now.last = at(to.leaf).keys.count;
        }
        [[maybe_unused]] std::byte* side = Reuse ? nullptr : rest().more.elements.row(alloc, n);
        // All nodes of a new tree come before the elements allocate. With glibc it takes longer to destroy otherwise.
        if (size_ == 0) {
            rest().leaves.reserve(alloc, leaves);
            rest().inners.reserve(alloc, inners_above(leaves));
        }
        const auto next_target = [&] {
            handle l = to.leaf;
            if (l != null) next_leaf(to);
            else {
                rest().leaves.reserve(alloc, leaves);
                l = rest().leaves.take();
            }
            --leaves;
            return l;
        };
        now.first = now.leaf = next_target();
        int p = 0;
        cursor from;
        o.first(from);
        do {
            leaf& f = const_cast<leaf&>(o.at(from.leaf)); // Not changed.
            const int count = f.keys.count;
            for (int i = 0; i < count;) {
                if (p == capacity) {
                    at(now.leaf).keys.count = capacity;
                    const handle next = next_target();
                    at(now.leaf).items[capacity] = static_cast<link*>(next);
                    now.leaf = next;
                    now.made = p = 0;
                }
                leaf& t = at(now.leaf);
                const int run = std::min(count - i, capacity - p);
                t.keys.take(p, f.keys, i, run);
                for (const int stop = p + run; p < stop; ++p, ++i) {
                    link* e;
                    if constexpr (!Reuse) {
                        e = make(side, f.items[i]);
                        side += rest().more.elements.apart();
                    } else if (link* const there = now.next_old()) {
                        if constexpr (!Assigns) ++now.at;
                        e = renew(there, f.items[i]);
                        if constexpr (Assigns) ++now.at;
                    } else {
                        rest().more.elements.reserve(alloc);
                        void* const place = take_element();
                        e = make(place, f.items[i]);
                    }
                    e->home = now.leaf;
                    t.items[p] = e;
                    now.made = p + 1;
                }
            }
        } while (o.next_leaf(from));
        if constexpr (Reuse) for (; link* e = now.next_old(); ++now.at) {
            end(e);
            give_element(e);
        }
        leaf& t = at(now.leaf);
        t.keys.count = static_cast<std::uint8_t>(p);
        t.keys.pad(p);
        t.wipe(p, capacity);
        t.items[capacity] = nullptr;
        for (handle l; (l = to.leaf) != null;) {
            next_leaf(to);
            at(l).wipe(0, capacity);
            rest().leaves.give(l);
        }
        if (height_ > 0) give_inners(root_, height_);
        height_ = 0;
        raise(alloc, now.first, (n + capacity - 1) / capacity);
        rest().front = now.first;
        size_ = n;
        now.done = true;
    }
    // Forget the elements, whose values are already destroyed, and keep the memory.
    void keep_block() noexcept requires(pinned) {
        for (std::size_t i = size_; i-- > 0;) give_element(std::exchange(list()[i], no_element()));
        size_ = 0;
        seal();
    }
    void keep_block() noexcept requires(!pinned) { size_ = 0; }
    // To element p. With one more than there are, to where it would go.
    void place(cursor& c, int p) const noexcept {
        first(c);
        while (p > count(c.leaf) || (p == count(c.leaf) && !in_last_leaf(c))) {
            p -= count(c.leaf);
            next_leaf(c);
        }
        c.pos = p;
    }
    // Turn the small form into a tree. This and the functions above do nothing if the
    // allocator changes the container meanwhile.
    template<class Allocator>
    VIBES_OUT_OF_LINE void plant(const Allocator& alloc) {
        const allocating<Allocator> now(*this);
        auto block = raw_block<alignof(std::max_align_t)>::allocate(alloc, sizeof(remainder));
        auto* r = ::new (static_cast<void*>(block.start)) remainder;
        if (pinned || size_) {
            struct guard {
                decltype(block)* made;
                const Allocator& alloc;
                ~guard() { if (made) made->deallocate(alloc); }
            } undo{&block, alloc};
            const int n = static_cast<int>(size_);
            if constexpr (pinned) {
                struct release {
                    remainder* r;
                    const Allocator& alloc;
                    ~release() {
                        if (!r) return;
                        r->leaves.release(alloc);
                        r->inners.release(alloc);
                    }
                } nodes{r, alloc};
                r->leaves.reserve(alloc, static_cast<std::size_t>(std::max<int>((n + capacity - 1) / capacity, now.was_restless())));
                if (n > capacity) r->inners.reserve(alloc, 1);
                if (now.disturbed()) return;
                nodes.r = nullptr;
                undo.made = nullptr;
                link** from = root_ ? list() : nullptr;
                r->more.alone = becomes_alone(alloc);
                r->more.blocks = std::exchange(root_, null);
                r->more.room = std::exchange(room_, std::uint8_t{0});
                rest_ = r;
                height_ = 0;
                size_ = 0;
                cursor c;
                for (int i = 0; i < n; ++i) {
                    c.pos += last(c);
                    insert(c, hang{from[i]});
                    from[i] = no_element();
                }
                if (now.was_restless()) {
                    keep_root();
                    note_change(); // Places are different ones now, whatever happens next.
                }
                return;
            } else {
                r->leaves.reserve(alloc, 1);
                undo.made = nullptr;
                const handle h = r->leaves.take();
                leaf& l = r->leaves[h];
                if constexpr (few::with_slots) few::transfer(std::addressof(l.whole[0]), few::keys(nodes_, room_), n);
                few::transfer(std::addressof(l.keys[0]), few::slots_of(nodes_), n);
                if constexpr (few::with_mapped) few::transfer(std::addressof(l.mapped[0]), few::mapped(nodes_, room_), n);
                l.keys.count = static_cast<std::uint8_t>(n);
                r->front = root_ = h;
            }
        }
        if constexpr (!pinned) {
            few::deallocate(alloc, nodes_, room_);
            nodes_ = r->leaves.data();
        }
        room_ = 0;
        rest_ = r;
        height_ = 0;
        if (size_) set_root(root_, 0);
    }
    void erase_few(int p, int k) noexcept requires(!pinned) {
        const int n = static_cast<int>(size_);
        if constexpr (few::with_slots) few::close(few::slots_of(nodes_), p, n, k);
        few::close(few::keys(nodes_, room_), p, n, k);
        few::close(few::mapped(nodes_, room_), p, n, k);
        size_ -= static_cast<std::size_t>(k);
    }
    // Two arrays of numeric cells. Share a scalar loop for short tails.
    template<class A, class B>
    static void shift_pair(A* a, B* b, int p, int n) noexcept {
        if (n - p <= 8) {
            for (std::ptrdiff_t i = n; i > p; --i) {
                ::new (static_cast<void*>(a + i)) A(one_by_one(a[i - 1]));
                ::new (static_cast<void*>(b + i)) B(b[i - 1]);
            }
        } else {
            shift_up_many(a, p, n);
            shift_up_many(b, p, n);
        }
    }
    void insert_few(int p, Key&& k, auto&& m) noexcept requires(!pinned) {
        const int n = static_cast<int>(size_++);
        Key* keys = few::keys(nodes_, room_);
        if constexpr (Layout::leaf_guide == guide::number && is_number<typename few::Mapped>) {
            auto* mapped = few::mapped(nodes_, room_);
            shift_pair(mapped, keys, p, n);
            ::new (static_cast<void*>(keys + p)) Key(std::move(k));
            ::new (static_cast<void*>(mapped + p)) typename few::Mapped(std::move(m));
            return;
        }
        if constexpr (few::with_slots) {
            shift_up_some(few::slots_of(nodes_), p, n);
            ::new (static_cast<void*>(few::slots_of(nodes_) + p)) typename few::slot(Layout::slot_of(k));
        }
        shift_up_some(keys, p, n);
        ::new (static_cast<void*>(keys + p)) Key(std::move(k));
        if constexpr (few::with_mapped) {
            auto* mapped = few::mapped(nodes_, room_);
            shift_up_some(mapped, p, n);
            ::new (static_cast<void*>(mapped + p)) typename few::Mapped(std::move(m));
        }
    }
    // The same after start_few().
    void insert_first(Key&& k, auto&& m) noexcept requires(!pinned) {
        size_ = 1;
        if constexpr (few::with_slots) ::new (static_cast<void*>(few::slots_of(nodes_))) typename few::slot(Layout::slot_of(k));
        ::new (static_cast<void*>(few::keys(nodes_, few::first_room))) Key(std::move(k));
        if constexpr (few::with_mapped) ::new (static_cast<void*>(few::mapped(nodes_, few::first_room))) typename few::Mapped(std::move(m));
    }
    void insert_first(link* e) noexcept requires(pinned) {
        size_ = 1;
        list()[0] = e;
        seal();
        if constexpr (few::has_keys) ::new (static_cast<void*>(few::keys(root_, few::first_room))) slot(Layout::slot_of(Layout::key_of(e)));
        e->home = few::tag(root_, few::first_room);
    }
    void insert_few(int p, link* e) noexcept requires(pinned) {
        const int n = static_cast<int>(size_++);
        // Shift a short numeric tail in one pass. The end marker has no key.
        if constexpr (Layout::leaf_guide == guide::number) {
            link** l = list();
            slot* keys = few::keys(root_, room_);
            void* home = few::tag(root_, room_);
            seal();
            shift_pair(l, keys, p, n);
            l[p] = e;
            ::new (static_cast<void*>(keys + p)) slot(Layout::key_of(e));
            e->home = home;
            return;
        }
        if constexpr (!few::has_keys) {
            // Only pointers move, and often none, because elements go in at the end or a copy
            // fills the list in order. So the end marker is written and not shifted.
            link** l = list();
            void* home = few::tag(root_, room_);
            seal();
            if (n - p > 8) shift_up_many(l, p, n);
            else {
#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
                for (std::ptrdiff_t i = n; i > p; --i) l[i] = one_by_one(l[i - 1]);
            }
            l[p] = e;
            e->home = home;
            return;
        }
        shift_up_some(list(), p, n + 1);
        list()[p] = e;
        few::insert_key(few::keys(root_, room_), p, n, Layout::slot_of(Layout::key_of(e)));
        e->home = few::tag(root_, room_);
    }
    // After all others. Key and value are built in place. A temporary would be
    // written in parts and then read as a whole, which makes the CPU wait.
    template<class K, class M>
    void append_few(K&& k, M&& m) requires(!pinned) { append_at(size_, room_, std::forward<K>(k), std::forward<M>(m), nullptr); }
    // known points to the slot of the key, or is a nullptr. Its type isn't named here, since few needs complete elements.
    template<class K, class M, class Known>
    [[gnu::always_inline]] void append_at(std::size_t n, int room, K&& k, M&& m, [[maybe_unused]] Known known) {
        Key* key = few::keys(nodes_, room) + n;
        ::new (static_cast<void*>(key)) Key(std::forward<K>(k));
        if constexpr (few::with_mapped) {
            struct guard {
                Key* made;
                ~guard() { if (made) std::destroy_at(made); }
            } undo{key};
            ::new (static_cast<void*>(few::mapped(nodes_, room) + n)) typename few::Mapped(std::forward<M>(m));
            undo.made = nullptr;
        }
        if constexpr (few::with_slots) {
            void* at = few::slots_of(nodes_) + n;
            if constexpr (std::is_null_pointer_v<Known>) ::new (at) typename few::slot(Layout::slot_of(*key));
            else ::new (at) typename few::slot(*known);
        }
        size_ = n + 1;
    }
    // Element i of o, which has no tree.
    template<class K, class M>
    void append_from(const tree& o, int i, K&& k, M&& m) requires(!pinned) { append_at(size_, room_, std::forward<K>(k), std::forward<M>(m), few::slots_of(o.nodes_) + i); }
    // The only element of o, into a container without memory. The compiler knows all places in the block.
    template<class Allocator, class K, class M>
    void append_one(const Allocator& alloc, const tree& o, K&& k, M&& m) requires(!pinned) {
        constexpr int room = few::room_for(1);
        nodes_ = few::allocate(alloc, room);
        room_ = room; // If the rest throws, release() has to follow.
        append_at(0, room, std::forward<K>(k), std::forward<M>(m), few::slots_of(o.nodes_));
    }
#if defined(__clang__)
    // Otherwise even a single erase pays for a call and a variable gap.
    [[gnu::always_inline]]
#endif
    void erase_few(int p, int k) noexcept requires(pinned) {
        const int n = static_cast<int>(size_);
        link** l = list();
        if constexpr (Layout::leaf_guide == guide::number) {
            if (k == 1 && n <= 9) {
                slot* keys = few::keys(root_, room_);
                for (std::ptrdiff_t i = p + 1; i < n; ++i) {
                    l[i - 1] = one_by_one(l[i]);
                    keys[i - 1] = keys[i];
                }
                --size_;
                seal();
                return;
            }
        }
        if constexpr (!few::has_keys) {
            // Mostly few pointers follow, and calling memmove() takes longer than moving them.
            if (k == 1 && n - p <= 9) {
#if defined(__clang__)
#pragma clang loop unroll(disable)
#elif defined(__GNUC__)
#pragma GCC unroll 1
#endif
                for (std::ptrdiff_t i = p + 1; i < n; ++i) l[i - 1] = one_by_one(l[i]);
                --size_;
                seal();
                return;
            }
        }
        for (int i = p + k; i <= n; ++i) l[i - k] = l[i];
        for (int i = n - k + 1; i < n; ++i) l[i] = no_element();
        few::close_keys(few::keys(root_, room_), p, n, k);
        size_ -= static_cast<std::size_t>(k);
    }

    // Raw memory for elements, in both forms.
    template<class Allocator>
    void reserve_element(const Allocator& alloc) requires(pinned) {
        auto& more = rest().more;
        if (more.elements.used_up()) [[unlikely]] if (more.alone) [[unlikely]] return code_for(alloc)->reserve(*this, alloc);
        more.elements.reserve(alloc);
    }
    void* take_element() noexcept requires(pinned) {
        if (!small()) return rest().more.elements.take();
        auto* place = static_cast<free_place*>(rest_);
        rest_ = place->next;
        return place;
    }
    void give_element(void* p) noexcept requires(pinned) {
        if (!small()) rest().more.elements.give(p);
        else rest_ = ::new (p) free_place{static_cast<free_place*>(rest_)};
    }
    // For n elements that come in order.
    template<class Allocator>
    void reserve_elements(const Allocator& alloc, std::size_t n) requires(pinned) {
        if (!rest().more.alone) [[likely]] rest().more.elements.reserve_all(alloc, n);
        rest().leaves.reserve(alloc, (n + capacity - 1) / capacity); // Ascending input fills them.
    }

    // The end of a pinned container. It refers to the tree, not the last leaf.
    auto* end_link() const noexcept requires(pinned) { return const_cast<typename Layout::end_type*>(&end_); }

private:
    template<class> friend struct inspect; // Defined by the tests.

    const auto* few_slots() const noexcept {
        if constexpr (pinned) return few::keys(root_, room_);
        else return few::slots_of(nodes_);
    }
    const Key& few_key(int i) const noexcept {
        if constexpr (pinned) return Layout::key_of(list()[i]);
        else return few::keys(nodes_, room_)[i];
    }
    template<class Allocator>
    void reserve_leaf(const Allocator& alloc, index n = 1) {
        rest().leaves.reserve(alloc, n);
        if constexpr (!pinned) nodes_ = rest().leaves.data();
    }

    // -------------------------------------------------- inside one node

    template<class Q>
    static constexpr bool coded = Layout::leaf_guide == guide::number ? std::is_same_v<Q, Key>
        : Layout::leaf_guide == guide::prefix && plain_text<Q>;

    template<class Q>
    static auto code_of(const Q& q) noexcept {
        if constexpr (!coded<Q>) return none{};
        else if constexpr (Layout::leaf_guide == guide::number) return q;
        else return prefix_of(std::string_view(q));
    }

    // Pass Separators = false only for a leaf, whose codes always fit its keys.
    template<guide G, bool Inclusive, bool Separators = true, class Guides, class Q, class Code, class Compare, class At>
    static int rank(const Guides& g, const Q& q, const Code& code, const Compare& comp, At stored) {
        if constexpr (coded<Q> && G == guide::number) return rank_number<Inclusive>(g, code);
        else if constexpr (coded<Q> && G == guide::prefix) {
            const int lo = rank_prefix(g, code);
            if (lo >= g.count || g[lo] != code) return lo;
            // The code of a separator may be older than the key it now stands for.
            const std::string_view there = stored(lo);
            // There may be more keys equal to q, but only if the next code is the same too.
            if ((pinned || !Separators || prefix_of(there) == code) && same_text(there, std::string_view(q)) && (!Inclusive || lo + 1 >= g.count || g[lo + 1] != code)) return lo + Inclusive;
            return rank_ties<Inclusive>(g, lo, q, code, comp, stored);
        }
        else if constexpr (G == guide::number || G == guide::copy) return rank_compare<Inclusive>(0, g.count, q, comp, [&](int i) -> const Key& { return g[i]; });
        else return rank_compare<Inclusive>(0, g.count, q, comp, stored);
    }
    // Among texts whose first 8 bytes are those of q. Kept out of line, because
    // the first of them is mostly q itself and there is no need to come here.
    template<bool Inclusive, class Guides, class Q, class Compare, class At>
    [[gnu::noinline]] static int rank_ties(const Guides& g, int lo, const Q& q, std::uint64_t code, const Compare& comp, At stored) {
        const int hi = rank_number<true>(g, code);
        // Mostly they are all the same key.
        if constexpr (pinned && Inclusive) if (same_text(std::string_view(stored(hi - 1)), std::string_view(q))) [[likely]] return hi;
        return rank_compare<Inclusive>(lo, hi, q, comp, stored);
    }
    template<bool Inclusive, class Q, class Code, class Compare>
    void walk_down(cursor& c, const Q& q, const Code& code, const Compare& comp) const {
        handle n = root_;
        for (int h = height_; h-- > 0;) {
            const inner& in = inner_at(n);
            const int i = rank<inner_guide, Inclusive, true>(in.keys, q, code, comp, [&](int s) -> const Key& { return separator(in, s); });
            c.node[h] = n;
            c.slot[h] = static_cast<std::uint8_t>(i);
            n = in.children[i];
        }
        c.leaf = n;
    }
    template<bool Inclusive, class Q, class Code, class Compare>
    int rank_leaf(handle n, const Q& q, const Code& code, const Compare& comp) const {
        const leaf& l = at(n);
        if constexpr (lazy) {
            Layout::order(l);
            if constexpr (coded<Q>) return Layout::template rank<Inclusive>(l, code);
            else return rank_compare<Inclusive>(0, l.keys.count, q, comp, [&](int i) -> const Key& { return l.keys[i]; });
        } else
        return rank<Layout::leaf_guide, Inclusive, false>(l.keys, q, code, comp, [&](int i) -> const Key& { return Layout::key(l, i); });
    }
    // Whether k is in this leaf, and if so where. Otherwise p becomes the place
    // where it belongs, but only if Place is set.
    template<bool Place, class Code, class Compare>
    bool find_in_leaf(handle n, const Key& k, const Code& code, const Compare& comp, int& p) const {
        const leaf& l = at(n);
        if constexpr (Layout::leaf_guide == guide::prefix) {
            p = rank_prefix(l.keys, code);
            return find_text<Place>(l.keys.at, l.keys.count, p, k, code, comp, [&l](int i) -> const Key& { return Layout::key(l, i); });
        } else {
            p = rank_leaf<false>(n, k, code, comp);
            return holds(n, p, k, code, comp);
        }
    }
    // The rest of a search among the first 8 bytes of n texts, in a leaf or in the
    // small form. None before p is k. stored(i) is text i.
    template<bool Place, class Compare, class At>
    static bool find_text(const std::uint64_t* codes, int n, int& p, const Key& k, std::uint64_t code, const Compare& comp, At stored) {
        const auto tie = [&](int i) { return i < n && codes[i] == code; };
        if (!tie(p)) return false;
        if (same_text(std::string_view(stored(p)), std::string_view(k))) return true;
        if (!Place && !tie(p + 1)) return false;
        const int i = find_tie<Place>(codes, n, p, k, code, comp, stored);
        p = i < 0 ? ~i : i;
        return i >= 0;
    }
    // The rest of that for a text whose first 8 bytes are those of the one at lo,
    // but which is another. Returns its place, or if k is not there ~place, which
    // means nothing without Place.
    // Out of line, because this is rare unless all keys start the same.
    template<bool Place, class Compare, class At>
    [[gnu::noinline]] static int find_tie(const std::uint64_t* codes, int n, int lo, const Key& k, std::uint64_t code, const Compare& comp, At stored) {
        constexpr int few = 4; // Up to here, asking whether each is the same beats searching.
        const auto tie = [&](int i) { return i < n && codes[i] == code; };
        const auto same = [&](int i) { return same_text(std::string_view(stored(i)), std::string_view(k)); };
        int end = lo + 1;
        const bool many = tie(lo + few);
        if (many) end = rank_fresh<true, dir>(codes, n, code);
        else for (; tie(end); ++end) if (same(end)) return end;
        if (!Place && !many) return -1;
        const int p = rank_compare<false>(lo, end, k, comp, stored);
        return many && p < end && same(p) ? p : ~p;
    }
    template<class Code, class Compare>
    bool holds(handle n, int p, const Key& k, const Code& code, const Compare& comp) const {
        const leaf& l = at(n);
        if (p >= l.keys.count) return false;
        if constexpr (Layout::leaf_guide == guide::number) return l.keys[p] == code;
        else {
            if constexpr (Layout::leaf_guide == guide::prefix) if (l.keys[p] != code) return false;
            return !comp(k, Layout::key(l, p));
        }
    }

    template<class Compare>
    index child_for(index n, const Key& k, const Compare& comp) const noexcept requires(lazy) {
        const inner& in = inner_at(n);
        return in.children[rank<inner_guide, false>(in.keys, k, code_of(k), comp, [&](int s) -> const Key& { return in.keys[s]; })];
    }
    void fetch(const hint& t) const noexcept requires(lazy) {
        const auto lines = [](const void* p, std::size_t bytes) {
            for (std::size_t i = 0; i < bytes; i += 64) prefetch_line(static_cast<const char*>(p) + i);
        };
        if (t.height == 1) lines(&inner_at(t.node), sizeof(inner));
        else if (t.height == 0) lines(&at(t.node).keys, sizeof(at(t.node).keys));
    }

    const Key& separator(const inner& in, int i) const noexcept {
        if constexpr (std::is_same_v<item, none>) return in.keys[i];
        else return Layout::item_key(*this, in.items[i]);
    }
    slot last_slot(handle i) const noexcept { return Layout::slot_of(Layout::key(at(i), at(i).keys.count - 1)); }
    item last_item(handle i) const noexcept { return Layout::last_item(at(i), i); }

    template<bool Last>
    void down(cursor& c, int h, handle n) const noexcept {
        while (h-- > 0) {
            const inner& in = inner_at(n);
            const int i = Last ? in.keys.count : 0;
            c.node[h] = n;
            c.slot[h] = static_cast<std::uint8_t>(i);
            n = in.children[i];
        }
        if constexpr (lazy) Layout::order(at(n));
        c.leaf = n;
        c.pos = 0;
    }

    // Move n elements from the end or the start of one leaf into another that
    // has room at p, and set both counts.
    void shift(handle to, int p, handle from, int i, int n) noexcept {
        leaf &t = at(to), &f = at(from);
        Layout::move(t, p, f, i, n, to);
        if (i == 0) Layout::close(f, 0, n);
        t.keys.count = static_cast<std::uint8_t>(t.keys.count + n);
        f.keys.count = static_cast<std::uint8_t>(f.keys.count - n);
        f.keys.pad(f.keys.count);
        if constexpr (pinned) f.wipe(f.keys.count, f.keys.count + n);
    }

    void set_parent(int level, handle child, handle parent) noexcept {
        if constexpr (pinned) {
            if (level == 0) at(child).set_parent(parent);
            else inner_at(child).children[slots - 1] = parent;
        }
    }

    void set_root(handle n, int level) noexcept {
        root_ = n;
        if constexpr (pinned) set_parent(level, n, tag());
    }

    // The separator after the subtree that ends with this leaf. i is its place
    // at level h, and the path gives the places above.
    void set_separator(const cursor& c, int h, int i, handle last) noexcept {
        while (h < height_) {
            inner& in = inner_at(c.node[h]);
            if (i < in.keys.count) {
                in.keys.make(i, last_slot(last));
                in.items.make(i, last_item(last));
                return;
            }
            if (++h < height_) i = c.slot[h];
        }
    }

    // ---------------------------------------------------------- growing

    // Child c.slot[h] was split. s separates it from right, its second half.
    VIBES_OUT_OF_LINE
    void add_child(const cursor& c, int h, slot s, item e, handle right) noexcept {
        // Not recursive, since GCC makes a copy of this for each of the first levels then.
        for (; h != height_; ++h) {
            const handle left = c.node[h];
            inner& l = inner_at(left);
            const int i = c.slot[h];
            if (l.keys.count < capacity - 1) return put_child(left, h, i, s, e, right);
            // 31 children: 16 stay, 15 move, and the separator between them goes up.
            constexpr int keep = slots / 2, moved = capacity - keep;
            const handle fresh = rest().inners.take();
            inner& f = inner_at(fresh);
            const slot up = l.keys[keep - 1];
            const item up_item = l.items[keep - 1];
            f.keys.take(0, l.keys, keep, moved - 1);
            f.items.take(0, l.items, keep, moved - 1);
            move_children(f, fresh, 0, l, keep, moved, h);
            f.keys.count = moved - 1;
            l.keys.count = keep - 1;
            l.keys.pad(keep - 1);
            if (i < keep) put_child(left, h, i, s, e, right);
            else put_child(fresh, h, i - keep, s, e, right);
            std::construct_at(std::addressof(s), up); // Keys needn't be assignable, or do something else then.
            e = up_item;
            right = fresh;
        }
        const handle top = rest().inners.take();
        inner& in = inner_at(top);
        in.children[0] = root_;
        set_parent(h, root_, top);
        ++height_;
        set_root(top, height_);
        put_child(top, h, 0, s, e, right);
    }
    void put_child(handle n, int h, int i, slot s, item e, handle right) noexcept {
        inner& in = inner_at(n);
        const int count = in.keys.count;
        in.keys.move_up(i, count, 1);
        in.keys.make(i, s);
        in.items.move_up(i, count, 1);
        in.items.make(i, e);
        std::memmove(in.children + i + 2, in.children + i + 1, sizeof(handle) * static_cast<std::size_t>(count - i));
        in.children[i + 1] = right;
        in.keys.count = static_cast<std::uint8_t>(count + 1);
        set_parent(h, right, n);
    }
    void move_children(inner& to, handle to_index, int p, const inner& from, int i, int n, int h) noexcept {
        for (int j = 0; j < n; ++j) {
            to.children[p + j] = from.children[i + j];
            set_parent(h, to.children[p + j], to_index);
        }
    }

    // -------------------------------------------------------- shrinking

    // Child i + 1 has moved into child i, which takes over its separator.
    void drop_child(inner& in, int i) noexcept {
        const int count = in.keys.count;
        in.keys.move_down(i + 1, count, 1);
        in.items.move_down(i + 1, count, 1);
        std::memmove(in.children + i + 1, in.children + i + 2, sizeof(handle) * static_cast<std::size_t>(count - i - 1));
        in.keys.count = static_cast<std::uint8_t>(count - 1);
        in.keys.pad(count - 1);
    }

    // The leaf in c is less than half full. Merge it with a neighbour under the
    // same parent, or share evenly if both do not fit in one. c keeps following
    // its element, but its path is no longer right.
    VIBES_OUT_OF_LINE
    void balance_leaf(cursor& c) noexcept {
        inner& in = inner_at(c.node[0]);
        const int i = c.slot[0] < in.keys.count ? c.slot[0] : c.slot[0] - 1;
        const handle left = in.children[i], right = in.children[i + 1];
        if constexpr (lazy) {
            Layout::order(at(left));
            Layout::order(at(right));
        }
        const int a = at(left).keys.count, b = at(right).keys.count;
        if (a + b <= leaf_capacity) {
            shift(left, a, right, 0, b);
            rest().leaves.give(right);
            if (c.leaf == right) {
                c.leaf = left;
                c.pos += a;
            }
            drop_child(in, i);
            set_separator(c, 0, i, left);
            balance_inner(c, 1);
            return;
        }
        const int want = (a + b) / 2;
        if (a < want) {
            const int n = want - a;
            shift(left, a, right, 0, n);
            if (c.leaf == right) {
                if (c.pos < n) {
                    c.leaf = left;
                    c.pos += a;
                } else c.pos -= n;
            }
        } else {
            const int n = a - want;
            Layout::open(at(right), 0, n);
            shift(right, 0, left, want, n);
            if (c.leaf == right) c.pos += n;
            else if (c.pos >= want) {
                c.leaf = right;
                c.pos -= want;
            }
        }
        set_separator(c, 0, i, left);
        set_separator(c, 0, i + 1, right);
    }

    // The node at level h - 1 lost a child. The same for inner nodes.
    VIBES_OUT_OF_LINE
    void balance_inner(const cursor& c, int h) noexcept {
        const handle low = c.node[h - 1];
        inner& in = inner_at(low);
        if (h == height_) {
            if (in.keys.count == 0) {
                --height_;
                set_root(in.children[0], height_);
                rest().inners.give(low);
            }
            return;
        }
        if (in.keys.count + 1 >= half) return;
        inner& up = inner_at(c.node[h]);
        const int i = c.slot[h] < up.keys.count ? c.slot[h] : c.slot[h] - 1;
        const handle left = up.children[i], right = up.children[i + 1];
        inner &l = inner_at(left), &r = inner_at(right);
        const int a = l.keys.count + 1, b = r.keys.count + 1; // Children.
        const slot s = up.keys[i];
        const item e = up.items[i];
        if (a + b <= capacity) {
            l.keys.make(a - 1, s);
            l.items.make(a - 1, e);
            l.keys.take(a, r.keys, 0, b - 1);
            l.items.take(a, r.items, 0, b - 1);
            move_children(l, left, a, r, 0, b, h - 1);
            l.keys.count = static_cast<std::uint8_t>(a + b - 1);
            rest().inners.give(right);
            drop_child(up, i);
            balance_inner(c, h + 1);
            return;
        }
        const int want = (a + b) / 2;
        if (a < want) {
            const int n = want - a;
            l.keys.make(a - 1, s);
            l.items.make(a - 1, e);
            l.keys.take(a, r.keys, 0, n - 1);
            l.items.take(a, r.items, 0, n - 1);
            up.keys.make(i, r.keys[n - 1]);
            up.items.make(i, r.items[n - 1]);
            move_children(l, left, a, r, 0, n, h - 1);
            r.keys.move_down(n, b - 1, n);
            r.items.move_down(n, b - 1, n);
            std::memmove(r.children, r.children + n, sizeof(handle) * static_cast<std::size_t>(b - n));
        } else {
            const int n = a - want;
            r.keys.move_up(0, b - 1, n);
            r.items.move_up(0, b - 1, n);
            std::memmove(r.children + n, r.children, sizeof(handle) * static_cast<std::size_t>(b));
            r.keys.make(n - 1, s);
            r.items.make(n - 1, e);
            r.keys.take(0, l.keys, want, n - 1);
            r.items.take(0, l.items, want, n - 1);
            up.keys.make(i, l.keys[want - 1]);
            up.items.make(i, l.items[want - 1]);
            move_children(r, right, 0, l, want, n, h - 1);
        }
        l.keys.count = static_cast<std::uint8_t>(want - 1);
        l.keys.pad(want - 1);
        r.keys.count = static_cast<std::uint8_t>(a + b - want - 1);
        r.keys.pad(a + b - want - 1);
    }

    // The list ends with what the parent of a lone leaf would be.
    void seal() noexcept requires(pinned) { list()[size_] = static_cast<link*>(tag()); }

    static raw_block<alignof(std::max_align_t)> remainder_block(void* r) noexcept {
        using block = raw_block<alignof(std::max_align_t)>;
        static_assert(alignof(remainder) <= sizeof(typename block::unit));
        return {static_cast<typename block::unit*>(r), (sizeof(remainder) + sizeof(typename block::unit) - 1) / sizeof(typename block::unit)};
    }

    auto make_end() const noexcept {
        if constexpr (pinned) return typename Layout::end_type{tag()};
        else return none{};
    }
    // After taking everything from o: only the end marker or the root points to the container.
    void settle(tree& o) noexcept {
        o.forget();
        if (root_ == null) return;
        if constexpr (pinned) if (small()) return seal();
        set_root(root_, height_);
    }
    void forget() noexcept {
        rest_ = nullptr;
        room_ = 0;
        nodes_ = {};
        inners_ = {};
        root_ = null;
        height_ = -1;
        size_ = 0;
    }

    template<class N> using store = std::conditional_t<pinned, node_pool<N>, node_array<N>>;

    // What searches do not need.
    struct remainder {
        store<leaf> leaves;
        store<inner> inners;
        handle front = null; // The first leaf.
        [[no_unique_address]] typename Layout::storage more;
    };
    remainder& rest() noexcept { return *static_cast<remainder*>(rest_); }
    const remainder& rest() const noexcept { return const_cast<tree*>(this)->rest(); }

    // Inline containers: the array of leaves or the block, and the array of inner nodes.
    [[no_unique_address]] std::conditional_t<pinned, absent<4>, void*> nodes_{};
    [[no_unique_address]] std::conditional_t<pinned, absent<5>, inner*> inners_{};
    // The remainder of a tree. In pinned containers without one, the free places.
    void* rest_ = nullptr;
    std::size_t size_ = 0;
    handle root_ = null;       // Of pinned containers without a tree: the block.
    std::int8_t height_ = -1;  // Levels of inner nodes.
    std::uint8_t room_ = 0;    // How many elements fit without a tree.
    // Of pinned containers: 1 while restless, 3 if changed since that was last asked, otherwise
    // 0. This wide so that compilers set it together with the two before.
    std::uint16_t state_ = 0;
    [[no_unique_address]] typename Layout::end_type end_ = make_end();
};

} // namespace vibes::detail::bminus
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
