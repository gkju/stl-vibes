#pragma once

#include <vibes/detail/bminus_tree.hpp>

#include <cstdio>
#include <cstdlib>

#include <algorithm>
#include <vector>

#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #__VA_ARGS__); \
            std::abort(); \
        } \
    } while (0)

// The invariants listed in bminus_tree.hpp, checked from outside.
namespace vibes::detail::bminus {

template<class Container>
struct inspect;

template<class Layout>
struct inspect<tree<Layout>> {
    using tree = bminus::tree<Layout>;
    using handle = typename tree::handle;
    using Key = typename Layout::key_type;
    static constexpr handle null = tree::null;
    static inline bool multi = false; // Whether equal keys are allowed.

    template<class Compare>
    static void check(const tree& t, const Compare& comp) {
        CHECK((t.size_ == 0) == (t.root_ == null) && (t.front_ == null) == (t.root_ == null));
        if (t.root_ == null) {
            CHECK(t.height_ == 0);
            return;
        }
        if constexpr (Layout::pinned) CHECK(parent(t, t.root_, t.height_) == t.tag());
        const Key* before = nullptr;
        std::size_t size = 0;
        bool first = true;
        walk(t, comp, t.root_, t.height_, true, before, size, first);
        CHECK(size == t.size_);
    }

private:
    template<class Compare>
    static bool follows(const Compare& comp, const Key& a, const Key& b) { return multi ? !comp(b, a) : comp(a, b); }
    static handle parent(const tree& t, handle n, int h) {
        return h ? t.inners_[n].children[slots - 1] : t.leaves_[n].parent;
    }
    template<class Compare>
    static void walk(const tree& t, const Compare& comp, handle n, int h, bool last, const Key*& before, std::size_t& size, bool& first) {
        const bool root = n == t.root_;
        if (h == 0) {
            const auto& l = t.leaves_[n];
            CHECK(!first || n == t.front_);
            first = false;
            CHECK(l.keys.count >= (root || last ? 1 : tree::leaf_least) && l.keys.count <= tree::leaf_capacity);
            if constexpr (tree::lazy) {
                static std::vector<Key> keys, old; // before can point into the leaf that came earlier.
                old.swap(keys);
                keys.assign(l.keys.at, l.keys.at + l.keys.count);
                const bool sorted = std::is_sorted(keys.begin(), keys.end(), comp);
                CHECK(sorted || !l.keys.sorted);
                std::sort(keys.begin(), keys.end(), comp);
                for (const Key& k : keys) {
                    if (before) CHECK(comp(*before, k));
                    before = &k;
                }
                size += l.keys.count;
                return;
            } else padded(l.keys);
            for (int i = 0; i < l.keys.count; ++i) {
                const Key& k = Layout::key(l, i);
                if (before) CHECK(follows(comp, *before, k));
                before = &k;
                if constexpr (Layout::pinned) CHECK(l.items[i]->home == n);
                if constexpr (Layout::leaf_guide == guide::prefix) CHECK(l.keys[i] == Layout::slot_of(k));
            }
            size += l.keys.count;
            return;
        }
        const auto& in = t.inners_[n];
        CHECK(in.keys.count + 1 >= (root ? 2 : half) && in.keys.count < capacity);
        if constexpr (tree::padded_inner) padded(in.keys);
        for (int i = 0; i <= in.keys.count; ++i) {
            const handle c = in.children[i];
            if constexpr (Layout::pinned) CHECK(parent(t, c, h - 1) == n);
            walk(t, comp, c, h - 1, last && i == in.keys.count, before, size, first);
            if (i == in.keys.count) break;
            // before is now the last key under child i.
            const auto s = in.keys[i], exact = Layout::slot_of(*before);
            if constexpr (Layout::inner_guide == guide::number || Layout::inner_guide == guide::copy) {
                CHECK(!comp(s, *before));
                if constexpr (Layout::pinned) CHECK(!comp(*before, s));
                handle next = in.children[i + 1];
                for (int d = h - 1; d > 0; --d) next = t.inners_[next].children[0];
                for (int j = 0; j < (tree::lazy ? t.leaves_[next].keys.count : 1); ++j) CHECK(follows(comp, s, Layout::key(t.leaves_[next], j)));
            } else {
                CHECK(&Layout::item_key(t, in.items[i]) == before);
                if constexpr (Layout::inner_guide == guide::prefix) CHECK(Layout::pinned || Layout::dir == direction::unknown ? s == exact : Layout::dir == direction::up ? s >= exact : s <= exact);
            }
        }
    }
    template<class Guides>
    static void padded(const Guides& g) {
        if constexpr (requires { g[0] == g[0]; } && (Layout::leaf_guide == guide::number || Layout::leaf_guide == guide::prefix))
            for (int i = g.count; i < capacity; ++i) CHECK(g[i] == padding<std::remove_cvref_t<decltype(g[0])>, Layout::dir>());
    }
};

template<class Container>
struct inspect {
    static void check(const Container& c) {
        using layout = typename Container::layout;
        using checker = inspect<tree<layout>>;
        if constexpr (requires { Container::multi; }) checker::multi = Container::multi;
        checker::check(c.tree_, c.comp_);
    }
};

} // namespace vibes::detail::bminus

template<class C>
void check_tree(const C& c) {
    vibes::detail::bminus::inspect<typename C::core_type>::check(c);
}
