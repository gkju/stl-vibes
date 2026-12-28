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
// - Layout::pinned: separator i equals the last key under child i, every node
//   knows its parent, and the parent of the root is the tree, with bit 0 set.
//   Otherwise erasing may leave a separator too high.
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
    tree(tree&& o) noexcept { *this = std::move(o); }
    tree& operator=(tree&& o) noexcept {
        leaves_ = o.leaves_;
        inners_ = o.inners_;
        root_ = o.root_;
        front_ = o.front_;
        height_ = o.height_;
        size_ = o.size_;
        o.forget();
        if (root_ != null) set_root(root_, height_);
        return *this;
    }

    bool empty() const noexcept { return size_ == 0; }
    std::size_t size() const noexcept { return size_; }
    leaf& at(handle i) noexcept { return leaves_[i]; }
    const leaf& at(handle i) const noexcept { return leaves_[i]; }
    const Key& key(const cursor& c) const noexcept { return Layout::key(leaves_[c.leaf], c.pos); }

    // --------------------------------------------------------- searching

#if VIBES_BMINUS_AVX512
    // Keys for which "equal" needs no rank in the leaf. Not floats, as -0.0 == 0.0.
    static constexpr bool exact = inner_guide == guide::number && Layout::leaf_guide == guide::number
        && std::is_integral_v<Key> && (sizeof(Key) == 4 || sizeof(Key) == 8);
#else
    static constexpr bool exact = false;
#endif
    // lookup() for them. The tree is not empty.
    handle lookup_exact(const Key& k, int& pos) const requires(exact && !lazy) {
        handle n = root_;
        for (int h = height_; h-- > 0;) n = inners_[n].children[rank_number<false>(inners_[n].keys, k)];
        const auto& keys = leaves_[n].keys;
        const std::uint32_t mask = matching_cells(keys.at, keys.count, k);
        pos = std::countr_zero(mask);
        return mask ? n : null;
    }
    // How many of these keys are in the tree. 16 searches go down side by side, so
    // that they wait for the memory at the same time.
    template<class Compare>
    std::size_t count_present(std::span<const Key> keys, const Compare& comp) const {
        if (root_ == null) return 0;
        std::size_t total = 0;
        if constexpr (exact) {
            constexpr int batch = 16;
            handle nodes[batch];
            for (; keys.size() >= batch && height_ > 0; keys = keys.subspan(batch)) {
                std::fill_n(nodes, batch, root_);
                for (int h = height_; h-- > 0;) {
                    for (int i = 0; i < batch; ++i) {
                        const inner& in = inners_[nodes[i]];
                        nodes[i] = in.children[rank_number<false>(in.keys, keys[i])];
                        const Key* next = h ? inners_[nodes[i]].keys.at : leaves_[nodes[i]].keys.at;
                        const int cells = h ? slots : leaf_capacity + 1;
                        for (int j = 0; j < cells; j += 64 / static_cast<int>(sizeof(Key))) __builtin_prefetch(next + j);
                    }
                }
                for (int i = 0; i < batch; ++i) {
                    const leaf& l = leaves_[nodes[i]];
                    if constexpr (lazy) total += Layout::find(l, keys[i]) >= 0;
                    else total += matching_cells(l.keys.at, l.keys.count, keys[i]) != 0;
                }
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
        const auto code = code_of(q);
        walk_down<Inclusive>(c, q, code, comp);
        c.pos = rank_leaf<Inclusive>(c.leaf, q, code, comp);
    }
    // From where seek<false> ended to where seek<true> would.
    template<class Q, class Compare>
    void seek_after(cursor& c, const Q& q, const Compare& comp) const {
        c.pos = rank_leaf<true>(c.leaf, q, code_of(q), comp);
        if (c.pos == leaves_[c.leaf].keys.count) seek<true>(c, q, comp); // Equal keys may go on in the next leaf.
    }
    // seek() for a key that was at c before the tree changed. Looks only at the
    // old place and the rest of its leaf, and returns false if they cannot tell.
    // c may be left over from any earlier state of the tree, or of another one.
    template<bool Inclusive, class Compare>
    bool seek_nearby(cursor& c, const Key& k, const Compare& comp) const requires(!pinned) {
        if (height_ == 0 || !leaves_.holds(c.leaf)) return false; // With one leaf, seek() is as short.
        const leaf& l = leaves_[c.leaf];
        const auto same = [&](int p) { return holds(c.leaf, p, k, code_of(k), comp); };
        if (same(c.pos) && !comp(Layout::key(l, c.pos), k)) c.pos += Inclusive;
        else {
            c.pos = rank_leaf<Inclusive>(c.leaf, k, code_of(k), comp);
            // Before all of this leaf, k may belong to the one before it.
            if (c.pos == 0 && (Inclusive || !same(0))) return false;
        }
        return c.pos < l.keys.count; // Otherwise the answer is in another leaf.
    }
    // To k, or to where insert() wants it. The path is complete unless the set is empty.
    template<class Compare>
    bool locate(cursor& c, const Key& k, const Compare& comp) const {
        c.leaf = null;
        c.pos = 0;
        if (root_ == null) return false;
        const auto code = code_of(k);
        walk_down<false>(c, k, code, comp);
        if constexpr (lazy) {
            const leaf& l = leaves_[c.leaf];
            c.pos = Layout::find(l, k);
            if (c.pos >= 0) return true;
            c.pos = full(c.leaf) ? rank_leaf<false>(c.leaf, k, code, comp) : l.keys.count;
            return false;
        } else return find_in_leaf<true>(c.leaf, k, code, comp, c.pos);
    }
    // The same without keeping the path. Returns the leaf, or null on a miss.
    template<class Compare>
    handle lookup(const Key& k, const Compare& comp, int& pos) const {
        if (root_ == null) return null;
        if constexpr (exact && !lazy) return lookup_exact(k, pos);
        const auto code = code_of(k);
        handle n = root_;
        for (int h = height_; h-- > 0;) {
            const inner& in = inners_[n];
            n = in.children[rank<inner_guide, false>(in.keys, k, code, comp, [&](int s) -> const Key& { return separator(in, s); })];
        }
        if constexpr (lazy) return (pos = Layout::find(leaves_[n], k)) >= 0 ? n : null;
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
        t.height = leaves_.holds(t.node) ? 0 : -1;
        fetch(t);
    }
    // Whether the guess holds, which the leaf itself can tell: it has k, or keys on both
    // sides of it. pos is where k is, or -1. A leaf that was given back has no keys.
    bool settles(const hint& t, const Key& k, int& pos) const noexcept requires(lazy) {
        if (t.height != 0) return false;
        const leaf& l = leaves_[t.node];
        pos = Layout::find(l, k);
        if (pos >= 0) return true;
        const int before = Layout::template rank<false>(l, k);
        return before > 0 && before < l.keys.count;
    }
    // Add or remove in one leaf, for which the caller has checked that no other changes.
    template<class Fill>
    void insert_here(handle i, Fill fill) noexcept requires(lazy) {
        leaf& l = leaves_[i];
        fill(l, l.keys.count);
        ++l.keys.count;
        ++size_;
    }
    bool can_erase_here(handle i) const noexcept requires(lazy) { return leaves_[i].keys.count > leaf_least; }
    void erase_here(handle i, int p) noexcept requires(lazy) {
        leaf& l = leaves_[i];
        Layout::close(l, p, 1);
        --l.keys.count;
        --size_;
    }

    // ------------------------------------------------- moving a cursor

    bool first(cursor& c) const noexcept {
        c.leaf = null;
        c.pos = 0;
        if (root_ == null) return false;
        down<false>(c, height_, root_);
        return true;
    }
    bool last(cursor& c) const noexcept {
        c.leaf = null;
        c.pos = 0;
        if (root_ == null) return false;
        down<true>(c, height_, root_);
        c.pos = leaves_[c.leaf].keys.count - 1;
        return true;
    }
    // To the first element of the next leaf, or past the end.
    bool next_leaf(cursor& c) const noexcept {
        int h = 0;
        while (h < height_ && c.slot[h] == inners_[c.node[h]].keys.count) ++h;
        c.pos = 0;
        if (h == height_ || h == max_height) { // The second is for the compiler's benefit.
            c.leaf = null;
            return false;
        }
        ++c.slot[h];
        down<false>(c, h, inners_[c.node[h]].children[c.slot[h]]);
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
        down<true>(c, h, inners_[c.node[h]].children[c.slot[h]]);
        c.pos = leaves_[c.leaf].keys.count - 1;
    }
    // Turn a position one past the end of a leaf into a real one.
    void settle(cursor& c) const noexcept {
        if (c.leaf != null && c.pos == leaves_[c.leaf].keys.count) next_leaf(c);
    }
    bool in_last_leaf(const cursor& c) const noexcept {
        for (int h = 0; h < height_; ++h) if (c.slot[h] != inners_[c.node[h]].keys.count) return false;
        return true;
    }
    // Rebuild the path from the leaf upwards. Needs parents, not comparisons.
    void climb(cursor& c) const noexcept requires(pinned) {
        if (c.leaf == null) return;
        handle child = c.leaf, parent = leaves_[child].parent;
        for (int h = 0; h < height_; ++h) {
            const inner& in = inners_[parent];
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
        else if (c.leaf != null) {
            const leaf& l = leaves_[c.leaf];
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
        void* up = l->parent;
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
    static bool tagged(void* p) noexcept { return reinterpret_cast<std::uintptr_t>(p) & 1; }
    static const tree* untag(void* p) noexcept { return reinterpret_cast<const tree*>(reinterpret_cast<std::uintptr_t>(p) - 1); }
    void* tag() const noexcept { return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(this) + 1); }
    handle front() const noexcept { return front_; }

    // Call f(leaf, begin, end) for each leaf in [from, to). Both are settled.
    template<class F>
    void each_leaf(cursor from, const cursor& to, F f) const {
        while (from.leaf != to.leaf) {
            if (!f(from.leaf, from.pos, leaves_[from.leaf].keys.count)) return;
            next_leaf(from);
        }
        if (from.leaf != null) f(from.leaf, from.pos, to.pos);
    }

    // --------------------------------------------------------- inserting

    bool full(handle l) const noexcept { return leaves_[l].keys.count == leaf_capacity; }

    // Reserve all memory that insert(c) could need. Only this can throw.
    template<class Allocator>
    void prepare(const Allocator& alloc, const cursor& c) {
        if (root_ == null) return leaves_.reserve(alloc, 1);
        if (!full(c.leaf)) [[likely]] return;
        leaves_.reserve(alloc, 1);
        int h = 0;
        while (h < height_ && inners_[c.node[h]].keys.count == capacity - 1) ++h;
        const int inners = h + (h == height_);
        if (inners) inners_.reserve(alloc, static_cast<index>(inners));
    }

    // Add an element at c. fill(leaf, pos, handle) writes it into a free place.
    // Returns whether the path in c still holds. Leaf and position always do.
    template<class Fill>
    bool insert(cursor& c, Fill fill) noexcept {
        ++size_;
        if (root_ == null) {
            front_ = c.leaf = leaves_.take();
            set_root(front_, 0);
            c.pos = 0;
            fill(leaves_[root_], 0, root_);
            leaves_[root_].keys.count = 1;
            return true;
        }
        const auto add = [&](handle i, int p) {
            leaf& l = leaves_[i];
            Layout::open(l, p);
            fill(l, p, i);
            ++l.keys.count;
            c.leaf = i;
            c.pos = p;
        };
        if (!full(c.leaf)) [[likely]] {
            add(c.leaf, c.pos);
            return true;
        }
        // Halve the leaf, except that ascending input leaves full leaves behind.
        const handle left = c.leaf, right = leaves_.take();
        const bool ascending = c.pos == leaf_capacity && in_last_leaf(c);
        constexpr int middle = (leaf_capacity + 1) / 2;
        const bool goes_left = c.pos < middle;
        const int keep = ascending ? leaf_capacity : goes_left ? middle - 1 : middle;
        shift(right, 0, left, keep, leaf_capacity - keep);
        if (goes_left) add(left, c.pos);
        else add(right, c.pos - keep);
        // What pointed at the old leaf as the last one below it now means the right half.
        if constexpr (Layout::items_are_leaves) set_separator(c, 0, c.slot[0], right);
        add_child(c, 0, last_slot(left), last_item(left), right);
        return false;
    }

    // ----------------------------------------------------------- erasing

    // Whether erasing n elements at c changes nothing but its leaf, so that c
    // does not need a path.
    bool stays_local(const cursor& c, int n) const noexcept {
        const int count = leaves_[c.leaf].keys.count;
        return height_ == 0 || (count - n >= leaf_least && !(pinned && c.pos + n == count));
    }
    // Close the gap that n destroyed elements left at c, which then refers to
    // the element after them. Returns whether the path in c still holds.
    bool erase(cursor& c, int n) noexcept {
        size_ -= static_cast<std::size_t>(n);
        leaf& l = leaves_[c.leaf];
        const int count = l.keys.count - n;
        Layout::close(l, c.pos, n);
        l.keys.count = static_cast<std::uint8_t>(count);
        l.keys.pad(count, n);
        if (height_ == 0) {
            if (count == 0) {
                leaves_.give(root_);
                root_ = front_ = c.leaf = null;
            }
            return true;
        }
        if (count >= leaf_least) [[likely]] {
            if constexpr (pinned) if (c.pos == count) set_separator(c, 0, c.slot[0], c.leaf);
            return true;
        }
        balance_leaf(c);
        return false;
    }

    // ------------------------------------------------------- whole trees

    // Become a copy. This tree is empty and its nodes hold plain data.
    template<class Allocator>
    void copy(const Allocator& alloc, const tree& o) requires(!pinned) {
        leaves_.copy(alloc, o.leaves_);
        inners_.copy(alloc, o.inners_);
        root_ = o.root_;
        front_ = o.front_;
        height_ = o.height_;
        size_ = o.size_;
    }
    // Return all memory. The elements are already destroyed.
    template<class Allocator>
    void release(const Allocator& alloc) noexcept {
        leaves_.release(alloc);
        inners_.release(alloc);
        forget();
    }

    // The end of a pinned container. It refers to the tree, not the last leaf.
    auto* end_link() const noexcept requires(pinned) { return const_cast<typename Layout::end_type*>(&end_); }

private:
    template<class> friend struct inspect; // Defined by the tests.

    // -------------------------------------------------- inside one node

    template<class Q>
    static constexpr bool coded = Layout::leaf_guide == guide::number ? std::is_same_v<Q, Key>
        : Layout::leaf_guide == guide::prefix && (std::is_same_v<Q, Key> || std::is_convertible_v<const Q&, std::string_view>);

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
            if ((pinned || !Separators || prefix_of(there) == code) && same_text(there, std::string_view(q))) return lo + Inclusive;
            return rank_ties<Inclusive>(g, lo, q, code, comp, stored);
        }
        else if constexpr (G == guide::number || G == guide::copy) return rank_compare<Inclusive>(0, g.count, q, comp, [&](int i) -> const Key& { return g[i]; });
        else return rank_compare<Inclusive>(0, g.count, q, comp, stored);
    }
    // Among texts whose first 8 bytes are those of q. Kept out of line, because
    // the first of them is mostly q itself and there is no need to come here.
    template<bool Inclusive, class Guides, class Q, class Compare, class At>
    [[gnu::noinline]] static int rank_ties(const Guides& g, int lo, const Q& q, std::uint64_t code, const Compare& comp, At stored) {
        return rank_compare<Inclusive>(lo, rank_number<true>(g, code), q, comp, stored);
    }
    template<class Guides, class Code>
    static bool tie(const Guides& g, int i, const Code& code) noexcept { return i < g.count && g[i] == code; }
    template<bool Inclusive, class Q, class Code, class Compare>
    void walk_down(cursor& c, const Q& q, const Code& code, const Compare& comp) const {
        handle n = root_;
        for (int h = height_; h-- > 0;) {
            const inner& in = inners_[n];
            const int i = rank<inner_guide, Inclusive>(in.keys, q, code, comp, [&](int s) -> const Key& { return separator(in, s); });
            c.node[h] = n;
            c.slot[h] = static_cast<std::uint8_t>(i);
            n = in.children[i];
        }
        c.leaf = n;
    }
    template<bool Inclusive, class Q, class Code, class Compare>
    int rank_leaf(handle n, const Q& q, const Code& code, const Compare& comp) const {
        const leaf& l = leaves_[n];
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
        const leaf& l = leaves_[n];
        if constexpr (Layout::leaf_guide == guide::prefix) {
            p = rank_prefix(l.keys, code);
            if (!tie(l.keys, p, code)) return false;
            if (same_text(std::string_view(Layout::key(l, p)), std::string_view(k))) return true;
            if (!Place && !tie(l.keys, p + 1, code)) return false;
            const int i = find_tie<Place>(l, p, k, code, comp);
            p = i < 0 ? ~i : i;
            return i >= 0;
        } else {
            p = rank_leaf<false>(n, k, code, comp);
            return holds(n, p, k, code, comp);
        }
    }
    // The rest of find_in_leaf() for a text whose first 8 bytes are those of the
    // one at lo, but which is another. Returns its place, or if k is not there ~place,
    // which means nothing without Place.
    // Out of line, because this is rare unless all keys start the same.
    template<bool Place, class Compare>
    [[gnu::noinline]] static int find_tie(const leaf& l, int lo, const Key& k, std::uint64_t code, const Compare& comp) {
        constexpr int few = 4; // Up to here, asking whether each is the same beats searching.
        const auto same = [&](int i) { return same_text(std::string_view(Layout::key(l, i)), std::string_view(k)); };
        int end = lo + 1;
        const bool many = tie(l.keys, lo + few, code);
        if (many) end = rank_number<true>(l.keys, code);
        else for (; tie(l.keys, end, code); ++end) if (same(end)) return end;
        if (!Place && !many) return -1;
        const int p = rank_compare<false>(lo, end, k, comp, [&](int i) -> const Key& { return Layout::key(l, i); });
        return many && p < end && same(p) ? p : ~p;
    }
    template<class Code, class Compare>
    bool holds(handle n, int p, const Key& k, const Code& code, const Compare& comp) const {
        const leaf& l = leaves_[n];
        if (p >= l.keys.count) return false;
        if constexpr (Layout::leaf_guide == guide::number) return l.keys[p] == code;
        else {
            if constexpr (Layout::leaf_guide == guide::prefix) if (l.keys[p] != code) return false;
            return !comp(k, Layout::key(l, p));
        }
    }

    template<class Compare>
    index child_for(index n, const Key& k, const Compare& comp) const noexcept requires(lazy) {
        const inner& in = inners_[n];
        return in.children[rank<inner_guide, false>(in.keys, k, code_of(k), comp, [&](int s) -> const Key& { return in.keys[s]; })];
    }
    void fetch(const hint& t) const noexcept requires(lazy) {
        const auto lines = [](const void* p, std::size_t bytes) {
            for (std::size_t i = 0; i < bytes; i += 64) __builtin_prefetch(static_cast<const char*>(p) + i);
        };
        if (t.height == 1) lines(&inners_[t.node], sizeof(inner));
        else if (t.height == 0) lines(&leaves_[t.node].keys, sizeof(leaves_[t.node].keys));
    }

    const Key& separator(const inner& in, int i) const noexcept {
        if constexpr (std::is_same_v<item, none>) return in.keys[i];
        else return Layout::item_key(*this, in.items[i]);
    }
    slot last_slot(handle i) const noexcept { return Layout::slot_of(Layout::key(leaves_[i], leaves_[i].keys.count - 1)); }
    item last_item(handle i) const noexcept { return Layout::last_item(leaves_[i], i); }

    template<bool Last>
    void down(cursor& c, int h, handle n) const noexcept {
        while (h-- > 0) {
            const inner& in = inners_[n];
            const int i = Last ? in.keys.count : 0;
            c.node[h] = n;
            c.slot[h] = static_cast<std::uint8_t>(i);
            n = in.children[i];
        }
        if constexpr (lazy) Layout::order(leaves_[n]);
        c.leaf = n;
        c.pos = 0;
    }

    // Move n elements from the end or the start of one leaf into another that
    // has room at p, and set both counts.
    void shift(handle to, int p, handle from, int i, int n) noexcept {
        leaf &t = leaves_[to], &f = leaves_[from];
        Layout::move(t, p, f, i, n, to);
        if (i == 0) Layout::close(f, 0, n);
        t.keys.count = static_cast<std::uint8_t>(t.keys.count + n);
        f.keys.count = static_cast<std::uint8_t>(f.keys.count - n);
        f.keys.pad(f.keys.count);
    }

    void set_parent(int level, handle child, handle parent) noexcept {
        if constexpr (pinned) {
            if (level == 0) leaves_[child].parent = parent;
            else inners_[child].children[slots - 1] = parent;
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
            inner& in = inners_[c.node[h]];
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
    void add_child(const cursor& c, int h, slot s, item e, handle right) noexcept {
        if (h == height_) {
            const handle top = inners_.take();
            inner& in = inners_[top];
            in.children[0] = root_;
            set_parent(h, root_, top);
            ++height_;
            set_root(top, height_);
            put_child(top, h, 0, s, e, right);
            return;
        }
        const handle left = c.node[h];
        inner& l = inners_[left];
        const int i = c.slot[h];
        if (l.keys.count < capacity - 1) return put_child(left, h, i, s, e, right);
        // 31 children: 16 stay, 15 move, and the separator between them goes up.
        constexpr int keep = slots / 2, moved = capacity - keep;
        const handle fresh = inners_.take();
        inner& f = inners_[fresh];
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
        add_child(c, h + 1, up, up_item, fresh);
    }
    void put_child(handle n, int h, int i, slot s, item e, handle right) noexcept {
        inner& in = inners_[n];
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
    void balance_leaf(cursor& c) noexcept {
        inner& in = inners_[c.node[0]];
        const int i = c.slot[0] < in.keys.count ? c.slot[0] : c.slot[0] - 1;
        const handle left = in.children[i], right = in.children[i + 1];
        if constexpr (lazy) {
            Layout::order(leaves_[left]);
            Layout::order(leaves_[right]);
        }
        const int a = leaves_[left].keys.count, b = leaves_[right].keys.count;
        if (a + b <= leaf_capacity) {
            shift(left, a, right, 0, b);
            leaves_.give(right);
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
            Layout::open(leaves_[right], 0, n);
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
    void balance_inner(const cursor& c, int h) noexcept {
        const handle low = c.node[h - 1];
        inner& in = inners_[low];
        if (h == height_) {
            if (in.keys.count == 0) {
                --height_;
                set_root(in.children[0], height_);
                inners_.give(low);
            }
            return;
        }
        if (in.keys.count + 1 >= half) return;
        inner& up = inners_[c.node[h]];
        const int i = c.slot[h] < up.keys.count ? c.slot[h] : c.slot[h] - 1;
        const handle left = up.children[i], right = up.children[i + 1];
        inner &l = inners_[left], &r = inners_[right];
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
            inners_.give(right);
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

    auto make_end() const noexcept {
        if constexpr (pinned) return typename Layout::end_type{tag()};
        else return none{};
    }
    void forget() noexcept {
        leaves_ = {};
        inners_ = {};
        root_ = front_ = null;
        height_ = 0;
        size_ = 0;
    }

    template<class N> using store = std::conditional_t<pinned, node_pool<N>, node_array<N>>;

    store<leaf> leaves_;
    store<inner> inners_;
    handle root_ = null, front_ = null; // front_ is the first leaf.
    int height_ = 0; // Levels of inner nodes.
    std::size_t size_ = 0;
    [[no_unique_address]] typename Layout::end_type end_ = make_end();
};

} // namespace vibes::detail::bminus
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
