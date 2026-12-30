#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>

// std::vector<bool> packs its elements, but libstdc++ still counts and searches
// them one at a time. Its iterators expose the word and the bit offset. Other
// libraries keep their own algorithms, and libc++ already works on whole words.
#if defined(__GLIBCXX__) && !defined(_GLIBCXX_DEBUG)
#define VIBES_BIT_VECTOR 1
#else
#define VIBES_BIT_VECTOR 0
#endif

namespace vibes::detail {
#ifdef _LIBCPP_VERSION
// Its iterators name the vector, so every allocator has its own. No other iterator over bools is its own pointer.
template<class I>
concept bit_range = std::same_as<typename std::iterator_traits<I>::value_type, bool> &&
                    std::same_as<typename std::iterator_traits<I>::pointer, I>;
// It turns the value to find into a bool, so 2 would find true. Compare such values one by one.
template<class I, class T>
concept value_beside_bits = bit_range<I> && !std::same_as<T, bool> && !std::same_as<T, std::iter_reference_t<I>>;
#else
template<class I>
concept bit_range = std::same_as<I, std::vector<bool>::iterator> ||
                    std::same_as<I, std::vector<bool>::const_iterator>;
#endif

// libc++ compares bits wrongly if the ranges start at different places in a word. Versions 21 and 22
// do, and 20 doesn't. It only takes that path for std::equal_to, so any other type avoids it.
#if defined(_LIBCPP_VERSION) && _LIBCPP_VERSION >= 210000
#define VIBES_WRONG_BIT_EQUAL 1
template<class P>
constexpr auto other_type(P& pred) {
    return [&pred](auto&& x, auto&& y) -> bool {
        return std::invoke(pred, std::forward<decltype(x)>(x), std::forward<decltype(y)>(y));
    };
}
#else
#define VIBES_WRONG_BIT_EQUAL 0
#endif
} // namespace vibes::detail

#if VIBES_BIT_VECTOR
namespace vibes::detail {

using bit_word = std::remove_cvref_t<decltype(*std::vector<bool>::const_iterator{}._M_p)>;
inline constexpr unsigned word_bits = 8 * sizeof(bit_word);

// Bits below 'n', for n less than the word size.
constexpr bit_word low_bits(unsigned n) { return (bit_word{1} << n) - 1; }

template<bit_range I>
std::iter_difference_t<I> count_ones(I first, I last) {
    std::iter_difference_t<I> total = 0;
    const auto *p = first._M_p, *end = last._M_p;
    // Take away what the first word holds before the range, and add what the
    // last word holds inside it. An offset of zero reads neither word.
    if (first._M_offset) total -= std::popcount(*p & low_bits(first._M_offset));
    for (; p != end; ++p) total += std::popcount(*p);
    if (last._M_offset) total += std::popcount(*p & low_bits(last._M_offset));
    return total;
}

template<bit_range I>
I find_bit(I first, I last, bool value) {
    const bit_word flip = value ? 0 : ~bit_word{0};
    const auto *p = first._M_p, *const start = p, *end = last._M_p;
    if (first == last) return last;
    auto live = ~low_bits(first._M_offset);
    for (; p != end; ++p, live = ~bit_word{0})
        if (const auto hits = (*p ^ flip) & live)
            return first + ((p - start) * std::ptrdiff_t{word_bits} + std::countr_zero(hits) - std::ptrdiff_t{first._M_offset});
    if (last._M_offset)
        if (const auto hits = (*p ^ flip) & live & low_bits(last._M_offset))
            return first + ((p - start) * std::ptrdiff_t{word_bits} + std::countr_zero(hits) - std::ptrdiff_t{first._M_offset});
    return last;
}

// The next 64 or fewer bits from an offset. Reads the second word only if some of
// those bits are in it.
inline bit_word bits_at(const bit_word* p, unsigned offset, unsigned n) {
    const auto low = *p >> offset;
    const auto have = word_bits - offset;
    return n > have ? low | p[1] << have : low;
}

template<bit_range I, bit_range J>
bool same_bits(I a, I ae, J b) {
    const bit_word *p = a._M_p, *q = b._M_p;
    auto n = ae - a;
    for (; n >= std::ptrdiff_t{word_bits}; n -= word_bits, ++p, ++q)
        if (bits_at(p, a._M_offset, word_bits) != bits_at(q, b._M_offset, word_bits)) return false;
    if (!n) return true;
    const auto rest = static_cast<unsigned>(n);
    return !((bits_at(p, a._M_offset, rest) ^ bits_at(q, b._M_offset, rest)) & low_bits(rest));
}

} // namespace vibes::detail
#endif
