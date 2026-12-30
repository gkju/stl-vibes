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

// A merge of two inputs of at least one vector each. 'carry' holds the later half
// of the last pair, so the later input head is at least as large as every key in it.
// Floats of one sign order like their bits, or in reverse if Negative, and integer
// lanes need fewer instructions. The zeros are merged elsewhere.
template<class T, bool Down, bool Negative>
struct block_merge {
    using order = sorting::order<T, Down>;
    using lane = std::conditional_t<std::integral<T>, T, std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>>;
    static constexpr auto w = std::ptrdiff_t(width<T>);
    const T *a, *ae, *b, *be;
    T* out;
    __m512i carry;

    block_merge(const T* a0, const T* a1, const T* b0, const T* b1, T* to)
        : a(a0 + w), ae(a1), b(b0), be(b1), out(to), carry(_mm512_loadu_si512(a0)) {}

    [[gnu::always_inline]] bool full() const { return ae - a >= w && be - b >= w; }

    [[gnu::always_inline]] void take(__m512i next) {
        merge_pair<sorting::order<lane, Down != Negative>>(carry, next);
        _mm512_storeu_si512(out, carry);
        out += w;
        carry = next;
    }

    // Consume a vector from the input with the earlier head. Which one that is
    // is unpredictable, so choose it with data instead of a branch, which would
    // cost more than the merge itself.
    [[gnu::always_inline]] void step() {
        const auto second = std::ptrdiff_t{0} - order::before(*b, *a);
        const auto from_a = reinterpret_cast<std::uintptr_t>(a), from_b = reinterpret_cast<std::uintptr_t>(b);
        const auto next = _mm512_loadu_si512(reinterpret_cast<const T*>(from_a ^ ((from_a ^ from_b) & second)));
        a += w & ~second;
        b += w & second;
        take(next);
    }

    void finish() {
        while (full()) step();
        // One input has less than a vector left. Go on while the other is next.
        for (;;) {
            if (a == ae || (b != be && order::before(*b, *a))) {
                std::swap(a, b);
                std::swap(ae, be);
            }
            if (ae - a < w) break;
            const auto next = _mm512_loadu_si512(a);
            a += w;
            take(next);
        }
        alignas(64) T tail[w];
        _mm512_store_si512(tail, carry);
        for (T x : tail) {
            while (a != ae && order::before(*a, x)) *out++ = *a++;
            *out++ = x;
        }
        std::merge(a, ae, b, be, out, order::before);
    }
};

// How many of the first 'count' keys of the merged output come from a.
template<class T, bool Down>
std::ptrdiff_t merge_split(const T* a, std::ptrdiff_t na, const T* b, std::ptrdiff_t nb, std::ptrdiff_t count) {
    auto lo = std::max<std::ptrdiff_t>(0, count - nb), n = std::min(count, na) - lo;
    while (n > 0) {
        const auto i = lo + n / 2;
        const bool more = !sorting::order<T, Down>::before(b[count - i - 1], a[i]);
#if defined(__clang__)
        lo = __builtin_unpredictable(more) ? i + 1 : lo;
        n = __builtin_unpredictable(more) ? n - n / 2 - 1 : n / 2;
#else
        lo = more ? i + 1 : lo;
        n = more ? n - n / 2 - 1 : n / 2;
#endif
    }
    return lo;
}

// Every step of a merge waits for the one before. Find what belongs in each of
// Chains equal parts of the output, and merge the parts side by side. The output
// must not overlap the inputs. Returns false if a part has less than a vector of
// either input.
template<int Chains, bool Down, bool Negative, class T>
bool merge_parts(const T* a, std::ptrdiff_t na, const T* b, std::ptrdiff_t nb, T* out) {
    constexpr auto w = std::ptrdiff_t(width<T>);
    const auto part = (na + nb) / Chains;
    std::ptrdiff_t at[Chains + 1];
    at[0] = 0;
    at[Chains] = na;
    for (int k = 1; k < Chains; ++k) at[k] = merge_split<T, Down>(a, na, b, nb, k * part);
    const auto from_b = [&](int k) { return k == Chains ? nb : k * part - at[k]; };
    for (int k = 0; k < Chains; ++k)
        if (at[k + 1] - at[k] < w || from_b(k + 1) - from_b(k) < w) return false;
    [&]<std::size_t... K>(std::index_sequence<K...>) {
        block_merge<T, Down, Negative> chain[] = {{a + at[K], a + at[K + 1], b + from_b(K), b + from_b(K + 1), out + std::ptrdiff_t(K) * part}...};
        while ((chain[K].full() && ...)) (chain[K].step(), ...);
        (chain[K].finish(), ...);
    }(std::make_index_sequence<Chains>{});
    return true;
}

template<bool Down, bool Negative, class T>
void merge_blocks(const T* a, const T* ae, const T* b, const T* be, T* out) {
    const auto na = ae - a, nb = be - b;
    const auto vectors = (na + nb) / std::ptrdiff_t(width<T>);
    if (vectors >= 64 && merge_parts<4, Down, Negative>(a, na, b, nb, out)) return;
    if (vectors >= 16 && merge_parts<2, Down, Negative>(a, na, b, nb, out)) return;
    block_merge<T, Down, Negative>(a, ae, b, be, out).finish();
}

template<bool Down, class T>
std::pair<const T*, const T*> zeros(const T* p, const T* end) {
    const auto n = static_cast<std::size_t>(end - p);
    const auto lo = bound<false, Down>(p, n, T{0});
    return {p + lo, p + lo + bound<true, Down>(p + lo, n - lo, T{0})};
}

// Zeros of either sign compare equal, so a merge must keep their order. Equal numbers
// are otherwise identical. Merge the numbers before the zeros, the zeros, and the rest
// in turn. The numbers of either sign come apart even if there are no zeros between them.
template<bool Down, class T, class Blocks, class Host>
void around_zeros(const T* a, const T* ae, const T* b, const T* be, Blocks blocks, Host host) {
    if constexpr (std::floating_point<T>) {
        const auto [a0, a1] = zeros<Down>(a, ae);
        const auto [b0, b1] = zeros<Down>(b, be);
        blocks(a, a0, b, b0);
        host(a0, a1, b0, b1);
        blocks(a1, ae, b1, be);
    } else {
        blocks(a, ae, b, be);
    }
}

enum class set_op { intersection, difference, unite, symmetric, includes };

template<class T>
void emit(T*& dest, __m512i x, bits mask) {
    if (mask) {
        compress(dest, mask, x);
        dest += std::popcount(mask);
    }
}

// Lanes that are equal, or where one is NaN.
template<class T>
bits matches_or_nan(__m512i a, __m512i b) {
    if constexpr (std::same_as<T, float>) return _mm512_cmp_ps_mask(_mm512_castsi512_ps(a), _mm512_castsi512_ps(b), _CMP_EQ_UQ);
    else if constexpr (std::same_as<T, double>) return _mm512_cmp_pd_mask(_mm512_castsi512_pd(a), _mm512_castsi512_pd(b), _CMP_EQ_UQ);
    else return matches<T>(a, b);
}

template<std::floating_point T>
bool any_nan(const T* p, const T* end) {
    constexpr auto w = std::ptrdiff_t(width<T>);
    bits found = 0;
    // One comparison looks at two vectors.
    for (; end - p >= 2 * w; p += 2 * w) found |= sorting::unordered<T>(_mm512_loadu_si512(p), _mm512_loadu_si512(p + w));
    const auto n = static_cast<std::size_t>(end - p);
    const auto some = [](const T* from, std::size_t count) {
        const bits mask = (bits{1} << count) - 1; // count may be 0.
        if constexpr (sizeof(T) == 4) return _mm512_maskz_loadu_epi32(static_cast<__mmask16>(mask), from);
        else return _mm512_maskz_loadu_epi64(static_cast<__mmask8>(mask), from);
    };
    if (n <= w) {
        const auto v = some(p, n);
        return found | sorting::unordered<T>(v, v);
    }
    return found | sorting::unordered<T>(_mm512_loadu_si512(p), some(p + w, n - w));
}

// In the first four vectors.
template<std::floating_point T>
bool any_nan_in_four(const T* p) {
    const auto v = [p](std::size_t i) { return _mm512_loadu_si512(p + i * width<T>); };
    return sorting::unordered<T>(v(0), v(1)) | sorting::unordered<T>(v(2), v(3));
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

template<class T>
struct set_state {
    const T *a, *b;
    T* out;
    bool included = true;
};

// Deal with a full window from each input. A window ends at the earlier
// of the two last keys. This consumes at least one full vector per step.
// Stops before a repeated key, even across a window boundary, because it needs multiset
// semantics. Also stops before NaN, which has no place in a sorted range. Either
// way, std would have got to the same place by then and can go on from there.
template<set_op Op, bool Down, class T>
[[gnu::always_inline]] inline set_state<T> set_blocks(const T* a, const T* ae, const T* b, const T* be, T* out) {
    using order = sorting::order<T, Down>;
    constexpr auto w = std::ptrdiff_t(width<T>);
    constexpr bool union_like = Op == set_op::unite || Op == set_op::symmetric;
    constexpr bool keep_left = union_like || Op == set_op::difference;
    const auto has_nan = [](const T* p) {
        if constexpr (std::floating_point<T>) {
            const auto v = _mm512_loadu_si512(p);
            return sorting::unordered<T>(v, v) != 0;
        } else return false;
    };
    // An intersection reads what it skips only to look for NaN. Four blocks at a time, that
    // costs no more than skipping them one by one without looking.
    constexpr bool leap = std::floating_point<T> && Op == set_op::intersection;
    while (ae - a > w && be - b > w) {
        if (order::before(a[w - 1], *b)) {
            if constexpr (leap) if (ae - a > 4 * w && order::before(a[4 * w - 1], *b)) {
                if (any_nan_in_four(a)) [[unlikely]] break;
                a += 4 * w;
                continue;
            }
            if (has_nan(a)) [[unlikely]] break;
            if constexpr (keep_left) {
                _mm512_storeu_si512(out, _mm512_loadu_si512(a));
                out += w;
            }
            a += w;
            continue;
        }
        if (order::before(b[w - 1], *a)) {
            if constexpr (leap) if (be - b > 4 * w && order::before(b[4 * w - 1], *a)) {
                if (any_nan_in_four(b)) [[unlikely]] break;
                b += 4 * w;
                continue;
            }
            if (has_nan(b)) [[unlikely]] break;
            if constexpr (Op == set_op::includes) return {a, b, out, false};
            if constexpr (union_like) {
                _mm512_storeu_si512(out, _mm512_loadu_si512(b));
                out += w;
            }
            b += w;
            continue;
        }
        auto x = _mm512_loadu_si512(a), y = _mm512_loadu_si512(b);
        if (matches_or_nan<T>(x, _mm512_loadu_si512(a + 1)) ||
            matches_or_nan<T>(y, _mm512_loadu_si512(b + 1))) break;
        const auto limit = broadcast(order::before(a[w - 1], b[w - 1]) ? a[w - 1] : b[w - 1]);
        const auto left = active(w) & ~order::after(x, limit);
        const auto right = active(w) & ~order::after(y, limit);
        const auto na = std::popcount(left), nb = std::popcount(right);
        // Before 'includes' compares nb with a count from the merge. After that, Clang
        // would take the other count, and each step would wait for the last merge.
        const auto a_next = a + na, b_next = b + nb;
#ifdef __AVX512VP2INTERSECT__
        if constexpr (!union_like) {
            using mask = std::conditional_t<sizeof(T) == 4, __mmask16, __mmask8>;
            mask ma, mb;
            if constexpr (sizeof(T) == 4) _mm512_2intersect_epi32(x, y, &ma, &mb);
            else if constexpr (Op == set_op::includes) _mm512_2intersect_epi64(x, y, &ma, &mb);
            else _mm512_2intersect_epi64(y, x, &mb, &ma); // GCC 15.2 can't compile it if only its first result is used.
            if constexpr (Op == set_op::includes) {
                if (right & ~bits{mb}) return {a, b, out, false};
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
                if (std::popcount(second) != nb) return {a, b, out, false};
            } else {
                const auto keep = Op == set_op::intersection ? second :
                    live & ~(second | (Op == set_op::symmetric ? second >> 1 : 0));
                emit(out, x, keep & active(w));
                emit(out, y, keep >> w);
            }
        }
        a = a_next;
        b = b_next;
    }
    return {a, b, out};
}

// The set operations must take zeros from the right input, so std gets those. If there
// are some, the numbers before them, the zeros and the rest are handled in turn. NaN can
// hide where the zeros are, but only if it is next to a border or in the part before it.
// The answer is false if a doesn't include b.
template<set_op Op, bool Down, class T>
bool set_all(const T* a, const T* ae, const T* b, const T* be, T*& out) {
    const auto blocks = [&](const T* xe, const T* ye) {
        const auto now = set_blocks<Op, Down>(a, xe, b, ye, out);
        a = now.a;
        b = now.b;
        out = now.out;
        return now.included;
    };
    const auto rest = [&](const T* x, const T* xe, const T* y, const T* ye) {
        if constexpr (Op == set_op::includes) return set_rest<Op, Down>(x, xe, y, ye, out);
        else return out = set_rest<Op, Down>(x, xe, y, ye, out), true;
    };
    if constexpr (std::floating_point<T>) {
        const auto [a0, a1] = zeros<Down>(a, ae);
        const auto [b0, b1] = zeros<Down>(b, be);
        if (a0 != a1 || b0 != b1) {
            const auto nan_at = [](const T* p, const T* end) { return p != end && *p != *p; };
            const auto only_zeros = [&](const T* p, const T* p1, const T* end) {
                return !nan_at(p1, end) && (p == p1 || (p1[-1] == 0 && !any_nan(p, p1)));
            };
            if (nan_at(a0, ae) || nan_at(b0, be)) return rest(a, ae, b, be);
            if (!blocks(a0, b0)) return false;
            if (any_nan(a, a0) || any_nan(b, b0)) return rest(a, ae, b, be);
            if (!rest(a, a0, b, b0)) return false;
            a = a0;
            b = b0;
            if (!only_zeros(a, a1, ae) || !only_zeros(b, b1, be)) return rest(a, ae, b, be);
            if (!rest(a, a1, b, b1)) return false;
            a = a1;
            b = b1;
        }
    }
    return blocks(ae, be) && rest(a, ae, b, be);
}

template<class I, class J, class C>
concept ordered_words = same_lanes<I, J> && ordered_lanes<I, C> && sizeof(std::iter_value_t<I>) >= 4;

template<class I, class J>
concept word_output = same_lanes<I, J>;

// Short inputs are faster with std. Floats need more keys than integers, because they
// are searched for zeros first. For them the sum of both lengths decides, as a short
// input lets whole vectors of a long one be skipped.
template<set_op Op, class I, class J>
constexpr bool use_set_blocks(I a, I ae, J b, J be) {
    using T = std::iter_value_t<I>;
    if (!use_blocks(a, ae) || !use_blocks(b, be)) return false;
    if (Op != set_op::includes && (ae - a < 16 || be - b < 16)) return false;
    constexpr auto least = Op == set_op::includes ? 64 : 4 * std::ptrdiff_t(width<T>);
    return !std::floating_point<T> || (ae - a) + (be - b) > least;
}

template<set_op Op, class I, class J, class O, class C>
O set_output(I a, I ae, J b, J be, O out, C) {
    using T = std::iter_value_t<I>;
    constexpr bool down = sorting::sorts_down<C, T>;
    auto* const p = std::to_address(out);
    auto* end = p;
    set_all<Op, down>(std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be), end);
    return end == p ? out : out + (end - p);
}

template<bool Down, class T>
void merge_all(const T* a, const T* ae, const T* b, const T* be, T* out) {
    const auto host = [&](const T* x, const T* xe, const T* y, const T* ye) {
        out = std::merge(x, xe, y, ye, out, sorting::order<T, Down>::before);
    };
    around_zeros<Down>(a, ae, b, be, [&](const T* x, const T* xe, const T* y, const T* ye) {
        constexpr auto w = static_cast<std::ptrdiff_t>(width<T>);
        if (xe - x < w || ye - y < w) return host(x, xe, y, ye);
        if (std::floating_point<T> && *x < 0) merge_blocks<Down, true>(x, xe, y, ye, out);
        else merge_blocks<Down, false>(x, xe, y, ye, out);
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
        if (detail::use_set_blocks<detail::set_op::includes>(a, ae, b, be)) {
            using T = std::iter_value_t<I>;
            T* out = nullptr; // Not used.
            return detail::set_all<detail::set_op::includes, detail::sorting::sorts_down<C, T>>(
                std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be), out);
        }
    }
#endif
    return std::includes(a, ae, b, be, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_intersection(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks<detail::set_op::intersection>(a, ae, b, be))
            return detail::set_output<detail::set_op::intersection>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_intersection(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_union(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks<detail::set_op::unite>(a, ae, b, be))
            return detail::set_output<detail::set_op::unite>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_union(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks<detail::set_op::difference>(a, ae, b, be))
            return detail::set_output<detail::set_op::difference>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_difference(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_symmetric_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks<detail::set_op::symmetric>(a, ae, b, be))
            return detail::set_output<detail::set_op::symmetric>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_symmetric_difference(a, ae, b, be, out, comp);
}

} // namespace vibes
