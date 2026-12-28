#pragma once

#include "accumulate.hpp"
#include "sequence.hpp"

#if VIBES_AVX512
namespace vibes::detail {

template<class I, class J, class T, class Sum, class Product>
concept integer_dot = same_integers<I, J> && word<std::iter_value_t<I>> && word<T> &&
    (sizeof(T) >= sizeof(std::iter_value_t<I>)) && standard_op<Sum, std::plus, T> &&
    standard_op<Product, std::multiplies, std::iter_value_t<I>> &&
    lane_operation<std::iter_value_t<I>, Product>;

template<word V, word T>
T dot_product(const V* a, const V* b, std::size_t n, T init) {
    constexpr auto w = width<V>;
    // Multiply in the input type before widening. In particular a uint32_t
    // product wraps before conversion to a uint64_t accumulator.
    const auto product = [](__m512i a, __m512i b) {
        return sum_terms<V, T>(binary_lanes<V, std::multiplies<>>(a, b));
    };
    const auto block = [&](std::size_t i) {
        return product(_mm512_loadu_si512(a + i), _mm512_loadu_si512(b + i));
    };
    auto x = _mm512_setzero_si512(), y = x, z = x, t = x;
    std::size_t i = 0;
    for (; n - i >= 4 * w; i += 4 * w) {
        x = add_lanes<T>(x, block(i));
        y = add_lanes<T>(y, block(i + w));
        z = add_lanes<T>(z, block(i + 2 * w));
        t = add_lanes<T>(t, block(i + 3 * w));
    }
    auto sum = add_lanes<T>(add_lanes<T>(x, y), add_lanes<T>(z, t));
    for (; n - i >= w; i += w) sum = add_lanes<T>(sum, block(i));
    if (i != n) {
        const auto m = active(n - i);
        sum = add_lanes<T>(sum, product(load_tail(a + i, m), load_tail(b + i, m)));
    }
    const auto total = horizontal_sum<sizeof(T) == 8>(sum);
    return static_cast<T>(static_cast<std::make_unsigned_t<T>>(init) + total);
}

template<class T, class Op>
inline constexpr bool bit_operation = standard_op<Op, std::bit_or, T> ||
    standard_op<Op, std::bit_xor, T> || standard_op<Op, std::bit_and, T>;

template<class T, class Op>
constexpr T identity_value() {
    if constexpr (standard_op<Op, std::bit_and, T>) return static_cast<T>(~T{0});
    // Adding a negative zero changes no number. A positive one would lose -0.
    if constexpr (std::floating_point<T>) return -T{0};
    return T{0};
}

// Operations whose prefixes may be regrouped. A scan may regroup its additions,
// also in floating point. partial_sum may not.
template<class T, class Op>
inline constexpr bool scan_operation = standard_op<Op, std::plus, T> || (std::integral<T> && bit_operation<T, Op>);

template<class Op, class Unary, word T>
T reduce_words(const T* a, std::size_t n, T init) {
    auto acc = broadcast(identity_value<T, Op>());
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        const auto v = unary_lanes<T, Unary>(_mm512_loadu_si512(a + i));
        acc = binary_lanes<T, Op>(acc, v);
    }
    if constexpr (standard_op<Op, std::plus, T>) {
        using U = std::make_unsigned_t<T>;
        U total = static_cast<U>(init) + horizontal_sum<sizeof(T) == 8>(acc);
        for (; i < n; ++i) total += static_cast<U>(Unary{}(a[i]));
        return static_cast<T>(total);
    } else {
        alignas(64) T lanes[width<T>];
        _mm512_store_si512(lanes, acc);
        for (auto v : lanes) init = Op{}(init, v);
        for (; i < n; ++i) init = Op{}(init, Unary{}(a[i]));
        return init;
    }
}

template<class I, class T>
concept real_accumulator = real_range<I> && std::same_as<T, std::iter_value_t<I>>;

// Only the unordered reductions admit regrouping floating-point additions.
// Seed from actual inputs to avoid introducing an extra positive zero.
template<bool Product, class T>
T reduce_real(const T* a, const T* b, std::size_t n, T init) {
    const auto term = [&](std::size_t i) {
        if constexpr (sizeof(T) == 4) {
            const auto v = _mm512_loadu_ps(a + i);
            if constexpr (Product) return _mm512_mul_ps(v, _mm512_loadu_ps(b + i));
            else return v;
        } else {
            const auto v = _mm512_loadu_pd(a + i);
            if constexpr (Product) return _mm512_mul_pd(v, _mm512_loadu_pd(b + i));
            else return v;
        }
    };
    const auto add = [](auto x, auto y) {
        if constexpr (sizeof(T) == 4) return _mm512_add_ps(x, y);
        else return _mm512_add_pd(x, y);
    };
    constexpr auto w = width<T>;
    auto sum = term(0);
    std::size_t i = w;
    if (n >= 4 * w) {
        auto y = term(w), z = term(2 * w), t = term(3 * w);
        i = 4 * w;
        for (; n - i >= 4 * w; i += 4 * w) {
            sum = add(sum, term(i));
            y = add(y, term(i + w));
            z = add(z, term(i + 2 * w));
            t = add(t, term(i + 3 * w));
        }
        sum = add(add(sum, y), add(z, t));
    }
    for (; n - i >= w; i += w) sum = add(sum, term(i));
    if constexpr (sizeof(T) == 4) init += _mm512_reduce_add_ps(sum);
    else init += _mm512_reduce_add_pd(sum);
    for (; i < n; ++i) {
        if constexpr (Product) init += a[i] * b[i];
        else init += a[i];
    }
    return init;
}

// Shift by D elements across the entire ZMM, including the 128-bit lane
// boundaries. The freed lanes take the last elements of 'prev'.
template<int D, class T>
__m512i shift_in(__m512i x, __m512i prev) {
    constexpr int bytes = D * static_cast<int>(sizeof(T));
    if constexpr (bytes % 8 == 0 && sizeof(T) == 8) return _mm512_alignr_epi64(x, prev, 8 - D);
    else if constexpr (bytes % 4 == 0) return _mm512_alignr_epi32(x, prev, 16 - bytes / 4);
    else return _mm512_alignr_epi8(x, _mm512_alignr_epi32(x, prev, 12), 16 - bytes);
}

template<class T>
void differences(const T* a, T* out, std::size_t n) {
    auto prev = _mm512_setzero_si512();
    const auto block = [&](__m512i x) {
        const auto d = binary_lanes<T, std::minus<>>(x, shift_in<1, T>(x, prev));
        prev = x; // Save the original predecessor even for in-place output.
        return d;
    };
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, block(_mm512_loadu_si512(a + i)));
    if (i != n) {
        const auto mask = active(n - i);
        masked_store(out + i, mask, block(load_tail(a + i, mask)));
    }
}

// Copy the last lane into every lane.
template<class T>
__m512i spread_last(__m512i x) {
    if constexpr (sizeof(T) == 8) return _mm512_permutexvar_epi64(_mm512_set1_epi64(7), x);
    else if constexpr (sizeof(T) == 4) return _mm512_permutexvar_epi32(_mm512_set1_epi32(15), x);
    else if constexpr (sizeof(T) == 2) return _mm512_permutexvar_epi16(_mm512_set1_epi16(31), x);
    else return _mm512_broadcastb_epi8(_mm_srli_si128(_mm512_extracti32x4_epi32(x, 3), 15));
}

// Combine each lane with every earlier lane, doubling the distance.
template<class Op, class T, int D = 1>
__m512i prefix_lanes(__m512i x, __m512i fill) {
    if constexpr (D < static_cast<int>(width<T>))
        return prefix_lanes<Op, T, 2 * D>(binary_lanes<T, Op>(shift_in<D, T>(x, fill), x), fill);
    else return x;
}

template<bool Exclusive, class Op, class Unary, class T>
void prefix_scan(const T* a, T* out, std::size_t n, T init) {
    const auto fill = broadcast(identity_value<T, Op>());
    auto carry = broadcast(init);
    const auto block = [&](__m512i in) {
        // Only the last lane of each local prefix feeds the next block.
        const auto x = prefix_lanes<Op, T>(unary_lanes<T, Unary>(in), fill);
        const auto result = binary_lanes<T, Op>(carry, Exclusive ? shift_in<1, T>(x, fill) : x);
        carry = binary_lanes<T, Op>(carry, spread_last<T>(x));
        return result;
    };
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, block(_mm512_loadu_si512(a + i)));
    if (i != n) {
        const auto mask = active(n - i);
        masked_store(out + i, mask, block(load_tail(a + i, mask)));
    }
}

// Reduce any terms under any operation, for sums that the standard lets us
// regroup and reorder. Four vectors' worth of plain variables, combined lane by
// lane, turn into vector operations if the term and the operation allow it.
template<class T, class Op, class Term>
T reduce_lanes(std::size_t n, T init, Op& op, Term term) {
    constexpr auto lanes = 4 * width<T>;
    alignas(64) T acc[lanes];
    // Without the pragmas both compilers may unroll the inner loops completely
    // first, and then gather the pieces into vectors of mixed width.
#if defined(__clang__)
#define VIBES_KEEP_LOOP _Pragma("clang loop unroll(disable) interleave(disable)")
#elif defined(__GNUC__)
#define VIBES_KEEP_LOOP _Pragma("GCC unroll 1")
#else
#define VIBES_KEEP_LOOP
#endif
    VIBES_KEEP_LOOP
    for (std::size_t j = 0; j < lanes; ++j) acc[j] = term(j);
    std::size_t i = lanes;
    for (; n - i >= lanes; i += lanes) {
        VIBES_KEEP_LOOP
        for (std::size_t j = 0; j < lanes; ++j) acc[j] = op(acc[j], term(i + j));
    }
#undef VIBES_KEEP_LOOP
    for (auto half = lanes / 2; half; half /= 2)
        for (std::size_t j = 0; j < half; ++j) acc[j] = op(acc[j], acc[j + half]);
    init = op(init, acc[0]);
    for (; i < n; ++i) init = op(init, term(i));
    return init;
}

template<class T, class Op>
concept regroups = std::same_as<std::invoke_result_t<Op&, T, T>, T>;
} // namespace vibes::detail
#endif
