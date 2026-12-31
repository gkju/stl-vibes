#pragma once

#include "narrow.hpp"

#include <algorithm>
#include <array>

// The search in one node of a tree, and in a group of a hash table, for processors
// without AVX-512. bminus_nodes.hpp and hash_table.hpp describe what each step is for.

#if VIBES_NARROW
namespace vibes::detail::narrow {

// Hides from the compiler that x can only be one of two values, or it may make a branch.
template<class I>
I no_branch(I x) noexcept {
#if defined(__GNUC__)
    asm("" : "+r"(x));
#endif
    return x;
}

// One bit for each of N readable cells whose bytes are those of q.
template<int N, class T>
std::uint32_t match_cells(const T* a, T q) noexcept {
    using word = std::conditional_t<sizeof(T) == 4, std::int32_t, std::int64_t>;
    const reg v = splat(raw(q));
    return cells_of<word, N, true>([&](int i) { return equal<word>(load(a + i), v); });
}

#if VIBES_NARROW == 32
// Each 64-bit comparison has identical 32-bit halves. Pack them down
// to one byte per cell. For rank and presence the order of the bits
// does not matter, provided the final cell stays last.
template<class Test>
[[gnu::always_inline]] inline std::uint32_t mask_qwords(Test test) noexcept {
    const auto eight = [&](int i) { return pack4(test(i), test(i + 4)); };
    const auto first = pack4(eight(0), eight(8));
    const auto last = pack4(eight(16), eight(24));
    return static_cast<std::uint32_t>(_mm256_movemask_epi8(pack2(first, last)));
}

// The root can have very few children. Compare its live groups in
// parallel without waiting for a scalar search to select a group.
template<bool Inclusive, bool Up, class T>
[[gnu::always_inline]] inline int rank_root(const T* a, int count, T q) noexcept {
    static_assert(sizeof(T) == 8);
    using order = before<T, Inclusive, Up>;
    const auto v = comparable<T>(splat(q));
    const auto test = [&](int i) { return order::test(comparable<T>(load(a + i)), v); };
    int rank;
    if (count <= 8) {
        const auto mask = cells_of<T, 8, false>(test);
        rank = std::popcount(order::inverts ? mask ^ 255u : mask);
    } else if (count <= 16) {
        // Two bytes per comparison after two packs.
        const auto first = pack4(test(0), test(4));
        const auto last = pack4(test(8), test(12));
        const auto mask = static_cast<std::uint32_t>(_mm256_movemask_epi8(pack4(first, last)));
        rank = std::popcount(order::inverts ? ~mask : mask) / 2;
    } else {
        const auto mask = mask_qwords(test);
        rank = std::popcount((order::inverts ? ~mask : mask) & 0x7fffffffu);
    }
    return Inclusive ? std::min(rank, count) : rank;
}

template<class T>
[[gnu::always_inline]] inline bool has_qword(const T* a, T q) noexcept {
    static_assert(sizeof(T) == 8);
    const auto v = splat(q);
    const auto mask = mask_qwords([&](int i) { return equal<T>(load(a + i), v); });
    return (mask & 0x7fffffffu) != 0; // The last cell holds the count.
}
#endif

// Where the block of 8 among 32 sorted cells starts that q belongs in. Its last cell is not
// before q, unless it is the 32nd. The three cells load at the same time, so this takes no
// longer than one step of a binary search. As wide as a pointer, or each step of a search
// spends a cycle or two on widening it.
template<bool Inclusive, bool Up, class T>
std::size_t block_of(const T* a, T q) noexcept {
    const auto before = [&](T x) { return no_branch(std::size_t{Up ? (Inclusive ? x <= q : x < q) : (Inclusive ? x >= q : x > q)}); };
    return 8 * (before(a[7]) + before(a[15]) + before(a[23]));
}

// How many of the 31 sorted cells come before q, or with Inclusive not after it. The cells
// without a key hold the last key there can be. A 32nd cell is read, but not looked at.
// Comparing 32 cells of 8 bytes would take 8 vectors with AVX2, so only one block of them
// is compared. Nothing here branches.
template<bool Inclusive, bool Up, class T>
int rank_node(const T* a, T q) noexcept {
    constexpr int block = sizeof(T) == 8 && VIBES_NARROW == 32 ? 8 : sizeof(T) == 4 && VIBES_NARROW == 16 ? 16 : 32;
    std::size_t from = 0;
    if constexpr (block == 8) from = block_of<Inclusive, Up>(a, q);
    if constexpr (block == 16) {
        const T x = a[15];
        from = 16 & -no_branch(std::size_t{Up ? (Inclusive ? x <= q : x < q) : (Inclusive ? x >= q : x > q)});
    }
    using order = before<T, Inclusive, Up>;
    const reg v = comparable<T>(splat(q));
    std::uint32_t mask = cells_of<T, block, false>([&](int i) { return order::test(comparable<T>(load(a + from + i)), v); });
    // The last cell is the 32nd, or was compared above and is not before q.
    constexpr std::uint32_t all = ~std::uint32_t{0} >> (33 - block);
    if constexpr (order::inverts) mask = ~mask;
    const std::size_t n = from + static_cast<std::size_t>(std::popcount(mask & all));
#if defined(__GNUC__)
    if (n > 31) __builtin_unreachable(); // So a caller need not widen it again either.
#endif
    return static_cast<int>(n);
}

// One bit for each of 32 such cells that equals q.
template<bool Up, class T>
std::uint32_t match_node(const T* a, T q) noexcept {
    if constexpr (sizeof(T) == 8 && VIBES_NARROW == 32) {
        const std::size_t from = block_of<false, Up>(a, q);
        return match_cells<8>(a + from, q) << from;
    } else return match_cells<32>(a, q);
}

// The same for the first n of up to Most sorted cells, reading nothing after them.
template<bool Inclusive, bool Up, int Most, class T>
[[gnu::always_inline]] inline int rank_first(const T* a, int n, T q) noexcept {
    using order = before<T, Inclusive, Up>;
    constexpr int w = width<T>;
    const reg v = comparable<T>(splat(q));
    const auto test = [&](reg x) {
        const std::uint32_t mask = lanes_of<T>(order::test(comparable<T>(x), v));
        return order::inverts ? ~mask : mask;
    };
    constexpr std::uint32_t all = ~std::uint32_t{0} >> (32 - w);
    int r = 0, i = 0;
#if VIBES_NARROW == 32
#pragma GCC unroll 8
    for (; i < Most - w && n - i > w; i += w) r += std::popcount(test(load(a + i)) & all);
    // Also for a full vector, so that the only branches are how many vectors there are.
    r += std::popcount(test(load_first(a + i, n - i)) & (all >> (w - (n - i))));
#else
    for (; n - i >= w; i += w) r += std::popcount(test(load(a + i)) & all);
    for (; i < n; ++i) r += Up ? (Inclusive ? a[i] <= q : a[i] < q) : (Inclusive ? a[i] >= q : a[i] > q);
#endif
    return r;
}

// One bit for each of the first n of up to Most cells that equals q, reading nothing after them.
template<int Most, class T>
[[gnu::always_inline]] inline std::uint64_t match_first(const T* a, int n, T q) noexcept {
    constexpr int w = width<T>;
    const reg v = splat(q);
    std::uint64_t mask = 0;
    int i = 0;
#if VIBES_NARROW == 32
#pragma GCC unroll 8
    for (; i < Most - w && n - i > w; i += w) mask |= std::uint64_t{lanes_of<T>(equal<T>(load(a + i), v))} << i;
    mask |= std::uint64_t{lanes_of<T>(equal<T>(load_first(a + i, n - i), v))} << i;
    return mask & ((std::uint64_t{1} << n) - 1); // Lanes after n read as zero, which may be q.
#else
    for (; n - i >= w; i += w) mask |= std::uint64_t{lanes_of<T>(equal<T>(load(a + i), v))} << i;
    for (; i < n; ++i) mask |= std::uint64_t{a[i] == q} << i;
    return mask;
#endif
}

// Lane i holds i.
template<class S>
inline constexpr auto lane_numbers = [] {
    using word = std::conditional_t<sizeof(S) == 4, std::int32_t, std::int64_t>;
    std::array<word, 32> a{};
    for (int i = 0; i < 32; ++i) a[static_cast<std::size_t>(i)] = i;
    return a;
}();

// Move the cells [p, 30) of a node to [p + 1, 31), with the same instructions for every
// p. Cells that hold no element move too, but the 32nd is not touched. The first and the
// second vector share cells, so the first is read before the second is written.
template<class S>
void open_cell(S* a, int p) noexcept {
    using word = std::conditional_t<sizeof(S) == 4, std::int32_t, std::int64_t>;
    constexpr int w = width<S>;
    const reg at = splat(static_cast<word>(p));
    const auto moved = [&](int i) { return below<word>(at, load(lane_numbers<S>.data() + i)); };
    const reg first = load(a);
#if VIBES_NARROW == 32
    const reg up = sizeof(S) == 4 ? _mm256_permutevar8x32_epi32(first, _mm256_setr_epi32(0, 0, 1, 2, 3, 4, 5, 6)) : _mm256_permute4x64_epi64(first, 0x90);
#else
    const reg up = sizeof(S) == 4 ? _mm_slli_si128(first, 4) : _mm_slli_si128(first, 8);
#endif
#pragma GCC unroll 16
    for (int i = 31 - w; i > 0; i -= w) store(a + i, choose(load(a + i), load(a + i - 1), moved(i)));
    store(a, choose(first, up, moved(0)));
}
// [p + 1, 31) to [p, 30).
template<class S>
void close_cell(S* a, int p) noexcept {
    using word = std::conditional_t<sizeof(S) == 4, std::int32_t, std::int64_t>;
    constexpr int w = width<S>, end = 30 - w;
    const reg at = splat(static_cast<word>(p));
    const auto stays = [&](int i) { return below<word>(load(lane_numbers<S>.data() + i), at); };
    const reg last = choose(load(a + end + 1), load(a + end), stays(end));
#pragma GCC unroll 16
    for (int i = 0; i < end; i += w) store(a + i, choose(load(a + i + 1), load(a + i), stays(i)));
    store(a + end, last);
}

} // namespace vibes::detail::narrow
#endif // VIBES_NARROW
