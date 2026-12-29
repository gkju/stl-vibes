#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

// A hash of bytes for the tables, inline and short, because most keys are. Like
// std::hash it has no secret, so it doesn't protect from keys chosen to collide.
namespace vibes::detail::hashing {

#if defined(__SIZEOF_INT128__) || (defined(_MSC_VER) && defined(_M_X64))
#define VIBES_WIDE_PRODUCT 1

// The low half of a 128-bit product xor the high half.
inline std::uint64_t fold(std::uint64_t a, std::uint64_t b) noexcept {
#if defined(__SIZEOF_INT128__)
    __extension__ using wide = unsigned __int128;
    const wide p = static_cast<wide>(a) * b;
    return static_cast<std::uint64_t>(p) ^ static_cast<std::uint64_t>(p >> 64);
#else
    std::uint64_t high;
    const std::uint64_t low = _umul128(a, b, &high);
    return low ^ high;
#endif
}

template<class Word>
std::uint64_t load(const unsigned char* p) noexcept {
    Word w;
    std::memcpy(&w, p, sizeof w);
    return w;
}

inline std::uint64_t hash_bytes(const void* bytes, std::size_t n) noexcept {
    // Odd numbers with about as many ones as zeros: binary digits of the square roots of 2, 3, 5 and 7.
    constexpr std::uint64_t k0 = 0x6a09e667f3bcc909, k1 = 0xbb67ae8584caa73b, k2 = 0x3c6ef372fe94f82b, k3 = 0xa54ff53a5f1d36f1;
    const auto* p = static_cast<const unsigned char*>(bytes);
    if (n <= 16) [[likely]] {
        std::uint64_t a, b;
        if (n >= 4) [[likely]] {
            // Four loads that cover 4 to 16 bytes, so different lengths need no branches.
            const std::size_t inner = n >> 3 << 2;
            a = load<std::uint32_t>(p) << 32 | load<std::uint32_t>(p + inner);
            b = load<std::uint32_t>(p + n - 4) << 32 | load<std::uint32_t>(p + n - 4 - inner);
        } else {
            a = n ? std::uint64_t{p[0]} << 16 | std::uint64_t{p[n >> 1]} << 8 | p[n - 1] : 0;
            b = 0;
        }
        return fold(fold(a ^ k1, b ^ k0) ^ k2, n ^ k3);
    }
    std::size_t left = n;
    std::uint64_t h = k0;
    if (left > 48) {
        std::uint64_t h1 = k1, h2 = k2;
        do {
            h = fold(load<std::uint64_t>(p) ^ k1, load<std::uint64_t>(p + 8) ^ h);
            h1 = fold(load<std::uint64_t>(p + 16) ^ k2, load<std::uint64_t>(p + 24) ^ h1);
            h2 = fold(load<std::uint64_t>(p + 32) ^ k3, load<std::uint64_t>(p + 40) ^ h2);
            p += 48;
            left -= 48;
        } while (left > 48);
        h ^= h1 ^ h2;
    }
    for (; left > 16; p += 16, left -= 16) h = fold(load<std::uint64_t>(p) ^ k1, load<std::uint64_t>(p + 8) ^ h);
    // The last 16 bytes, some of them perhaps for the second time, at the same time as those before.
    const std::uint64_t end = fold(load<std::uint64_t>(p + left - 16) ^ k2, load<std::uint64_t>(p + left - 8) ^ k3);
    return fold(h ^ k2, end ^ n ^ k3);
}
#else
#define VIBES_WIDE_PRODUCT 0
#endif

} // namespace vibes::detail::hashing
