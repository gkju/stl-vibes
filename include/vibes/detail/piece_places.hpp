#pragma once

#include "bucket_core.hpp"

// The empirical distribution function of all keys as cells of equal width, each with a
// straight line from its first to its last key. A gap between clusters so takes no room.
// Models over a part of the keys each, below a root that needs no search, come from
//   Kraska, Beutel, Chi, Dean, Polyzotis: The Case for Learned Index Structures, SIGMOD 2018.
// Ferragina and Vinciguerra's PGM-index (VLDB 2020) uses the fewest lines instead, but then
// has to search for the right one. That search costs more than the better lines save here.
namespace vibes::detail {

template<class Bits, int Buckets>
class piece_places {
    struct piece { std::uint64_t lo, start, scale; std::uint32_t span, shift; }; // start and scale count in 2^-32 buckets.
    struct whole { std::uint64_t lo, span, scale; std::uint32_t shift, cells; };
    static_assert(sizeof(piece) == 32);
    piece* t_ = nullptr; // Null if one line is enough.
    whole root_{};
    bminus::raw_block<64> block_;

    std::uint64_t scaled(std::uint64_t b) const noexcept { return std::min(b > root_.lo ? b - root_.lo : 0, root_.span) << root_.shift; }
    void make(const auto& alloc, std::size_t cells) {
        block_.deallocate(alloc);
        block_ = bminus::raw_block<64>::allocate(alloc, cells * sizeof(piece));
        t_ = static_cast<piece*>(static_cast<void*>(block_.aligned()));
    }
    template<class Feed>
    void draw(std::uint64_t lo, std::uint64_t hi, std::size_t n, std::size_t cells, std::size_t buckets, Feed feed) {
        const line l = line::over(lo, hi, cells);
        root_ = {l.lo, l.span, l.scale, l.shift, static_cast<std::uint32_t>(cells)};
        // At first a piece holds its first key in lo, its last in start and their number in scale.
        for (std::size_t c = 0; c < cells; ++c) t_[c] = {0, 0, 0, 0, 0};
        feed([&](std::uint64_t k) {
            piece& p = t_[multiply_high(scaled(k), root_.scale)];
            if (!p.scale++) p.lo = k;
            p.start = k;
        });
        const double each = static_cast<double>(buckets) * 0x1p32 / static_cast<double>(n);
        std::size_t before = 0;
        for (std::size_t c = 0; c < cells; ++c) {
            piece& p = t_[c];
            const std::size_t here = p.scale;
            const std::uint64_t wide = p.start - p.lo;
            p.shift = static_cast<std::uint32_t>(std::max(0, 32 - std::countl_zero(wide)));
            p.span = static_cast<std::uint32_t>(wide >> p.shift);
            p.start = static_cast<std::uint64_t>(static_cast<double>(before) * each);
            p.scale = static_cast<std::uint64_t>(static_cast<double>(here) * each / (static_cast<double>(p.span) + 1) * (1 - 1e-12));
            before += here;
        }
    }

public:
    static constexpr std::size_t samples = 33;
    double cells_a_bucket(std::size_t buckets) const noexcept { return t_ && buckets ? static_cast<double>(root_.cells) / static_cast<double>(buckets) : 0; }
    void release(const auto& alloc) noexcept {
        block_.deallocate(alloc);
        t_ = nullptr;
    }
    void copy(const auto& alloc, const piece_places& o) {
        root_ = o.root_;
        if (!o.t_) return;
        make(alloc, root_.cells);
        std::memcpy(static_cast<void*>(t_), static_cast<const void*>(o.t_), root_.cells * sizeof(piece));
    }
    // feed(f) calls f with all n keys in order. Returns how many do not fit into buckets for Room keys.
    template<class Feed>
    std::size_t fit(const auto& alloc, std::uint64_t lo, std::uint64_t hi, std::size_t n, std::size_t buckets, std::size_t room, double hint, Feed feed) {
        const auto count = [&] {
            std::size_t over = 0, in = 0, last = ~std::size_t{0};
            feed([&](std::uint64_t k) {
                const std::size_t i = place(static_cast<Bits>(k));
                in = i == last ? in + 1 : 1;
                last = i;
                over += in > room;
            });
            return over;
        };
        std::size_t over = n;
        if (hint == 0) { // It was a straight line so far.
            const line l = line::over(lo, hi, buckets);
            root_ = {l.lo, l.span, l.scale, l.shift, 1};
            over = count();
            if (over * 500 <= n) return over;
        }
        const std::size_t most = std::bit_ceil(std::max<std::size_t>(16, buckets)) / 2;
        std::size_t cells = std::clamp<std::size_t>(std::bit_ceil(static_cast<std::size_t>(static_cast<double>(buckets) * hint * 0.75) + 2), std::min(most, std::bit_ceil(buckets / Buckets + 2)), most);
        for (;; cells *= 2) {
            const bool finest = cells * 2 > most;
            make(alloc, cells);
            draw(lo, hi, n, cells, buckets, feed);
            over = count();
            if (over * 64 <= n || finest) return over;
        }
    }
    std::size_t place(Bits b) const noexcept {
        const std::size_t c = static_cast<std::size_t>(multiply_high(scaled(b), root_.scale));
        if (!t_) return c;
        const piece& p = t_[c];
        const std::uint64_t x = std::min<std::uint64_t>((b > p.lo ? b - p.lo : 0) >> p.shift, p.span);
        return static_cast<std::size_t>((p.start + x * p.scale) >> 32);
    }
};

template<class Key, class Bits, class Code, int Buckets>
struct places_for<Key, Bits, Code, dist::pieces<Buckets>> {
    using type = piece_places<Bits, Buckets>;
    static constexpr bool known = false;
    static constexpr std::size_t expected = 0;
    static void knots(Bits*) noexcept {}
};

} // namespace vibes::detail
