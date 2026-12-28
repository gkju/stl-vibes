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

// A merge of two inputs. 'carry' holds the later half of the last pair, so the
// later input head is at least as large as every key in it.
// Floats of one sign order like their bits, or in reverse if Negative, and integer
// lanes need fewer instructions. The zeros are merged elsewhere.
template<class T, bool Down, bool Negative>
struct block_merge {
    using order = sorting::order<T, Down>;
    using lane = std::conditional_t<std::integral<T>, T, std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>>;
    static constexpr auto w = std::ptrdiff_t(width<T>);
    const T *a, *ae, *b, *be;
    T *out, *end;
    __m512i carry;

    block_merge(const T* a0, const T* a1, const T* b0, const T* b1, T* to)
        : a(a0 + std::min(a1 - a0, w)), ae(a1), b(b0), be(b1), out(to),
          end(to + (a1 - a0) + (b1 - b0)), carry(load_up_to(a0, static_cast<std::size_t>(a1 - a0), broadcast(last_key()))) {}

    // Orders after every key of this sign, or is that very key.
    static T last_key() {
        if constexpr (std::integral<T>) return order::last_value();
        else if constexpr (Down == Negative) return order::last_value();
        else return Negative ? -T{0} : T{0};
    }

    [[gnu::always_inline]] bool full() const { return ae - a >= w && be - b >= w; }

    [[gnu::always_inline]] void take(__m512i next) {
        merge_pair<lane_order>(carry, next);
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

    // Merge what is left as if last keys without end followed both inputs, and store
    // only as many as are real. No branch depends on which input runs out first.
    void finish() {
        while (full()) step();
        const T last = last_key();
        const auto padding = broadcast(last);
        while (a != ae || b != be) {
            const auto na = ae - a, nb = be - b;
            const T *x = na ? a : &last, *y = nb ? b : &last;
            const auto second = std::ptrdiff_t{0} - (order::before(*y, *x) | !na);
            const auto from_x = reinterpret_cast<std::uintptr_t>(x), from_y = reinterpret_cast<std::uintptr_t>(y);
            const auto n = std::min(w, na ^ ((na ^ nb) & second));
            auto next = load_first(reinterpret_cast<const T*>(from_x ^ ((from_x ^ from_y) & second)), n, padding);
            a += n & ~second;
            b += n & second;
            merge_pair<lane_order>(carry, next);
            store_rest();
            carry = next;
        }
        store_rest();
    }

private:
    using lane_order = sorting::order<lane, Down != Negative>;

    [[gnu::always_inline]] void store_rest() {
        const auto n = std::min(w, end - out);
        masked_store(out, (bits{1} << n) - 1, carry);
        out += n;
    }

    // Up to one vector, possibly nothing.
    static __m512i load_first(const T* p, std::ptrdiff_t n, __m512i fill) {
        const auto mask = (1u << n) - 1;
        if constexpr (sizeof(T) == 4) return _mm512_mask_loadu_epi32(fill, static_cast<__mmask16>(mask), p);
        else return _mm512_mask_loadu_epi64(fill, static_cast<__mmask8>(mask), p);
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

// Zeros of either sign compare equal, so a merge must keep their order, and the
// set operations must take them from the right input. Equal numbers are otherwise
// identical. Handle the numbers before the zeros, the zeros, and the rest in turn.
// NaN has no place in a sorted range. With Signs the numbers of either sign come
// apart even if there are no zeros between them.
template<class T, bool Down, bool Signs = false, class Blocks, class Host>
void around_zeros(const T* a, const T* ae, const T* b, const T* be, Blocks blocks, Host host) {
    if constexpr (std::floating_point<T>) {
        const auto zeros = [](const T* p, const T* end) {
            const auto n = static_cast<std::size_t>(end - p);
            const auto lo = bound<false, Down>(p, n, T{0});
            return std::pair{p + lo, p + lo + bound<true, Down>(p + lo, n - lo, T{0})};
        };
        const auto [a0, a1] = zeros(a, ae);
        const auto [b0, b1] = zeros(b, be);
        if (Signs || a0 != a1 || b0 != b1) {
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

// One vector of eight elements on each side is slower than a scalar merge.
template<class I>
constexpr bool use_set_blocks(I first, I last) {
    return use_blocks(first, last) && last - first >= 16;
}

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

// Merge from both ends at once, without a branch on which input is next. The two
// ends do not wait for each other. For inputs too short or too narrow for the vectors.
template<bool Down, class T>
void merge_ends(const T* a, const T* ae, const T* b, const T* be, T* out) {
    using order = sorting::order<T, Down>;
    const auto choose = [](const T* x, const T* y, bool second) {
        const auto from = reinterpret_cast<std::uintptr_t>(x), other = reinterpret_cast<std::uintptr_t>(y);
        return *reinterpret_cast<const T*>(from ^ ((from ^ other) & (std::uintptr_t{0} - second)));
    };
    T* end = out + (ae - a) + (be - b);
    // Even if all of them come from one input, it has this many for both ends.
    while (auto steps = std::min(ae - a, be - b) / 2) {
        do {
            const bool front = order::before(*b, *a), back = order::before(be[-1], ae[-1]);
            *out++ = choose(a, b, front);
            *--end = choose(be - 1, ae - 1, back);
            b += front;
            a += !front;
            ae -= back;
            be -= !back;
        } while (--steps);
    }
    std::merge(a, ae, b, be, out, order::before);
}

// The number of keys from which vectors merge faster than merge_ends. Floats have
// to be split around their zeros first.
template<class T>
inline constexpr std::ptrdiff_t merge_vectors_from = sizeof(T) == 8 ? (std::integral<T> ? 64 : 128)
                                                                    : (std::integral<T> ? 16 : 32);

template<bool Down, class T>
void merge_all(const T* a, const T* ae, const T* b, const T* be, T* out) {
    const auto host = [&](const T* x, const T* xe, const T* y, const T* ye) {
        out = std::merge(x, xe, y, ye, out, sorting::order<T, Down>::before);
    };
    around_zeros<T, Down, true>(a, ae, b, be, [&](const T* x, const T* xe, const T* y, const T* ye) {
        if (x == xe || y == ye || (xe - x) + (ye - y) < 8) return host(x, xe, y, ye);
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
    if constexpr (detail::same_lanes<I, J> && detail::ordered_lanes<I, C> && detail::word_output<I, O>) {
        using T = std::iter_value_t<I>;
        constexpr bool down = detail::sorting::sorts_down<C, T>;
        const auto n = ae - a, m = be - b;
        if (!std::is_constant_evaluated() && std::min(n, m) >= 2) {
            const auto merge_with = [&](auto kernel) {
                kernel(std::to_address(a), std::to_address(ae), std::to_address(b), std::to_address(be), std::to_address(out));
                return out + n + m;
            };
            if constexpr (sizeof(T) >= 4)
                if (n + m >= detail::merge_vectors_from<T> && std::min(n, m) >= 8) return merge_with(detail::merge_all<down, T>);
            // Between very different lengths a branch is easy to predict.
            if (n / 4 <= m && m / 4 <= n) return merge_with(detail::merge_ends<down, T>);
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
        if (detail::use_set_blocks(a, ae) && detail::use_set_blocks(b, be))
            return detail::set_output<detail::set_op::intersection>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_intersection(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_union(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks(a, ae) && detail::use_set_blocks(b, be))
            return detail::set_output<detail::set_op::unite>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_union(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks(a, ae) && detail::use_set_blocks(b, be))
            return detail::set_output<detail::set_op::difference>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_difference(a, ae, b, be, out, comp);
}

template<class I, class J, class O, class C = std::less<>>
constexpr O set_symmetric_difference(I a, I ae, J b, J be, O out, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_words<I, J, C> && detail::word_output<I, O>) {
        if (detail::use_set_blocks(a, ae) && detail::use_set_blocks(b, be))
            return detail::set_output<detail::set_op::symmetric>(a, ae, b, be, out, comp);
    }
#endif
    return std::set_symmetric_difference(a, ae, b, be, out, comp);
}

} // namespace vibes
