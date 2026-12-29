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

#if defined(__SANITIZE_ADDRESS__)
inline constexpr bool sanitized = true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
inline constexpr bool sanitized = true;
#else
inline constexpr bool sanitized = false;
#endif
#else
inline constexpr bool sanitized = false;
#endif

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
        if (t.small()) return few(t, comp);
        CHECK((t.size_ == 0) == (t.root_ == null) && (t.rest().front == null) == (t.root_ == null));
        CHECK(!t.room_);
        if (t.root_ == null) {
            CHECK(!tree::few::fits && t.height_ == 0);
            return;
        }
        if constexpr (Layout::pinned) CHECK(parent(t, t.root_, t.height_) == t.tag());
        const Key* before = nullptr;
        std::size_t size = 0;
        bool first = true;
        walk(t, comp, t.root_, t.height_, true, before, size, first);
        if constexpr (tree::skips) starts(t, t.root_, t.height_, nullptr, nullptr);
        CHECK(size == t.size_);
    }

private:
    template<class Compare>
    static bool follows(const Compare& comp, const Key& a, const Key& b) { return multi ? !comp(b, a) : comp(a, b); }
    static handle parent(const tree& t, handle n, int h) {
        return h ? t.inner_at(n).children[slots - 1] : tree::above(t.at(n));
    }
    // The small forms.
    template<class Compare>
    static void few(const tree& t, const Compare& comp) requires(!Layout::pinned) {
        CHECK(t.size_ <= t.room_ && (t.nodes_ == nullptr) == (t.room_ == 0) && t.root_ == null && !t.inners_ && !t.rest_);
        for (int i = 0; i < static_cast<int>(t.size_); ++i) {
            const Key& k = t.keys(0)[i];
            if (i) CHECK(comp(t.keys(0)[i - 1], k));
            if constexpr (Layout::prefixed) CHECK(tree::few::slots_of(t.nodes_)[i] == Layout::slot_of(k));
        }
    }
    template<class Compare>
    static void few(const tree& t, const Compare& comp) requires(Layout::pinned) {
        using few = few_layout<Layout>;
        CHECK(t.size_ <= t.room_ && (t.root_ == null) == (t.room_ == 0));
        if (t.root_ == null) return;
        const int n = static_cast<int>(t.size_);
        for (int i = 0; i < n; ++i) {
            const Key& k = Layout::key_of(t.list()[i]);
            if (i) CHECK(follows(comp, Layout::key_of(t.list()[i - 1]), k));
            CHECK(few::find(t.list()[i]->home, t.list()[i]) == t.list() + i);
            if constexpr (Layout::decides) CHECK(!comp(k, few::keys(t.root_, t.room_)[i]) && !comp(few::keys(t.root_, t.room_)[i], k));
            if constexpr (Layout::leaf_guide == guide::prefix) CHECK(few::keys(t.root_, t.room_)[i] == Layout::slot_after(k, t.start_) && shares(k, Layout::key_of(t.list()[0]), t.start_));
        }
        CHECK(static_cast<void*>(t.list()[n]) == t.tag());
        // Cells that were never used hold anything. No iterator can refer to them. The
        // address sanitizer fills new memory with something that is not an element.
        if constexpr (sanitized) for (int i = n + 1; i <= t.room_; ++i) CHECK(!Layout::is_element(t.list()[i]));
        int places = 0;
        for (auto* p = static_cast<free_place*>(t.rest_); p; p = p->next) ++places;
        CHECK(places == t.room_ - n);
        void* b = few::block_before(t.root_);
        // The same goes for these. They needn't be full, as an element can have a place and
        // not be listed yet.
        if constexpr (sanitized) for (int room = few::room_before(t.root_); b; room = few::room_before(b), b = few::block_before(b))
            for (int i = 0; i <= room; ++i) CHECK(!Layout::is_element(few::list(b)[i]));
    }
    template<class Compare>
    static void walk(const tree& t, const Compare& comp, handle n, int h, bool last, const Key*& before, std::size_t& size, bool& first) {
        const bool root = n == t.root_;
        if (h == 0) {
            const auto& l = t.at(n);
            CHECK(!first || n == t.rest().front);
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
                if constexpr (Layout::pinned) CHECK(l.items[i]->home == n && Layout::is_element(l.items[i]));
                if constexpr (Layout::leaf_guide == guide::prefix) {
                    if constexpr (Layout::pinned) CHECK(l.keys[i] == Layout::slot_after(k, l.keys.skip));
                    else CHECK(l.keys[i] == Layout::slot_of(k));
                }
            }
            if constexpr (Layout::pinned) for (int i = l.keys.count; i < slots; ++i) CHECK(!Layout::is_element(l.items[i]));
            size += l.keys.count;
            return;
        }
        const auto& in = t.inner_at(n);
        CHECK(in.keys.count + 1 >= (root ? 2 : half) && in.keys.count < capacity);
        if constexpr (tree::padded_inner) padded(in.keys);
        for (int i = 0; i <= in.keys.count; ++i) {
            const handle c = in.children[i];
            if constexpr (Layout::pinned) CHECK(parent(t, c, h - 1) == n);
            walk(t, comp, c, h - 1, last && i == in.keys.count, before, size, first);
            if (i == in.keys.count) break;
            // before is now the last key under child i.
            const auto s = in.keys[i], exact = [&] {
                if constexpr (tree::skips) return Layout::slot_after(*before, in.keys.skip);
                else return Layout::slot_of(*before);
            }();
            if constexpr (Layout::inner_guide == guide::number || Layout::inner_guide == guide::copy) {
                CHECK(!comp(s, *before));
                if constexpr (Layout::tight) CHECK(!comp(*before, s));
                handle next = in.children[i + 1];
                for (int d = h - 1; d > 0; --d) next = t.inner_at(next).children[0];
                for (int j = 0; j < (tree::lazy ? t.at(next).keys.count : 1); ++j) CHECK(follows(comp, s, Layout::key(t.at(next), j)));
            } else {
                CHECK(&Layout::item_key(t, in.items[i]) == before);
                if constexpr (Layout::inner_guide == guide::prefix) CHECK(Layout::pinned || Layout::dir == direction::unknown ? s == exact : Layout::dir == direction::up ? s >= exact : s <= exact);
            }
        }
    }
    static bool shares(const Key& a, const Key& b, std::size_t n) { return a.size() >= n && b.size() >= n && a.compare(0, n, b, 0, n) == 0; }
    // What nodes leave out is the same in all keys that belong below them.
    static void starts(const tree& t, handle n, int h, const Key* from, const Key* to) {
        const Key& any = Layout::key(t.at(t.rest().front), 0);
        const std::size_t skip = h ? t.inner_at(n).keys.skip : t.at(n).keys.skip;
        CHECK(skip >= t.start_ && (skip == t.start_ || t.deep_));
        if (from && to) CHECK(shares(*from, *to, skip));
        else CHECK(skip == t.start_);
        if (h == 0) {
            for (int i = 0; i < t.at(n).keys.count; ++i) CHECK(shares(Layout::key(t.at(n), i), any, t.start_));
            return;
        }
        const auto& in = t.inner_at(n);
        for (int i = 0; i <= in.keys.count; ++i)
            starts(t, in.children[i], h - 1, i ? &Layout::key_of(in.items[i - 1]) : from, i < in.keys.count ? &Layout::key_of(in.items[i]) : to);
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
