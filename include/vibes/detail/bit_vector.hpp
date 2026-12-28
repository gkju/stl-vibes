#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <type_traits>
#include <vector>

// std::vector<bool> packs its elements, but libstdc++ still counts and searches
// them one at a time. Its iterators expose the word and the bit offset. Other
// libraries keep their own algorithms, and libc++ already works on whole words.
#if defined(__GLIBCXX__) && !defined(_GLIBCXX_DEBUG)
#define VIBES_BIT_VECTOR 1
#else
#define VIBES_BIT_VECTOR 0
#endif

#if VIBES_BIT_VECTOR
namespace vibes::detail {

template<class I>
concept bit_range = std::same_as<I, std::vector<bool>::iterator> ||
                    std::same_as<I, std::vector<bool>::const_iterator>;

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

} // namespace vibes::detail
#endif
