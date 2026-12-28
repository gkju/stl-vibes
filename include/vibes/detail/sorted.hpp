#pragma once

#include "search.hpp"

namespace vibes::detail {

#if VIBES_AVX512
// Merge two sorted vectors by making one bitonic sequence, splitting it
// into the low and high halves, and finishing both halves independently.
// Always inline: GCC otherwise calls it with both vectors in memory.
template<class Order>
[[gnu::always_inline]] inline void merge_pair(__m512i& a, __m512i& b) {
    constexpr auto w = Order::lanes;
    b = sorting::swap_lanes<typename Order::key, w - 1>(b);
    Order::exchange(a, b);
    a = sorting::merge_lanes<Order, w / 2>(a);
    b = sorting::merge_lanes<Order, w / 2>(b);
}

template<class T, bool Down>
void merge_blocks(const T* a, const T* ae, const T* b, const T* be, T* out) {
    using order = sorting::order<T, Down>;
    constexpr auto w = std::ptrdiff_t(width<T>);
    auto carry = _mm512_loadu_si512(a);
    a += w;
    // The later input head is at least as large as every retained key.
    // Always consume a block from the earlier head.
    // Which head is earlier is unpredictable, so choose with data instead of a
    // branch, which would cost more than the merge itself.
    while (ae - a >= w && be - b >= w) {
        const auto second = std::ptrdiff_t{0} - order::before(*b, *a);
        const auto from_a = reinterpret_cast<std::uintptr_t>(a), from_b = reinterpret_cast<std::uintptr_t>(b);
        auto next = _mm512_loadu_si512(reinterpret_cast<const T*>(from_a ^ ((from_a ^ from_b) & second)));
        a += w & ~second;
        b += w & second;
        merge_pair<order>(carry, next);
        _mm512_storeu_si512(out, carry);
        out += w;
        carry = next;
    }
    // One input has less than a vector left. Go on while the other is next.
    for (;;) {
        if (a == ae || (b != be && order::before(*b, *a))) {
            std::swap(a, b);
            std::swap(ae, be);
        }
        if (ae - a < w) break;
        auto next = _mm512_loadu_si512(a);
        a += w;
        merge_pair<order>(carry, next);
        _mm512_storeu_si512(out, carry);
        out += w;
        carry = next;
    }
    alignas(64) T tail[w];
    _mm512_store_si512(tail, carry);
    for (T x : tail) {
        while (a != ae && order::before(*a, x)) *out++ = *a++;
        *out++ = x;
    }
    std::merge(a, ae, b, be, out, order::before);
}

// Zeros of either sign compare equal, so a merge must keep their order, and the
// set operations must take them from the right input. Equal numbers are otherwise
// identical. Handle the numbers before the zeros, the zeros, and the rest in turn.
// NaN has no place in a sorted range.
template<class T, bool Down, class Blocks, class Host>
void around_zeros(const T* a, const T* ae, const T* b, const T* be, Blocks blocks, Host host) {
    if constexpr (std::floating_point<T>) {
        const auto zeros = [](const T* p, const T* end) {
            const auto n = static_cast<std::size_t>(end - p);
            const auto lo = bound<false, Down>(p, n, T{0});
            return std::pair{p + lo, p + lo + bound<true, Down>(p + lo, n - lo, T{0})};
        };
        const auto [a0, a1] = zeros(a, ae);
        const auto [b0, b1] = zeros(b, be);
        if (a0 != a1 || b0 != b1) {
            blocks(a, a0, b, b0);
            host(a0, a1, b0, b1);
            blocks(a1, ae, b1, be);
            return;
        }
    }
    blocks(a, ae, b, be);
}

enum class set_op { intersection, difference, unite, symmetric, includes };

template<class T>
void emit(T*& dest, __m512i x, bits mask) {
    if (mask) {
        compress(dest, mask, x);
        dest += std::popcount(mask);
    }
}

template<set_op Op, bool Down, class T>
auto set_rest(const T* a, const T* ae, const T* b, const T* be, T* out) {
    using order = sorting::order<T, Down>;
    if constexpr (Op == set_op::intersection) return std::set_intersection(a, ae, b, be, out, order::before);
    if constexpr (Op == set_op::difference) return std::set_difference(a, ae, b, be, out, order::before);
    if constexpr (Op == set_op::unite) return std::set_union(a, ae, b, be, out, order::before);
    if constexpr (Op == set_op::symmetric) return std::set_symmetric_difference(a, ae, b, be, out, order::before);
    if constexpr (Op == set_op::includes) return std::includes(a, ae, b, be, order::before);
}

// Deal with a full window from each input. A window ends at the earlier
// of the two last keys. This consumes at least one full vector per step.
// A repeated key, even across a window boundary, needs multiset semantics.
template<set_op Op, bool Down, class T>
auto set_blocks(const T* a, const T* ae, const T* b, const T* be, T* out) {
    using order = sorting::order<T, Down>;
    constexpr auto w = std::ptrdiff_t(width<T>);
    constexpr bool union_like = Op == set_op::unite || Op == set_op::symmetric;
    constexpr bool keep_left = union_like || Op == set_op::difference;
    while (ae - a > w && be - b > w) {
        if (order::before(a[w - 1], *b)) {
            if constexpr (keep_left) {
                _mm512_storeu_si512(out, _mm512_loadu_si512(a));
                out += w;
            }
            a += w;
            continue;
        }
        if (order::before(b[w - 1], *a)) {
            if constexpr (Op == set_op::includes) return false;
            if constexpr (union_like) {
                _mm512_storeu_si512(out, _mm512_loadu_si512(b));
                out += w;
            }
            b += w;
            continue;
        }
        auto x = _mm512_loadu_si512(a), y = _mm512_loadu_si512(b);
        if (matches<T>(x, _mm512_loadu_si512(a + 1)) ||
            matches<T>(y, _mm512_loadu_si512(b + 1))) break;
        const auto limit = broadcast(order::before(a[w - 1], b[w - 1]) ? a[w - 1] : b[w - 1]);
        const auto left = active(w) & ~order::after(x, limit);
        const auto right = active(w) & ~order::after(y, limit);
        const auto na = std::popcount(left), nb = std::popcount(right);
#ifdef __AVX512VP2INTERSECT__
        if constexpr (!union_like) {
            using mask = std::conditional_t<sizeof(T) == 4, __mmask16, __mmask8>;
            mask ma, mb;
            if constexpr (sizeof(T) == 4) _mm512_2intersect_epi32(x, y, &ma, &mb);
            else _mm512_2intersect_epi64(x, y, &ma, &mb);
            if constexpr (Op == set_op::includes) {
                if (right & ~bits{mb}) return false;
            } else {
                emit(out, x, left & (Op == set_op::intersection ? bits{ma} : ~bits{ma}));
            }
        } else
#endif
        {
            // With unique input keys each repeated value in the merged
            // sequence occurs exactly twice. Pair masks span both registers.
            if constexpr (Op == set_op::difference) break;
            merge_pair<order>(x, y);
            const auto prior = [](__m512i v, __m512i prev) {
                if constexpr (sizeof(T) == 4) return _mm512_alignr_epi32(v, prev, 15);
                else return _mm512_alignr_epi64(v, prev, 7);
            };
            const auto live = active(na + nb);
            const bits second = ((matches<T>(x, prior(x, x)) & ~bits{1}) |
                                 (matches<T>(y, prior(y, x)) << w)) & live;
            if constexpr (Op == set_op::includes) {
                if (std::popcount(second) != nb) return false;
            } else {
                const auto keep = Op == set_op::intersection ? second :
                    live & ~(second | (Op == set_op::symmetric ? second >> 1 : 0));
                emit(out, x, keep & active(w));
                emit(out, y, keep >> w);
            }
        }
        a += na;
        b += nb;
    }
    return set_rest<Op, Down>(a, ae, b, be, out);
}

template<class I, class J, class C>
concept ordered_words = same_lanes<I, J> && ordered_lanes<I, C> && sizeof(std::iter_value_t<I>) >= 4;

template<class I, class J>
concept word_output = same_lanes<I, J>;

template<set_op Op, class I, class J, class O, class C>
O set_output(I a, I ae, J b, J be, O out, C) {
    using T = std::iter_value_t<I>;
    constexpr bool down = sorting::sorts_down<C, T>;
    auto* const p = std::to_address(out);
    auto* end = p;
    around_zeros<T, down>(std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be),
        [&](const T* x, const T* xe, const T* y, const T* ye) { end = set_blocks<Op, down>(x, xe, y, ye, end); },
        [&](const T* x, const T* xe, const T* y, const T* ye) { end = set_rest<Op, down>(x, xe, y, ye, end); });
    return end == p ? out : out + (end - p);
}

template<bool Down, class T>
bool includes_blocks(const T* a, const T* ae, const T* b, const T* be) {
    bool all = true;
    const auto part = [&](const T* x, const T* xe, const T* y, const T* ye) {
        all = all && set_blocks<set_op::includes, Down>(x, xe, y, ye, static_cast<T*>(nullptr));
    };
    around_zeros<T, Down>(a, ae, b, be, part, [&](const T* x, const T* xe, const T* y, const T* ye) {
        all = all && set_rest<set_op::includes, Down>(x, xe, y, ye, static_cast<T*>(nullptr));
    });
    return all;
}

template<bool Down, class T>
void merge_all(const T* a, const T* ae, const T* b, const T* be, T* out) {
    const auto host = [&](const T* x, const T* xe, const T* y, const T* ye) {
        out = std::merge(x, xe, y, ye, out, sorting::order<T, Down>::before);
    };
    around_zeros<T, Down>(a, ae, b, be, [&](const T* x, const T* xe, const T* y, const T* ye) {
        constexpr auto w = static_cast<std::ptrdiff_t>(width<T>);
        if (xe - x < w || ye - y < w) return host(x, xe, y, ye);
        merge_blocks<T, Down>(x, xe, y, ye, out);
        out += (xe - x) + (ye - y);
    }, host);
}
#endif
} // namespace vibes::detail

namespace vibes {

template<class I, class J, class O, class C = std::less<>>
constexpr O merge(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be)) {
            using T = std::iter_value_t<I>;
            detail::merge_all<detail::sorting::sorts_down<C, T>>(
                std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be), std::to_address(out));
            return out + (ae - a) + (be - b);
        }
    }
#endif
    return std::merge(a, ae, b, be, out, comp);
}

template<class I, class C = std::less<>>
void inplace_merge(I first, I middle, I last, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, I, C>) {
        if (detail::use_blocks(first, middle) && detail::use_blocks(middle, last)) {
            if (!comp(*middle, middle[-1])) return;
            using T = std::iter_value_t<I>;
            const auto n = last - first;
            std::unique_ptr<T[]> temp(new (std::nothrow) T[n]);
            if (temp) {
                vibes::merge(first, middle, middle, last, temp.get(), comp);
                std::copy_n(temp.get(), n, first);
                return;
            }
        }
    }
#endif
    std::inplace_merge(first, middle, last, comp);
}

template<class I, class J, class C = std::less<>>
constexpr bool includes(I a, I ae, J b, J be, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be)) {
            using T = std::iter_value_t<I>;
            return detail::includes_blocks<detail::sorting::sorts_down<C, T>>(
                std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be));
        }
    }
#endif
    return std::includes(a, ae, b, be, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_intersection(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be))
            return detail::set_output<detail::set_op::intersection>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_intersection(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_union(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be))
            return detail::set_output<detail::set_op::unite>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_union(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be))
            return detail::set_output<detail::set_op::difference>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_difference(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_symmetric_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_blocks(a, ae) && detail::use_blocks(b, be))
            return detail::set_output<detail::set_op::symmetric>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_symmetric_difference(a, ae, b, be, out, comp);
}

} // namespace vibes
