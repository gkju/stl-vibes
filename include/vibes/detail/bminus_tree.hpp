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
// - Pinned layouts with prefix guides: all keys that belong under a node, whether they are
//   there or not, have the first keys.skip bytes in common, and so have all codes in it left
//   out. For a node without a separator on both sides, this holds for all keys that start
//   with the start_ bytes that all keys in the container have in common.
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
    // Whether nodes leave out what their texts have in common at the start.
    static constexpr bool skips = pinned && Layout::leaf_guide == guide::prefix;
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
    tree(tree&& o) noexcept : nodes_(o.nodes_), inners_(o.inners_), rest_(o.rest_), size_(o.size_), root_(o.root_), height_(o.height_), room_(o.room_), deep_(o.deep_), start_(o.start_) { settle(o); }
    tree& operator=(tree&& o) noexcept {
        rest_ = o.rest_;
        room_ = o.room_;
        nodes_ = o.nodes_;
        inners_ = o.inners_;
        root_ = o.root_;
        height_ = o.height_;
        size_ = o.size_;
        start_ = o.start_;
        deep_ = o.deep_;
        settle(o);
        return *this;
    }

    bool empty() const noexcept { return size_ == 0; }
    // Whether searches have to mind that nodes leave out the start of texts.
    bool leaves_out() const noexcept {
        if constexpr (skips) return start_ | deep_;
        else return false;
    }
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
    auto* mapped(handle l) const noexcept requires(!pinned) { return small() ? few::mapped(nodes_, room_) : std::addressof(const_cast<tree*>(this)->at(l).mapped[0]); }
    const Key& key(const cursor& c) const noexcept {
        if constexpr (pinned) return Layout::key(at(c.leaf), c.pos);
        else return keys(c.leaf)[c.pos];
    }

    // --------------------------------------------------------- searching

#if VIBES_BMINUS_AVX512
    // Keys for which "equal" needs no rank in the leaf. Not floats, as -0.0 == 0.0.
    static constexpr bool exact = inner_guide == guide::number && Layout::leaf_guide == guide::number
        && std::is_integral_v<Key> && (sizeof(Key) == 4 || sizeof(Key) == 8);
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
        const std::uint32_t mask = matching_cells(keys.at, keys.count, k);
        pos = std::countr_zero(mask);
        return mask ? n : null;
    }
    // The same for contains(). It returns the comparison itself, or GCC branches on it.
    [[gnu::always_inline]] bool has_exact(const Key& k) const requires(exact && !lazy) {
        handle n = root_;
        for (int h = height_; h-- > 0;) n = inner_at(n).children[rank_number<false>(inner_at(n).keys, k)];
        const auto& keys = at(n).keys;
        return matching_cells(keys.at, keys.count, k) != 0;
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
                    else total += matching_cells(l.keys.at, l.keys.count, keys[i]) != 0;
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
    template<bool Inclusive, starts How = starts::ask, class Q, class Compare>
    void seek(cursor& c, const Q& q, const Compare& comp) const {
        if constexpr (!pinned) if (small()) {
            c.leaf = 0;
            c.pos = rank_few<Inclusive>(q, comp);
            return;
        }
        const auto down = [&](const auto& code) {
            walk_down<Inclusive>(c, q, code, comp);
            c.pos = rank_leaf<Inclusive>(c.leaf, q, code, comp);
        };
        if constexpr (skips && coded<Q> && How != starts::ignore) if (How == starts::mind || leaves_out()) return mind_starts<How>([&] {
            down(moving_code(std::string_view(q), start_));
            if (start_) if (const leaf& l = at(c.leaf); !starts_like(q, Layout::key(l, std::min<int>(c.pos, l.keys.count - 1)))) [[unlikely]] go_outside(c, q, comp);
        });
        down(code_of(q));
    }
    // From where seek<false> ended to where seek<true> would.
    template<class Q, class Compare>
    void seek_after(cursor& c, const Q& q, const Compare& comp) const {
        if constexpr (skips && coded<Q>) {
            if (start_ && !starts_like(q, Layout::key(at(c.leaf), 0))) return;
            c.pos = rank_leaf<true>(c.leaf, q, moving_code(std::string_view(q), start_), comp);
        } else c.pos = rank_leaf<true>(c.leaf, q, code_of(q), comp);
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
    template<starts How = starts::ask, class Compare>
    bool locate(cursor& c, const Key& k, const Compare& comp) const {
        if constexpr (!few::fits) if (root_ == null) {
            c.leaf = null;
            c.pos = 0;
            return false;
        }
        if constexpr (skips && How != starts::ignore) if (How == starts::mind || leaves_out()) return mind_starts<How>([&] {
            const moving_code code(std::string_view(k), start_);
            walk_down<false>(c, k, code, comp);
            if (find_in_leaf<true>(c.leaf, k, code, comp, c.pos)) return true;
            if (start_ && !starts_like(k, Layout::key(at(c.leaf), 0))) [[unlikely]] go_outside(c, k, comp);
            return false;
        });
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
    template<starts How = starts::ask, class Compare>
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
        if constexpr (skips && How != starts::ignore) if (How == starts::mind || leaves_out()) {
            const auto [l, p] = mind_starts<How>([&] {
                const moving_code code(std::string_view(k), start_);
                const handle l = leaf_for(k, code, comp);
                int p;
                const bool there = find_in_leaf<false>(l, k, code, comp, p);
                return std::pair(there ? l : null, p);
            });
            pos = p;
            return l;
        }
        const auto code = code_of(k);
        const handle n = leaf_for(k, code, comp);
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
            if constexpr (skips) at(root_).keys.skip = start_;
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
        if constexpr (skips) at(right).keys.skip = at(left).keys.skip;
        shift(right, 0, left, keep, leaf_capacity - keep);
        if (goes_left) add_here(c, left, c.pos, fill);
        else add_here(c, right, c.pos - keep, fill);
        // What pointed at the old leaf as the last one below it now means the right half.
        if constexpr (Layout::items_are_leaves) set_separator(c, 0, c.slot[0], right);
        const item middle_item = last_item(left);
        if constexpr (skips) {
            const item before = fence<false>(c, 0), after = fence<true>(c, 0);
            sharpen(at(left), before, middle_item);
            sharpen(at(right), middle_item, after);
        }
        add_child(c, 0, last_slot(left), middle_item, right);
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
            grow_few(alloc, few::room_for(n));
            std::uninitialized_copy_n(few::keys(o.nodes_, o.room_), n, few::keys(nodes_, room_));
            if constexpr (few::with_slots) std::uninitialized_copy_n(few::slots_of(o.nodes_), n, few::slots_of(nodes_));
            if constexpr (few::with_mapped) std::uninitialized_copy_n(few::mapped(o.nodes_, o.room_), n, few::mapped(nodes_, room_));
            size_ = o.size_;
            return;
        }
        plant(alloc);
        rest().leaves.copy(alloc, o.rest().leaves);
        rest().inners.copy(alloc, o.rest().inners);
        nodes_ = rest().leaves.data();
        inners_ = rest().inners.data();
        root_ = o.root_;
        rest().front = o.rest().front;
        height_ = o.height_;
        size_ = o.size_;
    }
    // Return all memory. The elements are already destroyed.
    template<class Allocator>
    void release(const Allocator& alloc) noexcept {
        if constexpr (pinned) {
            void* blocks = root_;
            int room = room_;
            remainder* r = small() ? nullptr : &rest();
            // Another allocator may use the container again.
            if constexpr (!std_allocator<Allocator>) forget();
            if (r) {
                blocks = r->more.blocks;
                room = r->more.room;
                release_rest(alloc, *r);
            }
            while (blocks) {
                const int before = few::room_before(blocks);
                void* next = few::block_before(blocks);
                few::block(blocks, room, room - before).deallocate(alloc);
                blocks = next;
                room = before;
            }
            if constexpr (std_allocator<Allocator>) forget();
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
    void note_change() noexcept { state_ = static_cast<decltype(tree::state_)>((state_ & 1) * 3); }
    std::uint16_t swap_state(std::uint16_t s) noexcept { return std::exchange(state_, static_cast<decltype(tree::state_)>(s)); }
    // Searches expect a leaf when there is a tree, even without elements. Usually an empty
    // container has none, but a restless one can't go back to that.
    void keep_root() noexcept requires(pinned) {
        if constexpr (few::fits) if (root_ == null) {
            set_root(rest().front = rest().leaves.take(), 0);
            if constexpr (skips) at(root_).keys.skip = start_ = deep_ = 0;
        }
    }
    handle root() const noexcept { return root_; }

private:
    struct remainder;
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
        ~allocating() { tree_.state_ = static_cast<decltype(tree::state_)>(before_ ? before_ | tree_.state_ : 0); }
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
    bool has_memory() const noexcept requires(pinned) { return room_ || rest_; }
    static link* no_element() noexcept requires(pinned) { return Layout::no_element(); }
    link** list() const noexcept requires(pinned) { return few::list(root_); }

    template<bool Inclusive, starts How = starts::ask, class Q, class Compare>
    [[gnu::always_inline]] int rank_few(const Q& q, const Compare& comp) const {
        constexpr guide g = Layout::leaf_guide;
        const int n = static_cast<int>(size_);
        const auto* keys = few_slots();
        const auto stored = [&](int i) -> const Key& { return few_key(i); };
        if constexpr (coded<Q> && g == guide::number) return rank_some<Inclusive, dir, few::limit>(keys, n, q);
        else if constexpr (coded<Q> && g == guide::prefix) {
            if constexpr (skips && How != starts::ignore) if (How == starts::mind || start_) return mind_starts<How>([&] {
                if (n == 0) return 0;
                const int p = rank_texts<Inclusive>(q, comp, start_);
                const Key& any = few_key(std::min(p, n - 1));
                if (!starts_like(q, any)) [[unlikely]] return comp(q, any) ? 0 : n;
                return p;
            });
            return rank_texts<Inclusive>(q, comp, no_skip());
        }
        else if constexpr (g == guide::number || g == guide::copy) return rank_compare_few<Inclusive>(0, n, q, comp, [&](int i) -> const Key& { return keys[i]; });
        else return rank_compare_few<Inclusive>(0, n, q, comp, stored);
    }
    template<bool Inclusive, class Q, class Compare, class Skip>
    [[gnu::always_inline]] int rank_texts(const Q& q, const Compare& comp, Skip skip) const {
        const int n = static_cast<int>(size_);
        const auto* codes = few_slots();
        const auto stored = [&](int i) -> const Key& { return few_key(i); };
        const auto code = prefix_after(std::string_view(q), skip);
        const int lo = rank_some<false, dir, few::limit>(codes, n, code);
        if (lo == n || codes[lo] != code) return lo;
        const int hi = rank_some<true, dir, few::limit>(codes, n, code);
        // Mostly they are all the same key, and then the one at this end is.
        if (same_text_after(std::string_view(stored(Inclusive ? hi - 1 : lo)), std::string_view(q), skip)) [[likely]] return Inclusive ? hi : lo;
        return rank_compare<Inclusive>(lo, hi, q, comp, stored);
    }
    // Whether k is there. Otherwise p is where it belongs, for an insertion.
    template<starts How = starts::ask, class Compare>
    bool find_few(int& p, const Key& k, const Compare& comp) const { return find_few_here<How>(p, k, comp); }
    template<starts How = starts::ask, class Compare>
    [[gnu::always_inline]] bool find_few_here(int& p, const Key& k, const Compare& comp) const {
        const int n = static_cast<int>(size_);
        p = 0;
        if (n == 0) return false;
        if constexpr (Layout::leaf_guide == guide::number) {
            p = rank_fresh<false, dir, few::limit>(few_slots(), n, k);
            return p < n && few_slots()[p] == k;
        } else if constexpr (Layout::leaf_guide == guide::prefix) {
            const auto search = [&](auto skip) {
                const auto code = prefix_after(std::string_view(k), skip);
                const auto* codes = few_slots();
                p = rank_fresh<false, dir, few::limit>(codes, n, code);
                return find_text<true>(codes, n, p, k, code, skip, comp, [this](int i) -> const Key& { return few_key(i); });
            };
            if constexpr (skips && How != starts::ignore) if (How == starts::mind || start_) return mind_starts<How>([&] {
                if (search(start_)) return true;
                if (!starts_like(k, few_key(0))) [[unlikely]] p = comp(k, few_key(0)) ? 0 : n;
                return false;
            });
            return search(no_skip());
        } else p = rank_few<false>(k, comp);
        return p < n && !comp(k, few_key(p));
    }
    // Whether k is there. p is its place, if so.
    template<starts How = starts::ask, class Compare>
    [[gnu::always_inline]] bool lookup_few(int& p, const Key& k, const Compare& comp) const {
        const int n = static_cast<int>(size_);
        if constexpr (skips && How != starts::ignore) if (How == starts::mind || start_) {
            p = mind_starts<How>([this, &k, &comp, n] {
                int i = 0;
                return n && lookup_text(i, n, k, comp, start_) ? i : -1;
            });
            return p >= 0;
        }
        if (n <= 1) {
            p = 0;
            return n && is_only(k, comp);
        }
        if constexpr (Layout::leaf_guide == guide::number) p = find_some<few::limit>(few_slots(), n, k);
        else if constexpr (Layout::leaf_guide == guide::prefix) {
            return lookup_text(p, n, k, comp, no_skip());
        } else return find_few_here(p, k, comp); // Clang doesn't inline find_few, which costs over 1 ns.
        return p < n;
    }
    template<class Compare, class Skip>
    [[gnu::always_inline]] bool lookup_text(int& p, int n, const Key& k, const Compare& comp, Skip skip) const {
        const auto code = prefix_after(std::string_view(k), skip);
        const auto* codes = few_slots();
        p = find_some<few::limit>(codes, n, code); // The first of those with the same prefix.
        return find_text<false>(codes, n, p, k, code, skip, comp, [this](int i) -> const Key& { return few_key(i); });
    }

    // For a container with one element: whether k is its key, and whether the key comes
    // before q or with Inclusive also equals it. Without a search, the CPU need not wait
    // for the answer before it reads the element.
    template<class Compare>
    [[gnu::always_inline]] bool is_only(const Key& k, const Compare& comp) const {
        constexpr guide g = Layout::leaf_guide;
        if constexpr (g == guide::number) return few_slots()[0] == k;
        else if constexpr (g == guide::prefix) return few_slots()[0] == prefix_of(std::string_view(k)) && same_text(std::string_view(few_key(0)), std::string_view(k));
        else if constexpr (g == guide::copy) return !comp(few_slots()[0], k) && !comp(k, few_slots()[0]);
        else return !comp(few_key(0), k) && !comp(k, few_key(0));
    }
    // The same for a text of which something may be left out.
    [[gnu::always_inline]] bool is_only_text(const Key& k) const noexcept requires(skips) {
        const std::string_view a(small() ? few_key(0) : Layout::key(at(rest().front), 0)), b(k);
        return a.size() == b.size() && std::memcmp(a.data(), b.data(), b.size()) == 0;
    }
    template<bool Inclusive, class Q, class Compare>
    [[gnu::always_inline]] bool only_before(const Q& q, const Compare& comp) const {
        constexpr guide g = Layout::leaf_guide;
        const auto asks = [&](const Key& a) -> bool {
            if constexpr (Inclusive) return !comp(q, a);
            else return comp(a, q);
        };
        if constexpr (g == guide::number || g == guide::copy) return asks(few_slots()[0]);
        else {
            if constexpr (coded<Q> && g == guide::prefix) if (!leaves_out()) {
                const auto a = few_slots()[0], b = prefix_of(std::string_view(q));
                if (a != b) return dir == direction::up ? a < b : a > b;
            }
            return asks(few_key(0));
        }
    }

    // Make room for one more. Returns whether there is a tree now, in which place()
    // gives the old positions. Changes nothing if it throws.
    template<class Allocator>
    bool prepare_few(const Allocator& alloc) {
        // In a pinned container an element that isn't listed yet can have a place.
        if (pinned ? rest_ != nullptr : size_ < room_) [[likely]] return moves_soon(alloc), false;
        if (few::fits && room_ < few::limit) {
            if (room_ == 0) start_few(alloc);
            else grow_few(alloc, few::room_after(room_));
            if constexpr (pinned && !std_allocator<Allocator>) return prepare_few(alloc) || !small(); // It could have done nothing.
            return false;
        }
        plant(alloc);
        if constexpr (pinned && !std_allocator<Allocator>) if (small()) return prepare_few(alloc);
        return true;
    }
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
    template<class Allocator>
    void grow_few(const Allocator& alloc, int room) requires(pinned) {
        const int places = room - room_;
        const allocating<Allocator> now(*this);
        void* b = few::allocate(alloc, room, places);
        if (now.disturbed()) return few::block(b, room, places).deallocate(alloc);
        few::fill(b, room, root_, room_, rest_);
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
    void insert_few(int p, link* e) noexcept requires(pinned) {
        const int n = static_cast<int>(size_);
        if constexpr (skips) if (start_) admit_start(Layout::key_of(e));
        ++size_;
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
        if constexpr (skips) {
            const Key& k = Layout::key_of(e);
            const slot code = start_ ? prefix_after(std::string_view(k), start_) : prefix_of(std::string_view(k));
            shift_up_some(list(), p, n + 1);
            list()[p] = e;
            slot* codes = few::keys(root_, room_);
            few::insert_key(codes, p, n, code);
            e->home = few::tag(root_, room_);
            // Leave out what all have in common once no code tells one from another. Only from
            // four on, since fewer are compared sooner than recoded, and only at some sizes,
            // or a key that comes and goes could cause this work each time.
            if (n >= 3 && codes[0] == codes[n] && std::has_single_bit(size_)) [[unlikely]] sharpen_few();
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
    void append_few(K&& k, M&& m) requires(!pinned) {
        const auto n = size_;
        Key* key = few::keys(nodes_, room_) + n;
        ::new (static_cast<void*>(key)) Key(std::forward<K>(k));
        if constexpr (few::with_mapped) {
            struct guard {
                Key* made;
                ~guard() { if (made) std::destroy_at(made); }
            } undo{key};
            ::new (static_cast<void*>(few::mapped(nodes_, room_) + n)) typename few::Mapped(std::forward<M>(m));
            undo.made = nullptr;
        }
        if constexpr (few::with_slots) ::new (static_cast<void*>(few::slots_of(nodes_) + n)) typename few::slot(Layout::slot_of(*key));
        ++size_;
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
    void reserve_element(const Allocator& alloc) requires(pinned) { rest().more.elements.reserve(alloc); }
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
        rest().more.elements.reserve_all(alloc, n);
        rest().leaves.reserve(alloc, (n + capacity - 1) / capacity); // Ascending input fills them.
    }

    // ------------------------------------------- what texts have in common

    // Call this before k is added. It may start differently than the keys so far. That
    // concerns only the nodes at both ends of the tree.
    void admit(const Key& k) noexcept {
        if constexpr (skips) if (start_) admit_start(k);
    }
    // For a copy of the small form of o: e is a copy of its element p, the last one so far.
    void append_same(int p, link* e, const tree& o) noexcept requires(skips) {
        ++size_;
        list()[p] = e;
        seal();
        ::new (static_cast<void*>(few::keys(root_, room_) + p)) slot(few::keys(o.root_, o.room_)[p]);
        e->home = few::tag(root_, room_);
    }
    // Keys that start like those of o will be added to this empty container.
    void expect_start(const tree& o) noexcept { start_ = o.start_; }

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

    // What a node leaves out. Code is a number for searches where no node does.
    template<class Code, class Guides>
    static auto skip_of(const Guides& g) noexcept {
        if constexpr (std::is_same_v<Code, moving_code>) return g.skip;
        else return no_skip();
    }
    template<class Guides, class Code>
    static std::uint64_t code_in(const Guides& g, const Code& code) noexcept {
        if constexpr (std::is_same_v<Code, moving_code>) return code.at(g.skip);
        else return code;
    }

    static std::string_view text_of(item e) noexcept requires(skips) { return std::string_view(Layout::key_of(e)); }
    // Whether q has the start that all keys have in common. any is one of them.
    template<class Q>
    bool starts_like(const Q& q, const Key& any) const noexcept requires(skips) {
        const std::string_view a(q), b(any);
        if (a.size() < start_) return false;
        // At least 8 bytes. The last ones may overlap those before them.
        const auto same = [&](std::size_t i) {
            std::uint64_t x, y;
            std::memcpy(&x, a.data() + i, 8);
            std::memcpy(&y, b.data() + i, 8);
            return x == y;
        };
        for (std::size_t i = 0; i + 8 < start_; i += 8) if (!same(i)) return false;
        return same(start_ - 8);
    }
    // q hasn't, so it belongs before or after all of them.
    template<class Q, class Compare>
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold]]
#endif
    void go_outside(cursor& c, const Q& q, const Compare& comp) const requires(skips) {
        if (comp(q, Layout::key(at(c.leaf), 0))) first(c);
        else {
            last(c);
            ++c.pos;
        }
    }

    // Change how much a node leaves out.
    static void recode(leaf& l, std::size_t skip) noexcept requires(skips) {
        l.keys.skip = static_cast<std::uint32_t>(skip);
        for (int i = 0; i < l.keys.count; ++i) l.keys[i] = prefix_after(text_of(l.items[i]), skip);
    }
    static void recode(inner& in, std::size_t skip) noexcept requires(skips) {
        in.keys.skip = static_cast<std::uint32_t>(skip);
        for (int i = 0; i < in.keys.count; ++i) in.keys[i] = prefix_after(text_of(in.items[i]), skip);
    }
    void recode_few(std::size_t skip) noexcept requires(skips) {
        start_ = static_cast<std::uint32_t>(skip);
        slot* codes = few::keys(root_, room_);
        for (int i = 0; i < static_cast<int>(size_); ++i) codes[i] = prefix_after(std::string_view(few_key(i)), skip);
    }
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold]]
#endif
    void sharpen_few() noexcept requires(skips) {
        const std::size_t shared = shared_start(std::string_view(few_key(0)), std::string_view(few_key(static_cast<int>(size_) - 1)));
        // Fewer than 8 if the codes are the same because some texts contain zeros.
        if (shared > start_ && shared >= 8) recode_few(shared);
    }
    // The separator before or after child c.slot[h], or null.
    template<bool After>
    item fence(const cursor& c, int h) const noexcept requires(skips) {
        for (; h < height_; ++h) {
            const inner& in = inner_at(c.node[h]);
            if (After ? c.slot[h] < in.keys.count : c.slot[h] > 0) return in.items[c.slot[h] - !After];
        }
        return nullptr;
    }
    // Leave out as much as possible in a node between two separators, if many of its codes
    // are the same.
    template<class Node>
    void sharpen(Node& n, item before, item after) noexcept requires(skips) {
        if (!before || !after) return;
        int same = 0;
        for (int i = 1; i < n.keys.count; ++i) same += n.keys[i - 1] == n.keys[i];
        if (same * 4 < n.keys.count || same == 0) [[likely]] return;
        const std::size_t shared = shared_start(text_of(before), text_of(after));
        if (shared <= n.keys.skip) return;
        recode(n, shared);
        deep_ = true;
    }
    // All keys that belong into a node now also start like k.
    template<class Node>
    static void soften(Node& n, std::string_view k) noexcept requires(skips) {
        if (n.keys.skip == 0 || n.keys.count == 0) return;
        const std::size_t shared = shared_start(k, text_of(n.items[0]), n.keys.skip);
        if (shared < n.keys.skip) recode(n, shared);
    }
    // The keys after separator i of a node at level h can start like the separator, which
    // is another one now.
    void soften_after(const inner& in, int h, int i) noexcept requires(skips) {
        if (!deep_) [[likely]] return;
        const std::string_view k = text_of(in.items[i]);
        handle n = in.children[i + 1];
        while (h-- > 0) {
            soften(inner_at(n), k);
            n = inner_at(n).children[0];
        }
        soften(at(n), k);
    }
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    void admit_start(const Key& key) noexcept requires(skips) {
        const std::string_view k(key);
        if (size_ == 0) {
            if (k.size() < start_) start_ = 0;
            return;
        }
        const Key& any = small() ? few_key(0) : Layout::key(at(rest().front), 0);
        std::size_t shared = shared_start(k, std::string_view(any), start_);
        if (shared == start_) [[likely]] return;
        if (shared < 8) shared = 0; // Not worth more work for each search.
        if (small()) return recode_few(shared);
        start_ = static_cast<std::uint32_t>(shared);
        deep_ = true; // All other nodes still leave out as much as before.
        for (const bool right : {false, true}) {
            handle n = root_;
            for (int h = height_; h-- > 0;) {
                inner& in = inner_at(n);
                if (in.keys.skip > start_) recode(in, start_);
                n = in.children[right ? in.keys.count : 0];
            }
            if (at(n).keys.skip > start_) recode(at(n), start_);
        }
    }
    // The code of a separator in this node, given its code when nothing is left out.
    [[gnu::always_inline]] static slot slot_in(const inner& in, const slot& s, item e) noexcept {
        if constexpr (skips) if (in.keys.skip) return prefix_after(text_of(e), in.keys.skip);
        return s;
    }
    // And back.
    static slot plain_slot(const inner& in, int i) noexcept {
        if constexpr (skips) if (in.keys.skip) return prefix_of(text_of(in.items[i]));
        return in.keys[i];
    }

    static void fetch_lines([[maybe_unused]] const void* p, [[maybe_unused]] std::size_t bytes) noexcept {
#if defined(__GNUC__)
        for (std::size_t i = 0; i < bytes; i += 64) __builtin_prefetch(static_cast<const char*>(p) + i);
#endif
    }

    // Pass Separators = false only for a leaf, whose codes always fit its keys.
    template<guide G, bool Inclusive, bool Separators = true, class Guides, class Q, class Code, class Compare, class At>
    int rank(const Guides& g, const Q& q, const Code& code, const Compare& comp, At stored) const {
        if constexpr (coded<Q> && G == guide::number) return rank_number<Inclusive>(g, code);
        else if constexpr (coded<Q> && G == guide::prefix) {
            const std::uint64_t first = code_in(g, code);
            const int lo = rank_prefix(g, first);
            if (lo >= g.count || g[lo] != first) return lo;
            // The code of a separator may be older than the key it now stands for.
            const std::string_view there = stored(lo);
            // There may be more keys equal to q, but only if the next code is the same too.
            if ((pinned || !Separators || prefix_of(there) == first) && same_text_after(there, std::string_view(q), skip_of<Code>(g)) && (!Inclusive || lo + 1 >= g.count || g[lo + 1] != first)) return lo + Inclusive;
            return rank_ties<Inclusive>(g, lo, q, first, skip_of<Code>(g), comp, stored);
        }
        else if constexpr (G == guide::copy && keys_at_hand<Key>) {
            // What a comparator reads elsewhere takes long to load if there is a lot of it.
            // Then a guess that loads the next one early is worth more than a wrong one costs.
            if constexpr (reads_elsewhere<Key, Compare>) if (size_ > 16384) return rank_compare<Inclusive>(0, g.count, q, comp, [&](int i) -> const Key& { return g[i]; });
            // Without a guess the CPU would load one line of the node after the other.
            fetch_lines(g.at, sizeof(g.at));
            return rank_compare_few<Inclusive>(0, g.count, q, comp, [&](int i) -> const Key& { return g[i]; });
        }
        else if constexpr (G == guide::number || G == guide::copy) return rank_compare<Inclusive>(0, g.count, q, comp, [&](int i) -> const Key& { return g[i]; });
        else return rank_compare<Inclusive>(0, g.count, q, comp, stored);
    }
    // Among texts whose first 8 bytes are those of q. Kept out of line, because
    // the first of them is mostly q itself and there is no need to come here.
    template<bool Inclusive, class Guides, class Q, class Skip, class Compare, class At>
    [[gnu::noinline]] static int rank_ties(const Guides& g, int lo, const Q& q, std::uint64_t code, Skip skip, const Compare& comp, At stored) {
        const int hi = rank_number<true>(g, code);
        // Mostly they are all the same key.
        if constexpr (pinned && Inclusive) if (same_text_after(std::string_view(stored(hi - 1)), std::string_view(q), skip)) [[likely]] return hi;
        return rank_compare<Inclusive>(lo, hi, q, comp, stored);
    }
    template<class Code, class Compare>
    [[gnu::always_inline]] handle leaf_for(const Key& k, const Code& code, const Compare& comp) const {
        handle n = root_;
        for (int h = height_; h-- > 0;) {
            const inner& in = inner_at(n);
            n = in.children[rank<inner_guide, false, true>(in.keys, k, code, comp, [&](int s) -> const Key& { return separator(in, s); })];
        }
        return n;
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
        } else {
            // The list of elements is read next, and only at a place that takes a while to find.
            if constexpr (pinned && Layout::leaf_guide == guide::copy && keys_at_hand<Key>) fetch_lines(&l.items, sizeof(l.items));
            return rank<Layout::leaf_guide, Inclusive, false>(l.keys, q, code, comp, [&](int i) -> const Key& { return Layout::key(l, i); });
        }
    }
    // Whether k is in this leaf, and if so where. Otherwise p becomes the place
    // where it belongs, but only if Place is set.
    template<bool Place, class Code, class Compare>
    bool find_in_leaf(handle n, const Key& k, const Code& code, const Compare& comp, int& p) const {
        const leaf& l = at(n);
        if constexpr (Layout::leaf_guide == guide::prefix) {
            const std::uint64_t first = code_in(l.keys, code);
            p = rank_prefix(l.keys, first);
            return find_text<Place>(l.keys.at, l.keys.count, p, k, first, skip_of<Code>(l.keys), comp, [&l](int i) -> const Key& { return Layout::key(l, i); });
        } else {
            p = rank_leaf<false>(n, k, code, comp);
            return holds(n, p, k, code, comp);
        }
    }
    // The rest of a search among the first 8 bytes of n texts, in a leaf or in the
    // small form. None before p is k. stored(i) is text i.
    template<bool Place, class Skip, class Compare, class At>
    static bool find_text(const std::uint64_t* codes, int n, int& p, const Key& k, std::uint64_t code, Skip skip, const Compare& comp, At stored) {
        const auto tie = [&](int i) { return i < n && codes[i] == code; };
        if (!tie(p)) return false;
        if (same_text_after(std::string_view(stored(p)), std::string_view(k), skip)) return true;
        if (!Place && !tie(p + 1)) return false;
        const int i = find_tie<Place>(codes, n, p, k, code, skip, comp, stored);
        p = i < 0 ? ~i : i;
        return i >= 0;
    }
    // The rest of that for a text whose first 8 bytes are those of the one at lo,
    // but which is another. Returns its place, or if k is not there ~place, which
    // means nothing without Place.
    // Out of line, because this is rare unless all keys start the same.
    template<bool Place, class Skip, class Compare, class At>
    [[gnu::noinline]] static int find_tie(const std::uint64_t* codes, int n, int lo, const Key& k, std::uint64_t code, Skip skip, const Compare& comp, At stored) {
        constexpr int few = 4; // Up to here, asking whether each is the same beats searching.
        const auto tie = [&](int i) { return i < n && codes[i] == code; };
        const auto same = [&](int i) { return same_text_after(std::string_view(stored(i)), std::string_view(k), skip); };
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
        if constexpr (skips) if (t.keys.skip != f.keys.skip) [[unlikely]] {
            // The keys between its own and those of f now belong into t too.
            t.keys.skip = std::min(t.keys.skip, f.keys.skip);
            for (int j = 0; j < t.keys.count + n; ++j) t.keys[j] = prefix_after(text_of(t.items[j]), t.keys.skip);
        }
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
                const item e = last_item(last);
                in.keys.make(i, slot_in(in, last_slot(last), e));
                in.items.make(i, e);
                if constexpr (skips) soften_after(in, h, i);
                return;
            }
            if (++h < height_) i = c.slot[h];
        }
    }

    // ---------------------------------------------------------- growing

    // Child c.slot[h] was split. s separates it from right, its second half.
    VIBES_OUT_OF_LINE
    void add_child(const cursor& c, int h, slot s, item e, handle right) noexcept {
        if (h == height_) {
            const handle top = rest().inners.take();
            inner& in = inner_at(top);
            if constexpr (skips) in.keys.skip = start_;
            in.children[0] = root_;
            set_parent(h, root_, top);
            ++height_;
            set_root(top, height_);
            put_child(top, h, 0, s, e, right);
            return;
        }
        const handle left = c.node[h];
        inner& l = inner_at(left);
        const int i = c.slot[h];
        if (l.keys.count < capacity - 1) return put_child(left, h, i, s, e, right);
        // 31 children: 16 stay, 15 move, and the separator between them goes up.
        constexpr int keep = slots / 2, moved = capacity - keep;
        const handle fresh = rest().inners.take();
        inner& f = inner_at(fresh);
        const slot up = plain_slot(l, keep - 1);
        const item up_item = l.items[keep - 1];
        if constexpr (skips) f.keys.skip = l.keys.skip;
        f.keys.take(0, l.keys, keep, moved - 1);
        f.items.take(0, l.items, keep, moved - 1);
        move_children(f, fresh, 0, l, keep, moved, h);
        f.keys.count = moved - 1;
        l.keys.count = keep - 1;
        l.keys.pad(keep - 1);
        if constexpr (skips) {
            const item before = fence<false>(c, h + 1), after = fence<true>(c, h + 1);
            sharpen(l, before, up_item);
            sharpen(f, up_item, after);
        }
        if (i < keep) put_child(left, h, i, s, e, right);
        else put_child(fresh, h, i - keep, s, e, right);
        add_child(c, h + 1, up, up_item, fresh);
    }
    void put_child(handle n, int h, int i, slot s, item e, handle right) noexcept {
        inner& in = inner_at(n);
        const int count = in.keys.count;
        in.keys.move_up(i, count, 1);
        in.keys.make(i, slot_in(in, s, e));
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
        if constexpr (skips) if (l.keys.skip != r.keys.skip) [[unlikely]] {
            const std::uint32_t skip = std::min(l.keys.skip, r.keys.skip);
            recode(l.keys.skip > skip ? l : r, skip);
        }
        const slot s = slot_in(l, plain_slot(up, i), up.items[i]);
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
            up.keys.make(i, slot_in(up, plain_slot(r, n - 1), r.items[n - 1]));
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
            up.keys.make(i, slot_in(up, plain_slot(l, want - 1), l.items[want - 1]));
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
        start_ = {};
        deep_ = {};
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
    // 0. Without a gap between these members, compilers set them all at once.
    [[no_unique_address]] std::conditional_t<skips, std::uint8_t, std::uint16_t> state_{};
    // Whether a node leaves out more than start_ bytes, and how many bytes at their start all
    // keys have in common, as far as known. That is 0 or at least 8.
    [[no_unique_address]] std::conditional_t<skips, std::uint8_t, absent<6>> deep_{};
    [[no_unique_address]] std::conditional_t<skips, std::uint32_t, absent<7>> start_{};
    [[no_unique_address]] typename Layout::end_type end_ = make_end();
};

} // namespace vibes::detail::bminus
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
