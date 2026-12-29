#pragma once

#include "../distribution.hpp"
#include "bit_tree.hpp"
#include "failure.hpp"
#include "rest_tree.hpp"

// Whole numbers that fill a good part of a range: one bit for each number in a window,
// and in maps one place for its value. Keys outside the window are in rest_. The
// window moves and grows as long as the memory stays within a limit per key, so
// a few keys far away, or keys that are not dense at all, end up in the tree.
namespace vibes::detail {

template<class Key, class Dist> struct window_for;
template<class Key, auto... V>
struct window_for<Key, dist::dense<V...>> { using type = dist::dense<V...>; };

template<class Key, class Mapped, class Dist, class Compare, class Allocator>
class dense_core {
public:
    using code = order_bits<Key, Compare>;
    using bits = typename code::bits;
    static constexpr bool is_map = !std::is_same_v<Mapped, bminus::none>;
    static constexpr bool all_plain = bminus::plain<Mapped>;

private:
    using given = typename window_for<Key, Dist>::type;
    using rest = rest_tree<bits, Mapped, Allocator>;
    static constexpr std::size_t value_align = std::max<std::size_t>(64, alignof(Mapped));
    using block = bminus::raw_block<value_align>;
    // Places in the window for each key, at most. A set then needs 8 bytes a key.
    static constexpr std::size_t sparsest = is_map ? 4 : 64;
    static constexpr std::size_t least = is_map ? 16 : 512;

    bit_tree here_;
    Mapped* values_ = nullptr;
    bits low_ = 0;
    std::size_t inside_ = 0;
    std::size_t next_try_ = 32; // Look for a better window when rest_ has this many keys.
    block block_;
    rest rest_;
    [[no_unique_address]] Allocator alloc_;

    std::size_t offset(bits k) const noexcept { return static_cast<std::size_t>(static_cast<bits>(k - low_)); }

public:
    dense_core() = default;
    explicit dense_core(const Allocator& alloc) : rest_(alloc), alloc_(alloc) {}
    dense_core(const dense_core&) = delete;
    ~dense_core() { clear(); }

    const Allocator& allocator() const noexcept { return alloc_; }
    std::size_t size() const noexcept { return inside_ + rest_.size(); }
    std::size_t outside() const noexcept { return rest_.size(); }
    std::size_t buckets() const noexcept { return here_.places(); }

    // Numbers below the window wrap around to offsets behind it.
    bool contains(bits k) const {
        const std::size_t o = offset(k);
        if (o < here_.places()) [[likely]] return here_.test(o);
        return !rest_.empty() && rest_.contains(k);
    }
    spot find(bits k) const {
        const std::size_t o = offset(k);
        if (o < here_.places()) [[likely]] return here_.test(o) ? spot{o} : spot{};
        return rest_.empty() ? spot{} : in_rest(rest_.find(k));
    }
    template<bool Inclusive>
    spot bound(bits k) const {
        const std::size_t o = offset(k);
        if (o < here_.places()) [[likely]] {
            const std::size_t i = here_.next(o + Inclusive);
            return i != bit_tree::none ? spot{i} : above();
        }
        if (k < low_ || !here_.places()) return below(rest_.template bound<Inclusive>(k));
        return in_rest(rest_.template bound<Inclusive>(k));
    }
    spot first() const { return below(rest_.first()); }
    [[gnu::always_inline]] spot next(const spot& s) const {
        if (s.leaf == bminus::nowhere) if (const std::size_t i = here_.near(s.where + 1); i != bit_tree::none) [[likely]] return spot{i};
        return next_far(s);
    }
    [[gnu::noinline]] spot next_far(const spot& s) const {
        if (s.leaf == bminus::nowhere) {
            const std::size_t i = here_.next(s.where + 1);
            return i != bit_tree::none ? spot{i} : above();
        }
        const auto p = rest_.next({s.leaf, s.pos});
        return rest_.key({s.leaf, s.pos}) < low_ ? below(p) : in_rest(p);
    }
    spot before(bits k) const {
        const std::size_t o = offset(k);
        if (o < here_.places()) {
            const std::size_t i = here_.previous(o);
            return i != bit_tree::none ? spot{i} : in_rest(rest_.before(low_));
        }
        const auto p = rest_.before(k);
        return k < low_ ? in_rest(p) : behind(p);
    }
    spot last() const { return behind(rest_.last()); }

    bits key(const spot& s) const noexcept { return s.leaf == bminus::nowhere ? static_cast<bits>(low_ + static_cast<bits>(s.where)) : rest_.key({s.leaf, s.pos}); }
    Mapped& value(const spot& s) const noexcept requires is_map {
        return s.leaf == bminus::nowhere ? values_[s.where] : *rest_.value({s.leaf, s.pos});
    }

    template<class F>
    void walk(const spot& s, const bits* hi, F f) const {
        if (s.at_end()) return;
        std::size_t from = s.where;
        if (s.leaf != bminus::nowhere) {
            const bits k = rest_.key({s.leaf, s.pos});
            const bool under = k < low_;
            if (!walk_rest(k, hi, under, f)) return;
            if (!under) return;
            from = 0;
        }
        const std::size_t places = here_.places();
        std::size_t to = places;
        if (hi && *hi < low_) return;
        if (hi && offset(*hi) < places) to = offset(*hi);
        // Word by word, with an unfinished word at both ends.
        for (std::size_t w = from / 64; w * 64 < to; ++w) {
            std::uint64_t word = here_.low_word(w);
            if (w == from / 64) word &= ~std::uint64_t{0} << (from % 64);
            if (to - w * 64 < 64) word &= (std::uint64_t{1} << (to - w * 64)) - 1;
            if (!word) { // Skip to the next word that has a key.
                const std::size_t i = here_.next(std::max((w + 1) * 64, from));
                if (i == bit_tree::none) break;
                w = i / 64 - 1;
                continue;
            }
            for (; word; word &= word - 1) {
                const std::size_t i = w * 64 + static_cast<std::size_t>(std::countr_zero(word));
                if (!call(f, static_cast<bits>(low_ + static_cast<bits>(i)), i)) return;
            }
        }
        if (to < places) return;
        if (const spot a = above(); !a.at_end()) walk_rest(rest_.key({a.leaf, a.pos}), hi, false, f);
    }

    template<class... Args>
    std::pair<spot, bool> add(bits k, Args&&... args) {
        const std::size_t o = offset(k);
        if (o >= here_.places()) [[unlikely]] return add_outside(k, std::forward<Args>(args)...);
        if constexpr (is_map) {
            if (here_.test(o)) return {spot{o}, false};
            ::new (static_cast<void*>(values_ + o)) Mapped(std::forward<Args>(args)...);
        }
        const bool added = here_.set(o);
        inside_ += added;
        return {spot{o}, added};
    }
    bool remove(bits k) {
        const std::size_t o = offset(k);
        if (o >= here_.places()) [[unlikely]] return rest_.erase(k);
        if (!here_.reset(o)) return false;
        if constexpr (is_map) std::destroy_at(values_ + o);
        --inside_;
        return true;
    }
    void reserve(std::size_t) {}

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<Mapped>)
            for (std::size_t i = here_.next(0); i != bit_tree::none; i = here_.next(i + 1)) std::destroy_at(values_ + i);
        rest_.clear();
        drop_window();
    }
    void copy(const dense_core& o) {
        if (o.here_.places()) make_window(o.low_, o.here_.places());
        o.walk_window([&](bits k, auto&... value) { add(k, std::as_const(value)...); });
        rest_ = o.rest_;
        next_try_ = o.next_try_;
    }
    void steal(dense_core& o) noexcept {
        drop_window();
        rest_ = std::move(o.rest_);
        here_ = std::exchange(o.here_, bit_tree());
        values_ = std::exchange(o.values_, nullptr);
        low_ = std::exchange(o.low_, bits{0});
        inside_ = std::exchange(o.inside_, 0);
        next_try_ = std::exchange(o.next_try_, 32);
        block_ = std::exchange(o.block_, block());
    }
    void set_allocator(const Allocator& alloc) {
        drop_window();
        std::destroy_at(&rest_);
        std::construct_at(&rest_, alloc);
        alloc_ = alloc;
    }

    bool valid() const {
        std::size_t inside = 0;
        for (std::size_t i = here_.next(0); i != bit_tree::none; i = here_.next(i + 1)) ++inside;
        for (auto c = rest_.start(); c.leaf != bminus::nowhere; rest_.step(c)) if (offset(rest_.key({c.leaf, c.pos})) < here_.places()) return false;
        return inside == inside_;
    }

private:
    template<class F>
    bool call(F& f, bits k, std::size_t i) const {
        const auto go = [&]() -> decltype(auto) { if constexpr (is_map) return f(k, values_[i]); else return f(k); };
        if constexpr (std::is_same_v<decltype(go()), bool>) return go();
        else { go(); return true; }
    }
    template<class F>
    void walk_window(F f) const { for (std::size_t i = here_.next(0); i != bit_tree::none; i = here_.next(i + 1)) call(f, static_cast<bits>(low_ + static_cast<bits>(i)), i); }
    // The part of rest_ on one side of the window, from k on.
    template<class F>
    bool walk_rest(bits k, const bits* hi, bool under, F& f) const {
        for (auto c = rest_.start(k); c.leaf != bminus::nowhere; rest_.step(c)) {
            const typename rest::place p{c.leaf, c.pos};
            const bits at = rest_.key(p);
            if (under && at > low_) return true;
            if (hi && at >= *hi) return false;
            const auto go = [&]() -> decltype(auto) { if constexpr (is_map) return f(at, *rest_.value(p)); else return f(at); };
            if constexpr (std::is_same_v<decltype(go()), bool>) { if (!go()) return false; }
            else go();
        }
        return true;
    }

    static spot in_rest(typename rest::place p) { return p ? spot{0, p.pos, p.leaf} : spot{}; }
    // The first key behind the window.
    spot above() const { return rest_.empty() ? spot{} : in_rest(rest_.template bound<false>(low_)); }
    // p, unless the window comes first.
    spot below(typename rest::place p) const {
        if (p && rest_.key(p) < low_) return in_rest(p);
        const std::size_t i = here_.next(0);
        return i != bit_tree::none ? spot{i} : in_rest(p);
    }
    // p, unless the window comes after it.
    spot behind(typename rest::place p) const {
        if (p && rest_.key(p) > low_) return in_rest(p);
        const std::size_t i = here_.previous(here_.places());
        return i != bit_tree::none ? spot{i} : in_rest(p);
    }

    template<class... Args>
    [[gnu::noinline]] std::pair<spot, bool> add_outside(bits k, Args&&... args) {
        const auto [p, added] = rest_.insert(k, std::forward<Args>(args)...);
        // The window only saves time, so k stays in rest_ if there is no memory for it.
        VIBES_TRY { if (added && move_window(k)) return {find(k), true}; }
        VIBES_CATCH(...) {}
        return {in_rest(p), added};
    }
    void drop_window() noexcept {
        here_.release(alloc_);
        block_.deallocate(alloc_);
        values_ = nullptr;
        low_ = 0;
        inside_ = 0;
        next_try_ = 32;
    }
    void make_window(bits low, std::size_t places) {
        if (places == 0 || places > std::numeric_limits<std::size_t>::max() / 2 / std::max<std::size_t>(1, sizeof(Mapped))) ::vibes::detail::fail<std::length_error>("vibes: too wide a range");
        here_.allocate(alloc_, places);
        if constexpr (is_map) {
            block_ = block::allocate(alloc_, places * sizeof(Mapped));
            values_ = reinterpret_cast<Mapped*>(block_.aligned());
        }
        low_ = low;
    }
    // k has just gone to rest_. Make the window larger if k is near it, and look for a
    // better one if many keys are outside. Returns whether anything moved.
    bool move_window(bits k) {
        const std::size_t n = size(), allowed = std::max(least, n * sparsest);
        // Some slack, so that a window at the limit does not grow a little at a time.
        const auto fits = [&](bits lo, bits hi) { return hi - lo < allowed - allowed / 5; };
        const auto spare = [&](bits lo, bits hi) { return std::min(allowed, 2 * static_cast<std::size_t>(hi - lo)) - static_cast<std::size_t>(hi - lo); };
        if (n == 1) {
            bits lo = k, hi = k;
            if constexpr (given::known) {
                const bits a = code::to(key_from<Key>(given::lo, false)), b = code::to(key_from<Key>(given::hi, true));
                if (k >= std::min(a, b) && k <= std::max(a, b)) { lo = std::min(a, b); hi = std::max(a, b); }
            }
            replace(lo, hi, lo == hi ? least - 1 : 0, 0);
            return true;
        }
        if (here_.places()) {
            const bits lo = std::min(k, low_), hi = std::max(k, static_cast<bits>(low_ + static_cast<bits>(here_.places() - 1)));
            if (fits(lo, hi)) {
                replace(lo, hi, k == hi ? spare(lo, hi) : 0, k == hi ? 0 : spare(lo, hi));
                return true;
            }
        }
        if (rest_.size() < next_try_) return false;
        next_try_ = 2 * rest_.size();
        // All keys, or else the middle half of them.
        bits lo = key(first()), hi = key(last());
        if (!fits(lo, hi)) {
            std::size_t at = 0;
            walk(first(), nullptr, [&](bits x, auto&...) {
                if (at == n / 4) lo = x;
                if (at == n - 1 - n / 4) hi = x;
                ++at;
            });
            if (hi - lo >= allowed / 2) return false;
        }
        const std::size_t more = spare(lo, hi) / 2;
        replace(lo, hi, more, more);
        // This took time for every key, so wait for as many more in proportion.
        next_try_ = rest_.size() + std::max<std::size_t>(32, size() / 4);
        return true;
    }
    // A window from lo to hi, wider by the two amounts, and everything in its place.
    void replace(bits lo, bits hi, std::size_t more_above, std::size_t more_below) {
        constexpr bits top = ~bits{0};
        lo = lo - static_cast<bits>(std::min<std::size_t>(more_below, lo));
        lo -= lo % 64;
        hi = hi + static_cast<bits>(std::min<std::size_t>(more_above, top - hi));
        hi |= 63;
        dense_core next(alloc_);
        next.make_window(lo, static_cast<std::size_t>(hi - lo) + 1);
        typename rest::cursor end;
        bool known = false;
        VIBES_TRY { walk(first(), nullptr, [&](bits k, auto&... value) {
            if (next.offset(k) < next.here_.places()) next.add(k, std::move(value)...);
            else if constexpr (is_map) next.rest_.append(end, known, k, std::move(value...));
            else next.rest_.append(end, known, k, Mapped());
        }); } VIBES_CATCH(...) {
            give_back(*this, next);
            VIBES_THROW_AGAIN;
        }
        next.next_try_ = next_try_;
        clear();
        steal(next);
    }
};

} // namespace vibes::detail
