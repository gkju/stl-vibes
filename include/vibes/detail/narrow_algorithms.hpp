#pragma once

#include "narrow.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstring>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

// AVX2 versions of those algorithms where compilers don't do as well on their own: the
// ones that stop early, keep some of the elements, or remember where something was. The
// functions have the names of their AVX-512 counterparts in simd.hpp, predicate.hpp and
// extremes.hpp, but all need at least one full vector of elements. The last vector then
// overlaps the one before, as AVX2 has no cheap masked loads and stores.

#if VIBES_NARROW == 32
namespace vibes::detail {

namespace narrow {

// One bit per byte.
inline std::uint32_t bytes_of(reg m) noexcept { return static_cast<std::uint32_t>(_mm256_movemask_epi8(m)); }
inline reg both(reg a, reg b) noexcept { return _mm256_and_si256(a, b); }
inline reg either(reg a, reg b) noexcept { return _mm256_or_si256(a, b); }

// The first of n elements, at least one vector, for which test(i) says yes, or no if Invert
// is set. test(i) compares the vector that starts at element i. Returns n if there is none.
template<bool Invert, class T, class Test>
std::size_t first_match(std::size_t n, Test test) noexcept {
    constexpr std::size_t w = width<T>;
    const auto place = [](std::size_t i, std::uint32_t bytes) { return i + static_cast<std::size_t>(std::countr_zero(bytes)) / sizeof(T); };
    const auto hits = [](reg m) { return Invert ? ~bytes_of(m) : bytes_of(m); };
    std::size_t i = 0;
    // Most searches that end early do so in the first vectors.
    for (; i < 4 * w && n - i >= w; i += w) if (const auto m = hits(test(i))) return place(i, m);
    for (; n - i >= 4 * w; i += 4 * w) {
        const reg a = test(i), b = test(i + w), c = test(i + 2 * w), d = test(i + 3 * w);
        const reg any = Invert ? both(both(a, b), both(c, d)) : either(either(a, b), either(c, d));
        if (!hits(any)) continue;
        if (const auto m = hits(a)) return place(i, m);
        if (const auto m = hits(b)) return place(i + w, m);
        if (const auto m = hits(c)) return place(i + 2 * w, m);
        return place(i + 3 * w, hits(d));
    }
    for (; n - i >= w; i += w) if (const auto m = hits(test(i))) return place(i, m);
    if (i != n) if (const auto m = hits(test(n - w))) return place(n - w, m);
    return n;
}
// The last one with a yes, or n.
template<class T, class Test>
std::size_t last_match(std::size_t n, Test test) noexcept {
    constexpr std::size_t w = width<T>;
    const auto place = [](std::size_t i, std::uint32_t bytes) { return i + static_cast<std::size_t>(31 - std::countl_zero(bytes)) / sizeof(T); };
    std::size_t i = n;
    while (i >= w) {
        i -= w;
        if (const auto m = bytes_of(test(i))) return place(i, m);
    }
    if (i) if (const auto m = bytes_of(test(0))) return place(0, m);
    return n;
}

// One bit for each of up to 64 elements, at least one vector, for which test(i) says yes.
template<class T, class Test>
std::uint64_t short_mask(std::size_t n, Test test) noexcept {
    constexpr std::size_t w = width<T>;
    std::uint64_t mask = std::uint64_t{lanes_of<T>(test(n - w))} << (n - w);
    for (std::size_t i = 0; i + w < n; i += w) mask |= std::uint64_t{lanes_of<T>(test(i))} << i;
    return mask;
}
// Each lane gets the one ahead of it, and the first the last one of 'last'.
template<class T>
reg shift_in(reg v, reg last) noexcept {
    return _mm256_alignr_epi8(v, _mm256_permute2x128_si256(last, v, 0x21), 16 - static_cast<int>(sizeof(T)));
}
template<class T>
T last_lane(reg v) noexcept {
    T x;
    const auto high = _mm256_extracti128_si256(v, 1);
    const auto lane = _mm_shuffle_epi32(high, sizeof(T) == 8 ? 0xee : 0xff);
    std::memcpy(&x, &lane, sizeof x);
    return x;
}

// The larger or the smaller of each lane. If either is NaN, or both are zeros, it is b.
template<bool Max, class T>
reg extreme(reg a, reg b) noexcept {
    if constexpr (std::is_same_v<T, float>) {
        const auto x = _mm256_castsi256_ps(a), y = _mm256_castsi256_ps(b);
        return _mm256_castps_si256(Max ? _mm256_max_ps(x, y) : _mm256_min_ps(x, y));
    } else if constexpr (std::is_same_v<T, double>) {
        const auto x = _mm256_castsi256_pd(a), y = _mm256_castsi256_pd(b);
        return _mm256_castpd_si256(Max ? _mm256_max_pd(x, y) : _mm256_min_pd(x, y));
    } else if constexpr (sizeof(T) == 8) {
        const reg less = below<T>(comparable<T>(a), comparable<T>(b));
        return Max ? choose(a, b, less) : choose(b, a, less);
    } else if constexpr (std::is_signed_v<T>) {
        if constexpr (sizeof(T) == 1) return Max ? _mm256_max_epi8(a, b) : _mm256_min_epi8(a, b);
        else if constexpr (sizeof(T) == 2) return Max ? _mm256_max_epi16(a, b) : _mm256_min_epi16(a, b);
        else return Max ? _mm256_max_epi32(a, b) : _mm256_min_epi32(a, b);
    } else {
        if constexpr (sizeof(T) == 1) return Max ? _mm256_max_epu8(a, b) : _mm256_min_epu8(a, b);
        else if constexpr (sizeof(T) == 2) return Max ? _mm256_max_epu16(a, b) : _mm256_min_epu16(a, b);
        else return Max ? _mm256_max_epu32(a, b) : _mm256_min_epu32(a, b);
    }
}

// The lanes that a mask names, in order, and then the others, in order.
struct lane_order { std::uint8_t at[8]; };
template<int Lanes>
inline constexpr auto lane_orders = [] {
    std::array<lane_order, std::size_t{1} << Lanes> all{};
    constexpr int parts = 8 / Lanes; // A lane of 8 bytes moves as two of 4.
    for (std::size_t m = 0; m < all.size(); ++m) {
        int to = 0;
        for (const bool named : {true, false})
            for (int i = 0; i < Lanes; ++i)
                if ((m >> i & 1) == named)
                    for (int j = 0; j < parts; ++j) all[m].at[to++] = static_cast<std::uint8_t>(parts * i + j);
    }
    return all;
}();
template<class T>
reg gather_lanes(reg v, std::uint32_t mask) noexcept {
    static_assert(sizeof(T) >= 4);
    const auto at = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(lane_orders<width<T>>[mask].at));
    return _mm256_permutevar8x32_epi32(v, _mm256_cvtepu8_epi32(at));
}

} // namespace narrow

template<class I>
constexpr bool use_lanes(I first, I last, std::iter_difference_t<I> least = 0) {
    if (least == std::numeric_limits<std::iter_difference_t<I>>::max()) return false;
    return !std::is_constant_evaluated() && last - first >= std::max<std::iter_difference_t<I>>(least, narrow::width<std::iter_value_t<I>>);
}
// See the version for AVX-512.
inline constexpr std::ptrdiff_t output_start = 16;

// Filters need a table of all masks, which would be too large for narrow lanes.
template<class T>
inline constexpr bool can_compress = sizeof(T) >= 4;

// Whether counting gains from more than what compilers make of a plain loop.
template<class T>
inline constexpr bool counts_lanes = sizeof(T) <= 2;
// Shorter inputs than these are left to plain loops.
// A wide load of elements that were stored one by one just before waits until all the stores
// are done, about 5 ns. The plain loop reads each from its own store. So vector code
// starts where the plain loop takes about as long as that.
// Binary searches start at once: std's branches are guessed wrong there, which costs more.
// These sizes were read from a cloud Xeon (Ice Lake) and a Zen 5, not from laptops. Any number
// gives right answers. bench/sequence/written.cpp measures them again, see the README there.
inline constexpr std::ptrdiff_t search_start = 16;
// These two compare neighbours, and need a full vector of pairs.
template<class T>
inline constexpr std::ptrdiff_t adjacent_start = std::max<std::ptrdiff_t>(16, narrow::width<T> + 1);
template<class T>
inline constexpr std::ptrdiff_t sorted_start = std::max<std::ptrdiff_t>(20, narrow::width<T> + 1);
inline constexpr std::ptrdiff_t mismatch_start = search_start;
// Zero is one vector.
inline constexpr std::ptrdiff_t compare_start = 0;
template<class T>
inline constexpr std::ptrdiff_t count_start = 0;
// AVX2 has no minimum of 64-bit integers, and the plain loop learns that new minima are rare.
template<class T>
inline constexpr std::ptrdiff_t extremes_start = sizeof(T) == 8 && std::is_integral_v<T> ? 128 : 24;
// The host's loop for both at once branches on more comparisons, so random values cost it more.
// On inputs that repeat it stays 2 to 9 ns ahead up to about 24 elements.
template<class T>
inline constexpr std::ptrdiff_t both_extremes_start = sizeof(T) == 8 ? 16 : 12;
// Before these sizes the host's loop is faster, with GCC or Clang, once the processor has
// learned the branches. For copies and partition() that comes from timings on a Zen 5. Those in
// place wait for elements stored just before, as above.
enum class filter { known, known_copy, any, any_copy, unique, unique_copy, partition };
template<class T, filter F>
inline constexpr std::ptrdiff_t filter_start = [] {
    constexpr bool wide = sizeof(T) == 8;
    constexpr auto never = std::numeric_limits<std::ptrdiff_t>::max();
    switch (F) {
    case filter::known: return std::ptrdiff_t{16};
    case filter::any: return std::ptrdiff_t{8};
    case filter::unique: return std::ptrdiff_t{16};
    case filter::known_copy: return std::ptrdiff_t{wide ? 1000 : 16};
    case filter::any_copy: return std::ptrdiff_t{wide ? 1000 : 24};
    case filter::unique_copy: return wide ? never : 16;
    case filter::partition: break;
    }
    return std::ptrdiff_t{wide ? 64 : 16};
}();

// Compares a vector as P does each element.
template<class T, class P>
struct lane_test {
    static constexpr bool ordered = requires(P p) { requires std::same_as<P, less_than<T>>; };
    narrow::reg value;
    explicit lane_test(P pred) noexcept : value(narrow::splat(static_cast<T>(pred.value))) {
        if constexpr (ordered) value = narrow::comparable<T>(value);
    }
    narrow::reg operator()(narrow::reg v) const noexcept {
        if constexpr (ordered) return narrow::below<T>(narrow::comparable<T>(v), value);
        else return narrow::equal<T>(v, value);
    }
};

template<bool Invert, class T, class P>
std::size_t scan(const T* p, std::size_t n, P pred) noexcept {
    if constexpr (sizeof(T) == 1 && !Invert && std::same_as<P, equal_to<T>>) {
        const auto hit = std::memchr(p, static_cast<unsigned char>(pred.value), n);
        return hit ? static_cast<std::size_t>(static_cast<const T*>(hit) - p) : n;
    }
    const lane_test<T, P> test(pred);
    return narrow::first_match<Invert, T>(n, [&](std::size_t i) { return test(narrow::load(p + i)); });
}

template<class T>
std::size_t last_equal(const T* p, std::size_t n, T value) noexcept {
    const lane_test<T, equal_to<T>> test({value});
    return narrow::last_match<T>(n, [&](std::size_t i) { return test(narrow::load(p + i)); });
}

template<bool Invert, class T>
std::size_t compare_ranges(const T* a, const T* b, std::size_t n) noexcept {
    return narrow::first_match<Invert, T>(n, [=](std::size_t i) { return narrow::equal<T>(narrow::load(a + i), narrow::load(b + i)); });
}

// The first element that belongs before the one ahead of it, of p[1] to p[n].
template<bool Down, class T>
std::size_t first_descent(const T* p, std::size_t n) noexcept {
    return narrow::first_match<false, T>(n, [=](std::size_t i) {
        const auto x = narrow::comparable<T>(narrow::load(p + i + 1)), before = narrow::comparable<T>(narrow::load(p + i));
        return Down ? narrow::below<T>(before, x) : narrow::below<T>(x, before);
    });
}

// Compilers count in the type of the result, so elements of one or two bytes waste most
// of each vector.
template<class T, class P>
std::size_t count_matches(const T* p, std::size_t n, P pred) noexcept requires(sizeof(T) <= 2) {
    using namespace narrow;
    constexpr std::size_t w = width<T>;
    // Lanes of one or two bytes count up to so many.
    constexpr std::size_t most = sizeof(T) == 1 ? 255 : 32767;
    const lane_test<T, P> test(pred);
    reg total = _mm256_setzero_si256();
    std::size_t i = 0;
    while (n - i >= w) {
        reg some = _mm256_setzero_si256();
        for (std::size_t left = std::min(most, (n - i) / w); left; --left, i += w) {
            const reg hit = test(load(p + i));
            some = sizeof(T) == 1 ? _mm256_sub_epi8(some, hit) : _mm256_sub_epi16(some, hit);
        }
        if constexpr (sizeof(T) == 1) total = _mm256_add_epi64(total, _mm256_sad_epu8(some, _mm256_setzero_si256()));
        else {
            const reg wide = _mm256_madd_epi16(some, _mm256_set1_epi16(1));
            total = _mm256_add_epi64(total, _mm256_add_epi64(_mm256_and_si256(wide, _mm256_set1_epi64x(0xffffffff)), _mm256_srli_epi64(wide, 32)));
        }
    }
    const __m128i half = _mm_add_epi64(_mm256_castsi256_si128(total), _mm256_extracti128_si256(total, 1));
    auto result = static_cast<std::size_t>(_mm_cvtsi128_si64(half) + _mm_extract_epi64(half, 1));
    if (i != n) { // Of the last vector, only the end is new.
        const auto fresh = static_cast<unsigned>((n - i) * sizeof(T));
        result += static_cast<std::size_t>(std::popcount(bytes_of(test(load(p + n - w))) >> (32 - fresh))) / sizeof(T);
    }
    return result;
}

template<class T, class P>
void replace_matches(T* p, std::size_t n, P pred, T replacement) noexcept {
    using namespace narrow;
    constexpr std::size_t w = width<T>;
    const lane_test<T, P> test(pred);
    const reg value = splat(replacement);
    const auto step = [&](reg v) { return choose(v, value, test(v)); };
    // The last vector overlaps the one before. It is read first, because reading what has
    // just been written in two parts makes the processor wait.
    const reg end = step(load(p + n - w));
    for (std::size_t i = 0; i + w < n; i += w) store(p + i, step(load(p + i)));
    store(p + n - w, end);
}

// ---- Filters ----

// In place, filters ask first whether anything goes, and return if not. Otherwise each vector goes
// to where it belongs as a whole, because everything up to the end of the vector just read is
// free. Up to 64 elements the question has no branch for each vector, as a wrong guess costs
// more than the comparisons.

// Whether test(i) says no for all of n elements, at least one vector.
template<class T, class Test>
bool none(std::size_t n, Test test) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    auto any = test(n - w);
    for (std::size_t i = 0; i + w < n; i += w) any = narrow::either(any, test(i));
    return !narrow::bytes_of(any);
}

// 'ask' says which lanes of the vector at i stay, and 'one' does for a single element. Elements are read after
// that, because std's loop keeps what a predicate has written to them.
template<class T, class Ask, class One>
std::size_t keep_here(T* p, std::size_t n, std::size_t i, Ask ask, One one) {
    constexpr std::size_t w = narrow::width<T>;
    std::size_t written = i;
    for (; n - i >= w; i += w) {
        const std::uint32_t keep = ask(i);
        narrow::store(p + written, narrow::gather_lanes<T>(narrow::load(p + i), keep));
        written += static_cast<std::size_t>(std::popcount(keep));
    }
    for (; i != n; ++i) {
        const bool stays = one(i);
        p[written] = p[i];
        written += stays;
    }
    return written;
}

namespace narrow {

// Copies those of up to 64 elements that a mask names, in order. There may be no room after
// the last one.
template<class T>
std::size_t copy_named(const T* p, std::uint64_t named, T* to) noexcept {
    constexpr std::size_t w = width<T>;
    const auto total = static_cast<std::size_t>(std::popcount(named));
    std::size_t written = 0;
    while (written + w <= total) {
        const auto some = static_cast<std::uint32_t>(named) & ((1u << w) - 1);
        store(to + written, gather_lanes<T>(load(p), some));
        written += static_cast<std::size_t>(std::popcount(some));
        p += w;
        named >>= w;
    }
    for (; named; named &= named - 1) to[written++] = p[std::countr_zero(named)];
    return written;
}

} // namespace narrow

// Takes the elements that a filter copies. The output may have room for these only, so they
// are collected first. That needs a frame, so filters use it from functions of their own and
// only for more than 64 elements. Up to there they first find out which elements stay, and
// so know the room there is.
template<class T>
class kept_elements {
    static constexpr std::size_t w = narrow::width<T>, room = 1024 / sizeof(T);
    T* to_;
    std::size_t written_ = 0, held_ = 0;
    alignas(32) T buffer_[room + 2 * w];

public:
    explicit kept_elements(T* to) noexcept : to_(to) {}
    void put(narrow::reg v, std::uint32_t keep) noexcept {
        narrow::store(buffer_ + held_, narrow::gather_lanes<T>(v, keep));
        held_ += static_cast<std::size_t>(std::popcount(keep));
        if (held_ >= room) flush();
    }
    void put_one(T x, bool keep) noexcept {
        buffer_[held_] = x;
        held_ += keep;
    }
    void flush() noexcept {
        if (!held_) return; // An output without room may be a null pointer.
        std::memcpy(to_ + written_, buffer_, held_ * sizeof(T));
        written_ += held_;
        held_ = 0;
    }
    std::size_t finish() noexcept {
        flush();
        return written_;
    }
};

template<bool Invert, class T, class P>
[[gnu::noinline]] std::size_t compact_long(const T* p, std::size_t n, T* dest, P pred) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    constexpr std::uint32_t all = (1u << w) - 1;
    const lane_test<T, P> test(pred);
    kept_elements<T> kept(dest);
    std::size_t i = 0;
    for (; n - i >= w; i += w) {
        const auto v = narrow::load(p + i);
        kept.put(v, narrow::lanes_of<T>(test(v)) ^ (Invert ? all : 0));
    }
    for (; i != n; ++i) kept.put_one(p[i], pred(p[i]) != Invert);
    return kept.finish();
}
template<bool Invert, class T, class P>
std::size_t compact(const T* p, std::size_t n, T* dest, P pred) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    const lane_test<T, P> test(pred);
    if (dest == p) {
        std::size_t i = 0;
        if (n > 64) {
            i = scan<!Invert>(p, n, pred);
            if (i == n) return n;
            i -= i % w; // Aligned input stays so.
        } else if (Invert && none<T>(n, [&](std::size_t j) { return test(narrow::load(p + j)); })) return n;
        return keep_here(dest, n, i, [&](std::size_t j) { return narrow::lanes_of<T>(test(narrow::load(p + j))) ^ (Invert ? (1u << w) - 1 : 0); },
                         [&](std::size_t j) { return pred(p[j]) != Invert; });
    }
    if (n > 64) return compact_long<Invert>(p, n, dest, pred);
    const auto yes = narrow::short_mask<T>(n, [&](std::size_t i) { return test(narrow::load(p + i)); });
    return narrow::copy_named(p, Invert ? yes ^ ~std::uint64_t{0} >> (64 - n) : yes, dest);
}

template<class T>
[[gnu::noinline]] std::size_t unique_long(const T* p, std::size_t n, T* dest) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    constexpr std::uint32_t all = (1u << w) - 1;
    kept_elements<T> kept(dest);
    kept.put_one(p[0], true);
    std::size_t i = 1;
    for (; n - i >= w; i += w) {
        const auto v = narrow::load(p + i);
        kept.put(v, narrow::lanes_of<T>(narrow::equal<T>(v, narrow::load(p + i - 1))) ^ all);
    }
    for (; i != n; ++i) kept.put_one(p[i], !(p[i] == p[i - 1]));
    return kept.finish();
}
template<class T>
std::size_t unique_values(const T* p, std::size_t n, T* dest) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    constexpr std::uint32_t all = (1u << w) - 1;
    if (dest == p) {
        const auto same = [&](std::size_t j) { return narrow::equal<T>(narrow::load(p + j), narrow::load(p + j + 1)); };
        std::size_t i = 0;
        if (n > 64) {
            i = compare_ranges<false>(p, p + 1, n - 1) + 1;
            if (i == n) return n;
            i -= i % w;
        } else if (n > w && none<T>(n - 1, same)) return n;
        // The elements ahead of a vector may be others by now, so the last ones stay in a register.
        std::size_t written = i;
        auto last = narrow::load(i ? p + i - w : p);
        T before = p[i ? i - 1 : 0];
        bool first = !i;
        for (; n - i >= w; i += w) {
            const auto v = narrow::load(p + i);
            const std::uint32_t keep = (narrow::lanes_of<T>(narrow::equal<T>(v, narrow::shift_in<T>(v, last))) ^ all) | first;
            first = false;
            last = v;
            before = p[i + w - 1];
            narrow::store(dest + written, narrow::gather_lanes<T>(v, keep));
            written += static_cast<std::size_t>(std::popcount(keep));
        }
        for (; i != n; ++i) {
            const T x = p[i];
            dest[written] = x;
            written += !(x == before);
            before = x;
        }
        return written;
    }
    if (n > 64) return unique_long(p, n, dest);
    const auto same = narrow::short_mask<T>(n, [&](std::size_t i) {
        const auto v = narrow::load(p + i);
        return narrow::equal<T>(v, i ? narrow::load(p + i - 1) : narrow::shift_in<T>(v, v));
    });
    return narrow::copy_named(p, (same ^ ~std::uint64_t{0} >> (64 - n)) | 1, dest);
}

// ---- The smallest and the largest element ----

namespace narrow {

template<class T>
T first_lane(reg v) noexcept {
    T x;
    const __m128i low = _mm256_castsi256_si128(v);
    std::memcpy(&x, &low, sizeof x);
    return x;
}
// Copy the extreme lane into every lane.
template<bool Max, class T>
reg spread_extreme(reg x) noexcept {
    x = extreme<Max, T>(x, _mm256_permute2x128_si256(x, x, 1));
    x = extreme<Max, T>(x, _mm256_shuffle_epi32(x, 0x4e));
    if constexpr (sizeof(T) <= 4) x = extreme<Max, T>(x, _mm256_shuffle_epi32(x, 0xb1));
    if constexpr (sizeof(T) <= 2) x = extreme<Max, T>(x, _mm256_or_si256(_mm256_slli_epi32(x, 16), _mm256_srli_epi32(x, 16)));
    if constexpr (sizeof(T) == 1) x = extreme<Max, T>(x, _mm256_or_si256(_mm256_slli_epi16(x, 8), _mm256_srli_epi16(x, 8)));
    return x;
}
// The extreme of each lane over n elements, at least one vector, and of the lanes of a.
template<bool Max, class T>
reg extreme_lanes(const T* p, std::size_t n, reg a) noexcept {
    constexpr std::size_t w = width<T>;
    std::size_t i = 0;
    if (n >= 4 * w) {
        reg b = a, c = a, d = a;
        for (; n - i >= 4 * w; i += 4 * w) {
            a = extreme<Max, T>(load(p + i), a);
            b = extreme<Max, T>(load(p + i + w), b);
            c = extreme<Max, T>(load(p + i + 2 * w), c);
            d = extreme<Max, T>(load(p + i + 3 * w), d);
        }
        a = extreme<Max, T>(extreme<Max, T>(b, a), extreme<Max, T>(d, c));
    }
    for (; n - i >= w; i += w) a = extreme<Max, T>(load(p + i), a);
    return i == n ? a : extreme<Max, T>(load(p + n - w), a);
}
// Up to 64 elements, one bit each, set if they equal the value in all lanes. A search that
// stops early would branch on where that is, and a short input can't repay a wrong guess.
template<class T>
std::uint64_t short_matches(const T* p, std::size_t n, reg value) noexcept {
    return short_mask<T>(n, [&](std::size_t i) { return equal<T>(load(p + i), value); });
}

} // namespace narrow

// Index of the first smallest, or with Max the first largest, element. A NaN in front
// wins, as in std, and all others are ignored.
template<bool Max, class T>
std::size_t extreme_index(const T* p, std::size_t n) noexcept {
    using namespace narrow;
    // Long enough that looking for improvements costs little, and short enough for the L1 cache.
    constexpr std::size_t block = 8192 / sizeof(T);
    if (!(p[0] == p[0])) return 0;
    const reg start = splat(p[0]);
    if (n <= 64) return static_cast<std::size_t>(std::countr_zero(short_matches(p, n, spread_extreme<Max, T>(extreme_lanes<Max>(p, n, start)))));
    reg best = start;
    std::size_t at = 0, length = std::min(n, block);
    for (std::size_t i = 0; i < n;) {
        std::size_t size = n - i;
        if (size >= 2 * block) size = block;
        const reg lanes = extreme_lanes<Max>(p + i, size, best);
        const reg a = comparable<T>(lanes), b = comparable<T>(best);
        // Only a strictly better value counts, so the earliest of equal ones wins.
        if (bytes_of(Max ? below<T>(b, a) : below<T>(a, b))) {
            best = spread_extreme<Max, T>(lanes);
            at = i;
            length = size;
        }
        i += size;
    }
    return at + scan<false>(p + at, length, equal_to<T>{first_lane<T>(best)});
}

// The first smallest and the last largest, or with Down the other way round. No NaN in front.
// In a function of its own, so that shorter ranges don't pay for its frame.
template<bool Down, class T>
[[gnu::noinline]] std::pair<std::size_t, std::size_t> extreme_indices(const T* p, std::size_t n) noexcept {
    using namespace narrow;
    const reg start = splat(p[0]);
    const reg lo = spread_extreme<Down, T>(extreme_lanes<Down>(p, n, start)), hi = spread_extreme<!Down, T>(extreme_lanes<!Down>(p, n, start));
    if (n <= 64) return {std::countr_zero(short_matches(p, n, lo)), 63 - std::countl_zero(short_matches(p, n, hi))};
    return {scan<false>(p, n, equal_to<T>{first_lane<T>(lo)}), last_equal(p, n, first_lane<T>(hi))};
}

// ---- Binary search ----

// For short equal_range calls, compare every element with both bounds at once.
template<class T>
inline constexpr std::ptrdiff_t bounds_end = sizeof(T) >= 4 ? 8 * narrow::width<T> : 0;

namespace narrow {

template<class T>
reg minus(reg a, reg b) noexcept {
    if constexpr (sizeof(T) == 8) return _mm256_sub_epi64(a, b);
    else return _mm256_sub_epi32(a, b);
}
// Minus the sum of test(v) over all elements of 4 or 8 bytes, at least one vector.
template<class T, class Test>
inline std::size_t count_short(const T* a, std::size_t size, Test test) noexcept {
    constexpr std::size_t w = width<T>;
    reg total = _mm256_setzero_si256();
    std::size_t i = 0;
    // With i + w GCC compares against constants and spills less.
    // Clang unrolls that form eight ways, hurting short cold searches.
#if defined(__clang__)
    for (; size - i >= w; i += w)
#else
    for (; i + w <= size; i += w)
#endif
        total = minus<T>(total, test(comparable<T>(load(a + i))));
    if (i != size) {
        // The last vector overlaps the one before. Only its new lanes count.
        alignas(32) static constexpr auto fresh = [] {
            std::array<std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>, 2 * w> x{};
            for (std::size_t j = w; j < 2 * w; ++j) x[j] = -1;
            return x;
        }();
        total = minus<T>(total, both(test(comparable<T>(load(a + size - w))), load(fresh.data() + (size - i))));
    }
    auto half = _mm_add_epi64(_mm256_castsi256_si128(total), _mm256_extracti128_si256(total, 1));
    half = _mm_add_epi64(half, _mm_unpackhi_epi64(half, half));
    const auto sum = static_cast<std::uint64_t>(_mm_cvtsi128_si64(half));
    return static_cast<std::size_t>(sizeof(T) == 8 ? sum : (sum + (sum >> 32)) & 0xffffffff);
}

} // namespace narrow

// Two overlapping registers finish a long search. Below one register,
// scalar loads can forward from individual stores.
template<bool Upper, bool Down, class T>
inline std::size_t bound(const T* a, std::size_t n, T key) noexcept {
    constexpr std::size_t w = narrow::width<T>;
    const auto before = [key](T x) {
        return Upper ? !(Down ? x < key : key < x) : (Down ? key < x : x < key);
    };
    const T* p = a;
    const auto halve = [&] {
        const auto half = n / 2;
        const T* mid = p + half;
        // Both addresses are ready before the load. A conditional move
        // puts the next load closer than masking and adding an offset.
#if defined(__clang__)
        p = __builtin_unpredictable(before(mid[-1])) ? mid : p;
#else
        p = before(mid[-1]) ? mid : p;
#endif
        n -= half;
    };
#if !defined(__clang__)
    // At -O2 GCC broadcasts the key even here if the count comes first.
    // Halving three elements makes it branch on the value.
    if (n < w) {
        if (n < 2) return n && before(*p);
        while (n > 3) halve();
        // At two elements the last load repeats p[1].
        return (p - a) + before(p[0]) + before(p[1]) + (n - 2) * before(p[n - 1]);
    }
#endif

    const auto k = narrow::comparable<T>(narrow::splat(key));
    const auto test = [k](narrow::reg v) {
        return Down == Upper ? narrow::below<T>(v, k) : narrow::below<T>(k, v);
    };

    // Let all the loads start together, even on a cold array. Testing this
    // before n < w keeps Clang from unrolling the count four ways.
    if (sizeof(T) >= 4 && n > 2 * w && n <= 64) {
        const auto count = narrow::count_short(a, n, test);
        return Upper ? n - count : count;
    }

    // A predicted branch can start a distant load early.
    const auto probe = [&](std::size_t half) {
        const T* mid = p + half;
        if (before(mid[-1])) {
            p = mid;
            n -= half;
        } else n = half;
    };
    constexpr auto cutoff = (std::size_t{1} << 18) / sizeof(T);
#if defined(__clang__)
    if (n < w) {
        if (!n) return 0;
        while (n > 2) halve();
        // Both loads are in range even at n == 1. Count the duplicate once.
        const auto last = n - 1;
        return (p - a) + before(*p) + last * before(p[last]);
    }
    // Clang turns an integer probe into several conditional moves. The
    // halving loop needs only one. Peeling the first floating-point probe
    // makes Clang move the search out of the caller.
    if (std::floating_point<T> && n > cutoff) {
        auto half = n / 2 - n / 64;
        while (n > 2 * w) {
            probe(half);
            half = n / 2;
        }
    }
#else
    if (n <= cutoff) {
        // Cover two levels with three independent loads. Only branch
        // on the last quarter. It also gets the remainder of n / 4.
        while (n > 8 * w) {
            const auto part = n / 4;
            const auto lo = p + part, mid = lo + part, hi = mid + part;
            if (before(hi[-1])) {
                p = hi;
                n -= 3 * part;
            } else {
                const auto left = before(lo[-1]) ? lo : p;
                p = before(mid[-1]) ? mid : left;
                n = part;
            }
        }
    } else {
        // Spread the probes across cache sets. On GCC, leaving just
        // the halves in the loop helps repeated searches.
        probe(n / 2 - n / 64);
        while (n > 2 * w) probe(n / 2);
    }
#endif
    while (n > 2 * w) halve();

    // Every split leaves at least w elements. The last two vectors fit in
    // 64 bits even for bytes. Overlapping lanes set the same bit.
    // Count the complement so upper_bound returns the end for a NaN key.
    const auto bits = [test](const T* at) {
        return narrow::lanes_of<T>(test(narrow::comparable<T>(narrow::load(at))));
    };
    const auto shift = n - w;
    std::uint64_t mask = bits(p);
    if (shift) mask |= std::uint64_t{bits(p + shift)} << shift;
    const auto count = std::popcount(mask);
    return (p - a) + (Upper ? n - count : count);
}

// Both bounds, in ranges of at least one vector and up to 65535 elements.
template<bool Down, class T>
std::pair<std::size_t, std::size_t> bounds(const T* a, std::size_t size, T key) noexcept {
    using namespace narrow;
    const auto k = comparable<T>(splat(key));
    const auto high = splat(std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>{-65536});
    const auto sum = count_short(a, size, [k, high](reg v) {
        const auto less = below<T>(v, k), more = below<T>(k, v);
        return either(Down ? more : less, both(Down ? less : more, high)); // The other bound counts in the high half.
    });
    return {sum & 0xffff, size - (sum >> 16)};
}

} // namespace vibes::detail
#endif // VIBES_NARROW == 32
