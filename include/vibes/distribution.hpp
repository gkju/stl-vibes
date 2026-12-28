#pragma once

#include "detail/bminus_nodes.hpp"
#include "detail/order_bits.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

// How keys are expected to be spread. distset and distmap use this to compute where a
// key is instead of searching for it. A wrong distribution costs time and never
// changes an answer.
//
//   uniform<>                every value between the smallest and the largest key is as likely
//   uniform<lo, hi, count>   the same with a known range, and the usual number of keys
//   quantiles<>              any shape, cut into 32 parts that hold equally many keys
//   quantiles<Table>         the same with known cuts, as tools/profile prints them
//   dense<>, dense<lo, hi>   whole numbers that fill a good part of a range
//   tree                     no pattern, so all keys go to a B- tree
//   split<A, from<c, B>...>  A for the keys before c, and B from c on, and so on
//
// Those without numbers find them from the keys in the container, whenever it grows.
namespace vibes::dist {

template<auto...> struct uniform {
    static constexpr bool known = false;
    static constexpr std::size_t expected = 0;
};
template<auto Lo, auto Hi> struct uniform<Lo, Hi> {
    static_assert(Lo < Hi);
    static constexpr bool known = true;
    static constexpr auto lo = Lo;
    static constexpr auto hi = Hi;
    static constexpr std::size_t expected = 0;
};
template<auto Lo, auto Hi, auto Count> struct uniform<Lo, Hi, Count> : uniform<Lo, Hi> {
    static constexpr std::size_t expected = Count;
};

// Table::knots are 33 ascending keys: the smallest, 31 cuts and the largest.
// Table::expected is the usual number of keys, or 0.
template<class Table = void> struct quantiles {
    static constexpr bool known = !std::is_void_v<Table>;
};

template<auto...> struct dense {
    static constexpr bool known = false;
};
template<auto Lo, auto Hi> struct dense<Lo, Hi> {
    static_assert(Lo < Hi);
    static constexpr bool known = true;
    static constexpr auto lo = Lo;
    static constexpr auto hi = Hi;
};

struct tree {};

// Pieces that follow each other, each with a distribution of its own. Good when some
// ranges are dense and the keys between them are not.
template<auto First, class Dist> struct from;
template<class... Pieces> struct split;

} // namespace vibes::dist

namespace vibes::detail {

inline std::uint64_t multiply_high(std::uint64_t a, std::uint64_t b) noexcept {
#if defined(_MSC_VER) && !defined(__clang__)
    return __umulh(a, b);
#else
    __extension__ using wide = unsigned __int128;
    return static_cast<std::uint64_t>(static_cast<wide>(a) * b >> 64);
#endif
}
// a * 2^64 / b for a < b.
inline std::uint64_t divide_high(std::uint64_t a, std::uint64_t b) noexcept {
#if !defined(_MSC_VER) || defined(__clang__)
    __extension__ using wide = unsigned __int128;
    return static_cast<std::uint64_t>((static_cast<wide>(a) << 64) / b);
#else
    std::uint64_t q = 0;
    for (int i = 0; i < 64; ++i) {
        const bool carry = a >> 63;
        a <<= 1;
        q <<= 1;
        if (carry || a >= b) { a -= b; q |= 1; }
    }
    return q;
#endif
}

// A straight line from [lo, hi] to [0, 2^64), clamped at both ends. Never decreases.
struct line {
    std::uint64_t lo = 0, span = 0, scale = 0;
    std::uint32_t shift = 0;

    // Maps to [0, width) with the rounding always down.
    static line over(std::uint64_t lo, std::uint64_t hi, std::uint64_t width) noexcept {
        line l;
        l.lo = lo;
        l.span = hi - lo;
        l.shift = static_cast<std::uint32_t>(std::countl_zero(l.span | 1));
        const std::uint64_t top = (l.span + 1) << l.shift; // 0 stands for 2^64.
        l.scale = top == 0 ? width : [&] {
            // width / top * 2^64, where top is at least 2^63 and width far smaller.
            return divide_high(width, top);
        }();
        return l;
    }
    std::uint64_t operator()(std::uint64_t k) const noexcept {
        const std::uint64_t x = std::min(k > lo ? k - lo : 0, span);
        return multiply_high(x << shift, scale);
    }
};

// The ends of a range. For pairs they are numbers that limit the first half.
template<class Key>
constexpr Key key_from(auto v, bool upper) noexcept {
    if constexpr (requires { typename Key::second_type; }) {
        using second = std::numeric_limits<typename Key::second_type>;
        return Key(static_cast<typename Key::first_type>(v), upper ? second::max() : second::lowest());
    } else return static_cast<Key>(v);
}

// Which of n buckets a key belongs to. place() never decreases as keys grow.
template<class Key, class Bits, class Code>
class uniform_places {
    // Of a pair only the first half counts if it is a float. Otherwise the code of the pair is a number that works.
    static constexpr bool pair = requires { typename Key::second_type; };
    static double number(Bits b) noexcept {
        if constexpr (pair) return static_cast<double>(Code::from(b).first);
        else return static_cast<double>(Code::from(b));
    }
    static constexpr bool floating = [] {
        if constexpr (pair) return std::is_floating_point_v<typename Key::first_type>;
        else return std::is_floating_point_v<Key>;
    }();
    static constexpr bool down = Code::flip != 0;
    struct real_line { double lo = 0, scale = 0, last = 0; };
    std::conditional_t<floating, real_line, line> line_;

public:
    static constexpr std::size_t samples = 2;
    void release(const auto&) noexcept {}
    void copy(const auto&, const uniform_places& o) noexcept { line_ = o.line_; }
    void fit(const auto&, const Bits* ends, std::size_t, std::size_t buckets) noexcept {
        if constexpr (floating) {
            const double lo = number(ends[0]), hi = number(ends[1]);
            const double width = down ? lo - hi : hi - lo;
            line_.lo = lo;
            line_.last = static_cast<double>(buckets - 1);
            line_.scale = width > 0 && width <= std::numeric_limits<double>::max() ? static_cast<double>(buckets) / width : 0;
            if (!(line_.scale <= std::numeric_limits<double>::max())) line_.scale = 0;
        } else line_ = line::over(ends[0], ends[1], buckets);
    }
    std::size_t place(Bits b) const noexcept {
        if constexpr (floating) {
            const double k = number(b);
            double x = (down ? line_.lo - k : k - line_.lo) * line_.scale;
            x = x > 0 ? x : 0; // Also for the NaN of infinity times 0.
            x = x < line_.last ? x : line_.last;
            return static_cast<std::size_t>(static_cast<std::int64_t>(x));
        } else return static_cast<std::size_t>(line_(b));
    }
};

// 32 straight lines, each over the same number of keys. One search among 31 cuts, as
// in one node of the tree, then one multiplication.
template<class Bits>
class quantile_places {
    static constexpr int parts = 32;
    struct tables {
        bminus::guides<Bits, true, bminus::direction::up> cuts;
        struct part { std::uint64_t start; line along; } parts_[parts];
    };
    tables* t_ = nullptr;
    bminus::raw_block<64> block_;

public:
    static constexpr std::size_t samples = parts + 1;
    quantile_places() = default;
    void release(const auto& alloc) noexcept {
        block_.deallocate(alloc);
        t_ = nullptr;
    }
    void copy(const auto& alloc, const quantile_places& o) {
        if (!o.t_) return;
        block_ = bminus::raw_block<64>::allocate(alloc, sizeof(tables));
        t_ = ::new (static_cast<void*>(block_.aligned())) tables;
        std::memcpy(static_cast<void*>(t_), static_cast<const void*>(o.t_), sizeof(tables));
    }
    // Knots ascend and may repeat.
    void fit(const auto& alloc, const Bits* knots, std::size_t, std::size_t buckets) {
        if (!t_) {
            block_ = bminus::raw_block<64>::allocate(alloc, sizeof(tables));
            t_ = ::new (static_cast<void*>(block_.aligned())) tables;
        }
        t_->cuts.clear();
        t_->cuts.count = parts - 1;
        for (int i = 0; i + 1 < parts; ++i) t_->cuts.make(i, knots[i + 1]);
        const std::uint64_t each = (static_cast<std::uint64_t>(buckets) << 32) / parts;
        for (int i = 0; i < parts; ++i) {
            // Part i holds the keys from knot i to just before the next one.
            const std::uint64_t lo = knots[i], hi = i + 1 == parts ? std::max(knots[parts], knots[i]) : std::max<std::uint64_t>(knots[i + 1], lo + (lo != ~std::uint64_t{0})) - 1;
            t_->parts_[i] = {each * static_cast<std::uint64_t>(i), line::over(lo, std::max(lo, hi), each)};
        }
    }
    std::size_t place(Bits b) const noexcept {
        if (!t_) return 0;
        const auto& p = t_->parts_[bminus::rank_number<true>(t_->cuts, b)];
        return static_cast<std::size_t>((p.start + p.along(b)) >> 32);
    }
};

} // namespace vibes::detail
