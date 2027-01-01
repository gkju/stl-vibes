#pragma once

#include "checked.hpp"
#include "failure.hpp"
#include "narrow_nodes.hpp"
#include "nodes.hpp"
#include "quiet.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#ifndef VIBES_BMINUS_AVX512
#if !defined(VIBES_DISABLE_SIMD) && defined(__AVX512F__) && defined(__AVX512BW__) && \
    (defined(__POPCNT__) || defined(_MSC_VER))
#define VIBES_BMINUS_AVX512 1
#else
#define VIBES_BMINUS_AVX512 0
#endif
#endif
#if VIBES_BMINUS_AVX512
#include <immintrin.h>
#endif

// The parts every ordered container shares: what a node compares against, the
// arrays inside a node, the search in one node, and the memory behind nodes.
// The layout follows Sergey Slotin's B- tree, as wiki/bminus.md explains.
// For steps that few calls take, such as splitting a node. Compilers inline them in every
// caller otherwise, and programs with many containers grow by megabytes.
#if defined(__GNUC__)
#define VIBES_OUT_OF_LINE [[gnu::noinline]]
#define VIBES_RARE [[gnu::noinline, gnu::cold]] // For size, away from the rest.
#elif defined(_MSC_VER)
#define VIBES_OUT_OF_LINE __declspec(noinline)
#define VIBES_RARE __declspec(noinline)
#else
#define VIBES_OUT_OF_LINE
#define VIBES_RARE
#endif

namespace vibes::detail::bminus {

using index = std::uint32_t;           // Nodes are named by their place in an array.
inline constexpr int slots = 32;       // Cells per node. 32-bit keys fill two cache lines.
inline constexpr int capacity = slots - 1; // The last cell holds the count.
inline constexpr int half = slots / 2 - 1; // Fewest elements or children in a node that is not the root.
inline constexpr int max_height = 8;       // Levels of inner nodes. Enough for 5 billion leaves.
inline constexpr index nowhere = ~index{0};

template<int> struct absent {};        // Tells empty members of one node apart.
using none = absent<0>;

// ----------------------------------------------- what nodes compare against

enum class guide {
    number,  // The key itself, compared with AVX-512.
    prefix,  // The first 8 bytes of a string. Ties need the whole key.
    copy,    // The key itself, compared with the user's comparator.
    follow,  // Nothing. Every comparison goes to where the key is stored.
};

enum class direction { unknown, up, down };

template<class C, class K>
constexpr direction direction_of =
    std::is_same_v<C, std::less<K>> || std::is_same_v<C, std::less<const K>> || std::is_same_v<C, std::less<>> || std::is_same_v<C, std::ranges::less> ? direction::up
    : std::is_same_v<C, std::greater<K>> || std::is_same_v<C, std::greater<const K>> || std::is_same_v<C, std::greater<>> || std::is_same_v<C, std::ranges::greater> ? direction::down
    : direction::unknown;

template<class K> constexpr bool is_text = false;
template<class A> constexpr bool is_text<std::basic_string<char, std::char_traits<char>, A>> = true;
template<> inline constexpr bool is_text<std::string_view> = true;

template<class K>
constexpr bool is_number = sizeof(K) <= 8 && !std::is_same_v<K, bool> &&
    (std::is_integral_v<K> || std::is_pointer_v<K> || std::is_same_v<K, float> || std::is_same_v<K, double>);

// Whether std::less and the like read nothing but the keys. Other comparators, and the
// operator< of other types, may read a table that changes while keys are not in the
// container. They must not be asked about a key that was erased.
template<class K> constexpr bool order_is_fixed = std::is_arithmetic_v<K> || std::is_pointer_v<K>;
template<class A, class B> constexpr bool order_is_fixed<std::pair<A, B>> = order_is_fixed<A> && order_is_fixed<B>;
template<class... T> constexpr bool order_is_fixed<std::tuple<T...>> = (order_is_fixed<T> && ...);

// Copying needs no destructor and cannot throw.
template<class K>
constexpr bool plain = std::is_trivially_copy_constructible_v<K> && std::is_trivially_destructible_v<K>;

template<class K, class C>
consteval guide pick_guide(std::size_t largest_copy) {
    if (direction_of<C, K> != direction::unknown && is_number<K>) return guide::number;
    if (direction_of<C, K> != direction::unknown && is_text<K>) return guide::prefix;
    if (plain<K> && sizeof(K) <= largest_copy) return guide::copy;
    return guide::follow;
}

// Queries that std::less<> compares with a string by their characters. Other types that
// convert to std::string_view may have their own operator<, so the comparator must see them.
template<class Q> constexpr bool plain_text = is_text<Q> || std::is_same_v<std::decay_t<Q>, char*> || std::is_same_v<std::decay_t<Q>, const char*>;

// Ordered like the text itself wherever the first 8 bytes differ. Shorter text
// is filled up with zeros.
[[gnu::always_inline]] inline std::uint64_t prefix_of(std::string_view s) noexcept {
    std::uint64_t v = 0;
    const std::size_t n = s.size();
    if constexpr (std::endian::native == std::endian::little) {
        // Copying n bytes to a buffer first would be simpler, but reading 8 bytes
        // back right after a shorter write makes the CPU wait for the write.
        const auto byte = [&](std::size_t i) { return std::uint64_t{static_cast<unsigned char>(s[i])} << (8 * i); };
        if (n >= 8) std::memcpy(&v, s.data(), 8);
        else if (n >= 4) {
            std::uint32_t first, last;
            std::memcpy(&first, s.data(), 4);
            std::memcpy(&last, s.data() + n - 4, 4);
            v = first | std::uint64_t{last} << (8 * (n - 4));
        } else if (n) v = byte(0) | byte(n / 2) | byte(n - 1);
        v = (v & 0x00ff00ff00ff00ffu) << 8 | (v >> 8 & 0x00ff00ff00ff00ffu);
        v = (v & 0x0000ffff0000ffffu) << 16 | (v >> 16 & 0x0000ffff0000ffffu);
        v = v << 32 | v >> 32;
    } else if (n) std::memcpy(&v, s.data(), std::min<std::size_t>(n, 8));
    return v;
}
// For two texts that start with the same 8 bytes.
[[gnu::always_inline]] inline bool same_text(std::string_view a, std::string_view b) noexcept {
    const std::size_t n = a.size();
    if (n != b.size()) return false;
    if (n <= 8) return true;
    if (n > 16) return std::memcmp(a.data() + 8, b.data() + 8, n - 8) == 0;
    std::uint64_t x, y; // The last 8 bytes, which may overlap the first.
    std::memcpy(&x, a.data() + n - 8, 8);
    std::memcpy(&y, b.data() + n - 8, 8);
    return x == y;
}

// The value that no key comes after. Unused cells hold it, so counting the keys
// before q never counts an unused cell. It may also be a real key.
template<class K, direction D>
K padding() noexcept {
    using limits = std::numeric_limits<K>;
    if constexpr (std::is_pointer_v<K>) return std::bit_cast<K>(D == direction::up ? ~std::uintptr_t{0} : std::uintptr_t{0});
    else if constexpr (std::is_floating_point_v<K>) return D == direction::up ? limits::infinity() : -limits::infinity();
    else return D == direction::up ? limits::max() : limits::min();
}

template<guide G, class K> struct guide_slot { using type = K; };
template<class K> struct guide_slot<guide::prefix, K> { using type = std::uint64_t; };
template<class K> struct guide_slot<guide::follow, K> { using type = none; };

// Any C++98 input iterator. Older ones may not model std::input_iterator.
template<class I>
concept input_iterator = requires { typename std::iterator_traits<I>::iterator_category; };

template<class C>
concept transparent = requires { typename C::is_transparent; };

// Whether the arguments of an emplace contain the key itself, which can then be looked
// up first. Not a class member, as GCC 13 has no partial specialisations of those.
template<class Key, bool IsMap, class...>
inline constexpr bool has_key = false;
template<class Key, class A>
inline constexpr bool has_key<Key, false, A> = std::is_same_v<A, Key>;
template<class Key, class A, class B>
inline constexpr bool has_key<Key, true, A, B> = std::is_same_v<A, Key>;
template<class Key, class A, class B>
inline constexpr bool has_key<Key, true, std::pair<A, B>> = std::is_same_v<std::remove_const_t<A>, Key>;

// ------------------------------------------------------ arrays inside nodes

#if VIBES_BMINUS_AVX512
// Move the cells of a node from position p on by one, with the same instructions
// for every p. memmove chooses its code by size, and the CPU can't guess a size
// that changes from call to call. Cells that hold no element move too, but never
// the 32nd, where a count may be.
template<class S, int N>
inline constexpr bool moves_as_vectors = N == slots - 1 && std::is_trivially_copyable_v<S> && (sizeof(S) == 4 || sizeof(S) == 8);

// Store the lanes of v that m names. All but the end of the node is written as
// whole vectors, so that a search right after can read them as such.
template<class S>
void store_lanes(S* a, std::uint32_t m, __m512i v, bool whole) noexcept {
    if constexpr (sizeof(S) == 4) {
        const auto lanes = static_cast<__mmask16>(m);
        if (whole) _mm512_storeu_si512(a, _mm512_mask_mov_epi32(_mm512_loadu_si512(a), lanes, v));
        else _mm512_mask_storeu_epi32(a, lanes, v);
    } else {
        const auto lanes = static_cast<__mmask8>(m);
        if (whole) _mm512_storeu_si512(a, _mm512_mask_mov_epi64(_mm512_loadu_si512(a), lanes, v));
        else _mm512_mask_storeu_epi64(a, lanes, v);
    }
}
// [p, 30) to [p + 1, 31).
template<class S>
void open_cell(S* a, int p) noexcept {
    constexpr int lanes = 64 / sizeof(S);
    constexpr std::uint32_t all = 0x7fffffff;
    const std::uint32_t to = all & ~std::uint32_t{1} << p;
    for (int i = slots - lanes; i > 0; i -= lanes) store_lanes(a + i, to >> i, _mm512_loadu_si512(a + i - 1), i + lanes < slots);
    const __m512i first = _mm512_loadu_si512(a);
    store_lanes(a, to, lanes == 16 ? _mm512_alignr_epi32(first, first, 15) : _mm512_alignr_epi64(first, first, 7), true);
}
// [p + 1, 31) to [p, 30).
template<class S>
void close_cell(S* a, int p) noexcept {
    constexpr int lanes = 64 / sizeof(S);
    constexpr std::uint32_t all = 0x3fffffff;
    const std::uint32_t to = all & ~std::uint32_t{0} << p;
    int i = 0;
    for (; i + lanes < slots; i += lanes) store_lanes(a + i, to >> i, _mm512_loadu_si512(a + i + 1), true);
    if constexpr (sizeof(S) == 4) store_lanes(a + i, to >> i, _mm512_maskz_loadu_epi32(static_cast<__mmask16>(all >> i), a + i + 1), false);
    else store_lanes(a + i, to >> i, _mm512_maskz_loadu_epi64(static_cast<__mmask8>(all >> i), a + i + 1), false);
}
#elif VIBES_NARROW
// With vectors of 16 bytes, cells of 8 bytes would take 16 of them. memmove is faster.
template<class S, int N>
inline constexpr bool moves_as_vectors = N == slots - 1 && std::is_trivially_copyable_v<S> && (sizeof(S) == 4 || (sizeof(S) == 8 && VIBES_NARROW == 32));
using narrow::close_cell;
using narrow::open_cell;
#else
template<class S, int N>
inline constexpr bool moves_as_vectors = false;
#endif

// Keep the compiler from turning a loop over x into vector code or memmove().
// Those read many cells at once, and have to wait when one was just written.
template<class S>
S one_by_one(S x) noexcept {
#if defined(__GNUC__)
    if constexpr (std::is_integral_v<S> || std::is_pointer_v<S>) asm("" : "+r"(x));
#endif
    return x;
}

template<class S>
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
void shift_up_many(S* a, int from, int last) noexcept {
#if VIBES_BMINUS_AVX512
    // memmove picks its code by the size, which is random here.
    if constexpr (std::is_trivially_copyable_v<S> && (sizeof(S) == 4 || sizeof(S) == 8)) {
        constexpr int lanes = 64 / sizeof(S);
        const std::uint64_t moved = ((std::uint64_t{1} << (last - from)) - 1) << from;
        for (int i = (last - 1) / lanes * lanes; i + lanes > from && i >= 0; i -= lanes) {
            if constexpr (sizeof(S) == 4) {
                const auto m = static_cast<__mmask16>(moved >> i);
                _mm512_mask_storeu_epi32(a + i + 1, m, _mm512_maskz_loadu_epi32(m, a + i));
            } else {
                const auto m = static_cast<__mmask8>(moved >> i);
                _mm512_mask_storeu_epi64(a + i + 1, m, _mm512_maskz_loadu_epi64(m, a + i));
            }
        }
        return;
    }
#endif
    if constexpr (std::is_trivially_copyable_v<S>) std::memmove(static_cast<void*>(a + from + 1), static_cast<const void*>(a + from), static_cast<std::size_t>(last - from) * sizeof(S));
    else for (int i = last; i > from; --i) {
        ::new (static_cast<void*>(a + i)) S(std::move(a[i - 1]));
        std::destroy_at(a + i - 1);
    }
}
// Move the cells [from, last) of a short array up by one.
template<class S>
void shift_up_some(S* a, int from, int last) noexcept {
    constexpr bool simple = std::is_integral_v<S> || std::is_pointer_v<S>;
    if (last - from > (simple ? 8 : 0)) return shift_up_many(a, from, last);
    if constexpr (simple) for (int i = last; i > from; --i) a[i] = one_by_one(a[i - 1]);
}

// Room for one node's worth of S. The owner tracks which are alive. Moving a
// value ends the old one.
template<class S, int N = capacity>
struct cells {
    union { S at[N]; };
    cells() noexcept {}
    cells(const cells&) = delete;
    ~cells() {}

    S& operator[](int i) noexcept { return at[i]; }
    const S& operator[](int i) const noexcept { return at[i]; }
    template<class... Args>
    void make(int i, Args&&... args) { ::new (static_cast<void*>(at + i)) S(std::forward<Args>(args)...); }
    void destroy(int i) noexcept { std::destroy_at(at + i); }

    void move_up(int from, int last, int d) noexcept {
#if VIBES_BMINUS_AVX512 || VIBES_NARROW
        if constexpr (moves_as_vectors<S, N>) if (d == 1) {
            if (from != last) open_cell(at, from);
            return;
        }
#endif
        if constexpr (std::is_trivially_copyable_v<S>) std::memmove(static_cast<void*>(at + from + d), at + from, bytes(last - from));
        else for (int i = last - 1; i >= from; --i) relocate(at + i + d, at + i);
    }
    void move_down(int from, int last, int d) noexcept {
        if constexpr (std::is_trivially_copyable_v<S>) std::memmove(static_cast<void*>(at + from - d), at + from, bytes(last - from));
        else for (int i = from; i < last; ++i) relocate(at + i - d, at + i);
    }
    // The same as move_down(). It is faster if from changes from call to call,
    // but slower if elements go one by one from the front.
    void close_gap(int from, int last, int d) noexcept {
#if VIBES_BMINUS_AVX512 || VIBES_NARROW
        if constexpr (moves_as_vectors<S, N>) if (d == 1) {
            if (from != last) close_cell(at, from - 1);
            return;
        }
#endif
        move_down(from, last, d);
    }
    void take(int to, cells& o, int from, int n) noexcept {
        if constexpr (std::is_trivially_copyable_v<S>) std::memcpy(static_cast<void*>(at + to), o.at + from, bytes(n));
        else for (int i = 0; i < n; ++i) relocate(at + to + i, o.at + from + i);
    }
    void take_one(int to, cells& o, int from) noexcept { relocate(at + to, o.at + from); }

private:
    static std::size_t bytes(int n) noexcept { return static_cast<std::size_t>(n) * sizeof(S); }
    static void relocate(S* to, S* from) noexcept {
        ::new (static_cast<void*>(to)) S(std::move(*from));
        std::destroy_at(from);
    }
};
template<int I, int N>
struct cells<absent<I>, N> {
    absent<I> operator[](int) const noexcept { return {}; }
    template<class... Args>
    void make(int, Args&&...) noexcept {}
    void destroy(int) noexcept {}
    void move_up(int, int, int) noexcept {}
    void move_down(int, int, int) noexcept {}
    void close_gap(int, int, int) noexcept {}
    void take(int, cells&, int, int) noexcept {}
    void take_one(int, cells&, int) noexcept {}
};

// The cells a search reads, with the count in the byte after them. For numbers
// that is inside the 32nd cell, so the array still fills whole cache lines.
template<class S, bool Padded, direction D>
struct guides : cells<S> {
    std::uint8_t count;

    void clear() noexcept {
        count = 0;
        pad(0);
    }
    void pad(int from) noexcept {
        if constexpr (Padded) std::fill(this->at + from, this->at + capacity, padding<S, D>());
    }
    // Only n cells. The ones after them are padded already.
    void pad(int from, int n) noexcept {
        if constexpr (Padded) for (; n > 0; --n) this->at[from++] = padding<S, D>();
    }
};

// ------------------------------------------------------- search in one node

#if VIBES_BMINUS_AVX512
// One bit for each cell that comes before q, or also equals it.
template<bool Inclusive, direction D, class K>
std::uint32_t before_mask(const K* a, K q) noexcept {
    constexpr bool up = D == direction::up;
    if constexpr (std::is_same_v<K, float>) {
        constexpr int op = up ? (Inclusive ? _CMP_LE_OQ : _CMP_LT_OQ) : (Inclusive ? _CMP_GE_OQ : _CMP_GT_OQ);
        const __m512 x = _mm512_set1_ps(q);
        return _mm512_cmp_ps_mask(_mm512_loadu_ps(a), x, op) | static_cast<std::uint32_t>(_mm512_cmp_ps_mask(_mm512_loadu_ps(a + 16), x, op)) << 16;
    } else if constexpr (std::is_same_v<K, double>) {
        constexpr int op = up ? (Inclusive ? _CMP_LE_OQ : _CMP_LT_OQ) : (Inclusive ? _CMP_GE_OQ : _CMP_GT_OQ);
        const __m512d x = _mm512_set1_pd(q);
        std::uint32_t mask = 0;
        for (int i = 0; i < slots; i += 8) mask |= static_cast<std::uint32_t>(_mm512_cmp_pd_mask(_mm512_loadu_pd(a + i), x, op)) << i;
        return mask;
    } else {
        constexpr auto op = up ? (Inclusive ? _MM_CMPINT_LE : _MM_CMPINT_LT) : (Inclusive ? _MM_CMPINT_NLT : _MM_CMPINT_NLE);
        if constexpr (sizeof(K) == 1) {
            const __m512i v = _mm512_castsi256_si512(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(a)));
            const __m512i x = _mm512_set1_epi8(static_cast<char>(q));
            if constexpr (std::is_signed_v<K>) return static_cast<std::uint32_t>(_mm512_cmp_epi8_mask(v, x, op));
            else return static_cast<std::uint32_t>(_mm512_cmp_epu8_mask(v, x, op));
        } else if constexpr (sizeof(K) == 2) {
            const __m512i v = _mm512_loadu_si512(a), x = _mm512_set1_epi16(static_cast<short>(q));
            if constexpr (std::is_signed_v<K>) return _mm512_cmp_epi16_mask(v, x, op);
            else return _mm512_cmp_epu16_mask(v, x, op);
        } else if constexpr (sizeof(K) == 4) {
            const __m512i v = _mm512_loadu_si512(a), w = _mm512_loadu_si512(a + 16), x = _mm512_set1_epi32(static_cast<int>(q));
            if constexpr (std::is_signed_v<K>) return _mm512_cmp_epi32_mask(v, x, op) | static_cast<std::uint32_t>(_mm512_cmp_epi32_mask(w, x, op)) << 16;
            else return _mm512_cmp_epu32_mask(v, x, op) | static_cast<std::uint32_t>(_mm512_cmp_epu32_mask(w, x, op)) << 16;
        } else {
            const __m512i x = _mm512_set1_epi64(std::bit_cast<long long>(q));
            std::uint32_t mask = 0;
            for (int i = 0; i < slots; i += 8) {
                const __m512i v = _mm512_loadu_si512(a + i);
                if constexpr (std::is_signed_v<K>) mask |= static_cast<std::uint32_t>(_mm512_cmp_epi64_mask(v, x, op)) << i;
                else mask |= static_cast<std::uint32_t>(_mm512_cmp_epu64_mask(v, x, op)) << i;
            }
            return mask;
        }
    }
}
#endif

// How many sorted keys come before q. Unused cells never do, so this needs no
// count and has nothing to mispredict. Inclusive also counts a key equal to q.
template<bool Inclusive, direction D, class K>
int rank_number(const guides<K, true, D>& g, K q) noexcept {
#if VIBES_BMINUS_AVX512
    static_assert(sizeof(g) == slots * sizeof(K)); // The search reads the count's cell too.
    const int n = std::popcount(before_mask<Inclusive, D>(g.at, q) & 0x7fffffffu);
#else
#if VIBES_NARROW
    // With two keys in a vector, the loop below is as good, and better if the CPU can learn
    // where new keys go.
    if constexpr (VIBES_NARROW == 32 || sizeof(K) < 8) {
        static_assert(sizeof(g) == slots * sizeof(K));
        const int n = narrow::rank_node<Inclusive, D == direction::up>(g.at, q);
        return Inclusive ? std::min<int>(n, g.count) : n;
    }
#endif
    const auto before = [](K x, K y) { return D == direction::up ? std::less<K>()(x, y) : std::less<K>()(y, x); };
    int n = 0;
    for (int step : {16, 8, 4, 2, 1}) if (Inclusive ? !before(q, g.at[n + step - 1]) : before(g.at[n + step - 1], q)) n += step;
#endif
    if constexpr (Inclusive) return std::min<int>(n, g.count);
    return n;
}

// The same for the first n of up to 63 cells, reading nothing after them. Most is what
// n can be at most, if the caller knows. Inlined by force like everything that a lookup in
// a small container needs, because a call takes longer than the search.
template<bool Inclusive, direction D, int Most = 64, class K>
[[gnu::always_inline]] inline int rank_some(const K* a, int n, K q) noexcept {
#if VIBES_BMINUS_AVX512
    constexpr bool up = D == direction::up;
    constexpr int lanes = 64 / sizeof(K);
    const std::uint64_t live = (std::uint64_t{1} << n) - 1;
    int before = 0;
    // Bound the trip count as in find_some. The first chunk needs no variable shift.
#pragma GCC unroll 8
    for (int i = 0; i < Most; i += lanes) {
        if (n <= i) break;
        std::uint64_t mask;
        const std::uint64_t m = live >> i;
        if constexpr (std::is_floating_point_v<K>) {
            constexpr int op = up ? (Inclusive ? _CMP_LE_OQ : _CMP_LT_OQ) : (Inclusive ? _CMP_GE_OQ : _CMP_GT_OQ);
            if constexpr (sizeof(K) == 4) mask = _mm512_mask_cmp_ps_mask(static_cast<__mmask16>(m), _mm512_maskz_loadu_ps(static_cast<__mmask16>(m), a + i), _mm512_set1_ps(q), op);
            else mask = _mm512_mask_cmp_pd_mask(static_cast<__mmask8>(m), _mm512_maskz_loadu_pd(static_cast<__mmask8>(m), a + i), _mm512_set1_pd(q), op);
        } else {
            constexpr auto op = up ? (Inclusive ? _MM_CMPINT_LE : _MM_CMPINT_LT) : (Inclusive ? _MM_CMPINT_NLT : _MM_CMPINT_NLE);
            constexpr bool with_sign = std::is_signed_v<K>;
            if constexpr (sizeof(K) == 1) {
                const __m512i v = _mm512_maskz_loadu_epi8(m, a), x = _mm512_set1_epi8(static_cast<char>(q));
                mask = with_sign ? _mm512_mask_cmp_epi8_mask(m, v, x, op) : _mm512_mask_cmp_epu8_mask(m, v, x, op);
            } else if constexpr (sizeof(K) == 2) {
                const auto k = static_cast<__mmask32>(m);
                const __m512i v = _mm512_maskz_loadu_epi16(k, a + i), x = _mm512_set1_epi16(static_cast<short>(q));
                mask = with_sign ? _mm512_mask_cmp_epi16_mask(k, v, x, op) : _mm512_mask_cmp_epu16_mask(k, v, x, op);
            } else if constexpr (sizeof(K) == 4) {
                const auto k = static_cast<__mmask16>(m);
                const __m512i v = _mm512_maskz_loadu_epi32(k, a + i), x = _mm512_set1_epi32(static_cast<int>(q));
                mask = with_sign ? _mm512_mask_cmp_epi32_mask(k, v, x, op) : _mm512_mask_cmp_epu32_mask(k, v, x, op);
            } else {
                const auto k = static_cast<__mmask8>(m);
                const __m512i v = _mm512_maskz_loadu_epi64(k, a + i), x = _mm512_set1_epi64(std::bit_cast<long long>(q));
                mask = with_sign ? _mm512_mask_cmp_epi64_mask(k, v, x, op) : _mm512_mask_cmp_epu64_mask(k, v, x, op);
            }
        }
        // Keep a 16-lane result in a full register through popcnt.
        if constexpr (sizeof(K) == 4) before += std::popcount(one_by_one(static_cast<unsigned>(mask)));
        else before += std::popcount(mask);
    }
    return before;
#else
#if VIBES_NARROW
    if constexpr (sizeof(K) >= 4) return narrow::rank_first<Inclusive, D == direction::up, Most>(a, n, q);
#endif
    const auto less = [](K x, K y) { return D == direction::up ? std::less<K>()(x, y) : std::less<K>()(y, x); };
    int before = 0;
    for (int i = 0; i < n; ++i) before += Inclusive ? !less(q, a[i]) : less(a[i], q);
    return before;
#endif
}

// rank_some() for just before an insertion. Then the last key has often just been
// written, and a vector load would have to wait for it.
template<bool Inclusive, direction D, int Most = 64, class K>
int rank_fresh(const K* a, int n, K q) noexcept {
    if (n > 8 || !(std::is_integral_v<K> || std::is_pointer_v<K>)) return rank_some<Inclusive, D, Most>(a, n, q);
    const auto before = [](K x, K y) { return D == direction::up ? std::less<K>()(x, y) : std::less<K>()(y, x); };
    int r = 0;
    for (int i = 0; i < n; ++i) {
        const K k = one_by_one(a[i]);
        r += Inclusive ? !before(q, k) : before(k, q);
    }
    return r;
}

// Where q is among the first n of up to 63 cells, or 64 if it is not there.
template<int Most = 64, class K>
[[gnu::always_inline]] inline int find_some(const K* a, int n, K q) noexcept {
#if VIBES_BMINUS_AVX512
    if constexpr (is_number<K>) {
        constexpr int lanes = 64 / sizeof(K);
        const auto equal = [&](int i, std::uint64_t m) -> std::uint64_t {
            if constexpr (std::is_same_v<K, float>) return _mm512_mask_cmp_ps_mask(static_cast<__mmask16>(m), _mm512_maskz_loadu_ps(static_cast<__mmask16>(m), a + i), _mm512_set1_ps(q), _CMP_EQ_OQ);
            else if constexpr (std::is_same_v<K, double>) return _mm512_mask_cmp_pd_mask(static_cast<__mmask8>(m), _mm512_maskz_loadu_pd(static_cast<__mmask8>(m), a + i), _mm512_set1_pd(q), _CMP_EQ_OQ);
            else if constexpr (sizeof(K) == 1) return _mm512_mask_cmpeq_epi8_mask(m, _mm512_maskz_loadu_epi8(m, a), _mm512_set1_epi8(static_cast<char>(q)));
            else if constexpr (sizeof(K) == 2) return _mm512_mask_cmpeq_epi16_mask(static_cast<__mmask32>(m), _mm512_maskz_loadu_epi16(static_cast<__mmask32>(m), a + i), _mm512_set1_epi16(static_cast<short>(q)));
            else if constexpr (sizeof(K) == 4) return _mm512_mask_cmpeq_epi32_mask(static_cast<__mmask16>(m), _mm512_maskz_loadu_epi32(static_cast<__mmask16>(m), a + i), _mm512_set1_epi32(static_cast<int>(q)));
            else return _mm512_mask_cmpeq_epi64_mask(static_cast<__mmask8>(m), _mm512_maskz_loadu_epi64(static_cast<__mmask8>(m), a + i), _mm512_set1_epi64(std::bit_cast<long long>(q)));
        };
        // A few narrow keys are compared one by one. If the CPU guesses wrong whether the key is
        // there, it notices earlier than after a comparison of vectors.
        if constexpr (sizeof(K) < 4) if (n <= 8) {
            for (int i = 0; i < n; ++i) if (a[i] == q) return i;
            return 64;
        }
        const std::uint64_t live = (std::uint64_t{1} << n) - 1;
        std::uint64_t mask = equal(0, live);
#pragma GCC unroll 8
        for (int i = lanes; i < Most; i += lanes) {
            if (n <= i) break;
            mask |= equal(i, live >> i) << i;
        }
        return std::countr_zero(mask);
    }
#elif VIBES_NARROW
    if constexpr (is_number<K> && sizeof(K) >= 4) return std::countr_zero(narrow::match_first<Most>(a, n, q));
#endif
    for (int i = 0; i < n; ++i) if (a[i] == q) return i;
    return 64;
}

// How many come before the first 8 bytes of a text. Up to eight texts in one
// node are common enough to skip the rest of it. A tree of several nodes has at
// least 15 in each, so the CPU guesses the branch right.
template<direction D>
int rank_prefix(const guides<std::uint64_t, true, D>& g, std::uint64_t q) noexcept {
#if VIBES_BMINUS_AVX512
    constexpr auto op = D == direction::up ? _MM_CMPINT_LT : _MM_CMPINT_NLE;
    if (g.count <= 8) return std::popcount(static_cast<unsigned>(_mm512_cmp_epu64_mask(_mm512_loadu_si512(g.at), _mm512_set1_epi64(std::bit_cast<long long>(q)), op)));
#endif
    return rank_number<false>(g, q);
}

// The same through a comparator, over positions [lo, hi) of a node.
template<bool Inclusive, class Q, class Compare, class At>
int rank_compare(int lo, int hi, const Q& q, const Compare& comp, At at) {
    int n = hi - lo;
    while (n > 0) {
        const int middle = n / 2;
        bool before;
        if constexpr (Inclusive) before = !comp(q, at(lo + middle));
        else before = comp(at(lo + middle), q);
        if (before) { lo += middle + 1; n -= middle + 1; }
        else n = middle;
    }
    return lo;
}
// The same for small containers. Up to four keys are compared from the front. Programs
// often look for the same few keys again, and then the CPU guesses the outcomes right.
// With more keys, no step branches on its own, and how many steps there are depends only
// on the size: wrong guesses would cost too much when the keys are random. In a tree,
// guessing is better, because it starts to load the next key from memory early.
template<bool Inclusive, bool WholeText = false, class Q, class Compare, class At>
int rank_compare_few(int lo, int hi, const Q& q, const Compare& comp, At at) {
#if defined(__clang__)
    constexpr bool halve = false; // It gains less there than its branches cost with random keys.
#else
    constexpr bool halve = WholeText;
#endif
    if (hi - lo <= (halve ? 6 : 4)) {
        // Comparing whole texts can take a call each, so compare the middle one of 5 or 6 first.
        // Among 4, more wrong guesses with random keys cost more than that saves.
        if constexpr (halve) if (hi - lo > 4) {
            const int middle = lo + (hi - lo - 1) / 2;
            if (Inclusive ? !comp(q, at(middle)) : comp(at(middle), q)) lo = middle + 1;
            else hi = middle;
        }
        while (lo < hi && (Inclusive ? !comp(q, at(lo)) : comp(at(lo), q))) ++lo;
        return lo;
    }
    int n = hi - lo + 1; // Possible answers.
    while (n > 1) {
        const int middle = n / 2;
        bool before;
        if constexpr (Inclusive) before = !comp(q, at(lo + middle - 1));
        else before = comp(at(lo + middle - 1), q);
        lo += middle & -static_cast<int>(before);
        n -= middle;
    }
    return lo;
}

#if VIBES_BMINUS_AVX512
// One bit for each of the first n of 32 readable cells that equals x. The cells
// after them can hold old values, padding that is also a real key, or a count.
template<class T>
std::uint32_t matching_cells(const T* a, int n, T x) noexcept {
    std::uint32_t mask = 0;
    if constexpr (sizeof(T) == 4) {
        const __m512i v = _mm512_set1_epi32(std::bit_cast<int>(x));
        mask = _mm512_cmpeq_epi32_mask(_mm512_loadu_si512(a), v) | static_cast<std::uint32_t>(_mm512_cmpeq_epi32_mask(_mm512_loadu_si512(a + 16), v)) << 16;
    } else {
        const __m512i v = _mm512_set1_epi64(std::bit_cast<long long>(x));
        for (int i = 0; i < slots; i += 8) mask |= static_cast<std::uint32_t>(_mm512_cmpeq_epi64_mask(_mm512_loadu_si512(a + i), v)) << i;
    }
    return mask & ((std::uint32_t{1} << n) - 1);
}
#elif VIBES_NARROW
template<class T>
std::uint32_t matching_cells(const T* a, int n, T x) noexcept { return narrow::match_cells<slots>(a, x) & ((std::uint32_t{1} << n) - 1); }
#endif
#if VIBES_BMINUS_AVX512 || VIBES_NARROW
// The same for the keys of a node, which are in order.
template<class K, direction D>
std::uint32_t matching_keys(const guides<K, true, D>& g, K q) noexcept {
#if VIBES_NARROW
    static_assert(sizeof(g) == slots * sizeof(K));
    return narrow::match_node<D == direction::up>(g.at, q) & ((std::uint32_t{1} << g.count) - 1);
#else
    return matching_cells(g.at, g.count, q);
#endif
}
#endif

// Where x is among the first n of 32 readable cells, or -1.
template<class T>
int find_cell(const T* a, int n, T x) noexcept {
#if VIBES_BMINUS_AVX512 || VIBES_NARROW
    const std::uint32_t mask = matching_cells(a, n, x);
    return mask ? std::countr_zero(mask) : -1;
#else
    for (int i = 0; i < n; ++i) if (a[i] == x) return i;
    return -1;
#endif
}

// ------------------------------------------------------------------- memory

// A block from the user's allocator, aligned by hand because many allocators
// ignore requests above 16 bytes. The size is a multiple of Unit.
template<std::size_t Align, std::size_t Unit = alignof(std::max_align_t)>
struct raw_block {
    struct alignas(Unit) unit { std::byte bytes[Unit]; };
    unit* start = nullptr;
    std::size_t units = 0;

    template<class A>
    using rebound = typename std::allocator_traits<A>::template rebind_alloc<unit>;

    template<class A>
    static raw_block allocate(const A& alloc, std::size_t bytes) {
        rebound<A> a(alloc);
        const std::size_t slack = Align > sizeof(unit) ? Align - sizeof(unit) : 0;
        raw_block b;
        b.units = (bytes + slack + sizeof(unit) - 1) / sizeof(unit);
        b.start = std::to_address(std::allocator_traits<rebound<A>>::allocate(a, b.units));
        return b;
    }
    template<class A>
    void deallocate(const A& alloc) noexcept {
        if (!start) return;
        rebound<A> a(alloc);
        using traits = std::allocator_traits<rebound<A>>;
        traits::deallocate(a, std::pointer_traits<typename traits::pointer>::pointer_to(*start), units);
        start = nullptr;
    }
    std::byte* aligned() const noexcept {
        const auto address = reinterpret_cast<std::uintptr_t>(start);
        return reinterpret_cast<std::byte*>(start) + ((address + Align - 1) / Align * Align - address);
    }
};

// All nodes of one kind, in one array that grows like a vector. Nodes are
// named by index because growing moves them. Freed nodes are reused.
template<class Node>
class node_array {
    static constexpr std::size_t align = std::max<std::size_t>(64, alignof(Node));
    Node* data_ = nullptr;
    index used_ = 0, room_ = 0;
    index free_ = nowhere, free_count_ = 0;
    raw_block<align> block_;
    [[no_unique_address]] move_pace pace_;

public:
    Node& operator[](index i) noexcept { return data_[i]; }
    const Node& operator[](index i) const noexcept { return data_[i]; }
    Node* data() const noexcept { return data_; }
    // Whether i was ever in use since the array was last emptied. Such a node can
    // be read, and a leaf that was given back since then has count == 0.
    bool holds(index i) const noexcept { return i < used_; }

    // After this succeeds, k calls to take() cannot fail or move nodes.
    template<class A>
    void reserve(const A& alloc, index k) {
        const bool enough = free_count_ + (room_ - used_) >= k;
        if (enough && !pace_.due(used_)) [[likely]] return;
        const std::size_t room = enough ? room_ : std::max<std::size_t>(std::size_t{used_} + k, std::size_t{room_} + room_ / 2);
        if (room >= nowhere) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        const auto block = raw_block<align>::allocate(alloc, room * sizeof(Node));
        Node* data = reinterpret_cast<Node*>(block.aligned());
        for (index i = 0; i < used_; ++i) {
            ::new (static_cast<void*>(data + i)) Node;
            data[i].take_all(data_[i]);
        }
        block_.deallocate(alloc);
        block_ = block;
        data_ = data;
        room_ = static_cast<index>(room);
    }
    index take() noexcept {
        index i = free_;
        if (i != nowhere) {
            free_ = data_[i].free_link();
            --free_count_;
        } else {
            i = used_++;
            ::new (static_cast<void*>(data_ + i)) Node;
        }
        data_[i].clear();
        return i;
    }
    void give(index i) noexcept {
        data_[i].set_free_link(free_);
        free_ = i;
        ++free_count_;
    }
    bool fits(const node_array& o) const noexcept { return o.used_ <= room_; }
    bool sparse() const noexcept { return room_ / 4 > used_ - free_count_; }
    void refill(const node_array& o) noexcept {
        for (index i = used_; i < o.used_; ++i) ::new (static_cast<void*>(data_ + i)) Node;
        used_ = o.used_;
        free_ = o.free_;
        free_count_ = o.free_count_;
        pace_ = o.pace_;
        if (used_) std::memcpy(static_cast<void*>(data_), static_cast<const void*>(o.data_), std::size_t{used_} * sizeof(Node));
    }
    // Become a byte for byte copy. This array is empty and nodes hold plain data.
    template<class A>
    void copy(const A& alloc, const node_array& o) {
        if (!o.used_) return;
        const auto block = raw_block<align>::allocate(alloc, std::size_t{o.used_} * sizeof(Node));
        block_ = block;
        data_ = reinterpret_cast<Node*>(block.aligned());
        room_ = o.used_;
        refill(o);
    }
    template<class A>
    void release(const A& alloc) noexcept {
        block_.deallocate(alloc);
        *this = node_array();
    }
};

// Things that must never move, in blocks of growing size. Memory goes back to
// the allocator only in release().
template<std::size_t Size, std::size_t Align, std::size_t First, std::size_t MaxBytes>
class fixed_blocks {
    static constexpr std::size_t align = std::max(Align, alignof(void*));
    static constexpr std::size_t header = (sizeof(raw_block<align>) + align - 1) / align * align;
    static constexpr std::size_t stride = (Size + align - 1) / align * align;
    static constexpr std::size_t largest = std::max<std::size_t>(First, MaxBytes / stride);

    raw_block<align> newest_; // Each block starts with the one before it.
    std::byte* bump_ = nullptr;
    std::size_t left_ = 0, total_ = 0;

public:
    std::size_t left() const noexcept { return left_; }
    std::size_t total() const noexcept { return total_; }
    static constexpr std::size_t apart() noexcept { return stride; }
    // Room for n things side by side, when none of the old ones is needed any more.
    template<class A>
    std::byte* row(const A& alloc, std::size_t n) {
        const bool one = newest_.start && !std::launder(reinterpret_cast<raw_block<align>*>(newest_.aligned()))->start;
        if (one && total_ >= n) {
            bump_ = newest_.aligned() + header;
            left_ = total_;
        } else {
            release(alloc);
            grow(alloc, n);
        }
        left_ -= n;
        return std::exchange(bump_, bump_ + n * stride);
    }
    void* take() noexcept {
        --left_;
        return std::exchange(bump_, bump_ + stride);
    }
    // The caller has taken everything from the block before.
    template<class A>
    void grow(const A& alloc, std::size_t least) {
        // Growing by half wastes less than doubling in the many sets that stay small.
        const std::size_t n = std::max(least, std::min(std::max(First, total_ / 2), largest));
        const auto block = raw_block<align>::allocate(alloc, header + n * stride);
        ::new (static_cast<void*>(block.aligned())) raw_block<align>(newest_);
        newest_ = block;
        bump_ = block.aligned() + header;
        left_ = n;
        total_ += n;
    }
    template<class A>
    void release(const A& alloc) noexcept {
        while (newest_.start) {
            const auto before = *std::launder(reinterpret_cast<raw_block<align>*>(newest_.aligned()));
            newest_.deallocate(alloc);
            newest_ = before;
        }
        *this = fixed_blocks();
    }
};

// The same interface as node_array for nodes that never move, named by address.
template<class Node>
class node_pool {
    fixed_blocks<sizeof(Node), std::max<std::size_t>(64, alignof(Node)), 1, 16 * 1024> blocks_;
    void* free_ = nullptr;
    std::size_t free_count_ = 0;

public:
    Node& operator[](void* p) noexcept { return *static_cast<Node*>(p); }
    const Node& operator[](void* p) const noexcept { return *static_cast<const Node*>(p); }

    template<class A>
    void reserve(const A& alloc, std::size_t k) {
        if (free_count_ + blocks_.left() >= k) [[likely]] return;
        do { // Once, unless the allocator itself adds to the container.
            while (blocks_.left()) give(::new (blocks_.take()) Node);
            blocks_.grow(alloc, k - free_count_);
        } while (free_count_ + blocks_.left() < k);
    }
    void* take() noexcept {
        void* p = free_;
        if (p) {
            free_ = (*this)[p].free_link();
            --free_count_;
        } else p = ::new (blocks_.take()) Node;
        (*this)[p].clear();
        return p;
    }
    void give(void* p) noexcept {
        (*this)[p].set_free_link(free_);
        free_ = p;
        ++free_count_;
    }
    template<class A>
    void release(const A& alloc) noexcept {
        blocks_.release(alloc);
        *this = node_pool();
    }
};

struct free_place { free_place* next; };

// Memory for one element that can move to another container, see nodes.hpp.
template<class T>
struct lone {
    template<class A> using rebound = typename std::allocator_traits<A>::template rebind_alloc<T>;
    template<class A>
    static void* allocate(const A& alloc) {
        rebound<A> a(alloc);
        return std::to_address(std::allocator_traits<rebound<A>>::allocate(a, 1));
    }
    template<class A>
    static void deallocate(const A& alloc, void* p) noexcept {
        rebound<A> a(alloc);
        using traits = std::allocator_traits<rebound<A>>;
        traits::deallocate(a, std::pointer_traits<typename traits::pointer>::pointer_to(*static_cast<T*>(p)), 1);
    }
    template<class A>
    VIBES_RARE static void deallocate_all(const A& alloc, free_place* list) noexcept {
        while (list) deallocate(alloc, std::exchange(list, list->next));
    }
};

// Raw memory for elements that must never move.
template<class T>
class element_pool {
    using free_slot = free_place;
    fixed_blocks<std::max(sizeof(T), sizeof(free_slot)), alignof(T), 4, 32 * 1024> blocks_;
    free_slot* free_ = nullptr;

public:
    // After this succeeds, one call to take() cannot fail. A new pool can also
    // ask for n places in one block.
    template<class A>
    void reserve_all(const A& alloc, std::size_t n) { blocks_.grow(alloc, n); }
    // Places for n elements side by side. All that there were are gone.
    template<class A>
    std::byte* row(const A& alloc, std::size_t n) {
        free_ = nullptr;
        return blocks_.row(alloc, n);
    }
    static constexpr std::size_t apart() noexcept { return decltype(blocks_)::apart(); }
    std::size_t places() const noexcept { return blocks_.total(); }
    template<class A>
    void reserve(const A& alloc) { if (used_up()) [[unlikely]] blocks_.grow(alloc, 1); }
    bool used_up() const noexcept { return !free_ && !blocks_.left(); }
    void* take() noexcept { return free_ ? std::exchange(free_, free_->next) : blocks_.take(); }
    void give(void* p) noexcept { free_ = ::new (p) free_slot{free_}; }
    template<class A>
    void release(const A& alloc) noexcept {
        blocks_.release(alloc);
        free_ = nullptr;
    }
    // For elements that were allocated one by one.
    free_place* all_free() noexcept { return std::exchange(free_, nullptr); }
    free_place* one_free() noexcept { return free_ ? std::exchange(free_, free_->next) : nullptr; }
};

// The blocks of a pinned container without a tree. Each has, in this order, the
// address of the block before it, the list of all elements in order with one cell
// for its end, what the elements are compared by, and places for new elements.
// How many fit in the block before is in the low bits of its address.
template<class Layout>
struct few_layout {
    using slot = typename Layout::inner_slot;
    using element = typename Layout::element;
    using link = typename Layout::end_type;
    static constexpr bool has_keys = !std::is_same_v<slot, none>;
    static constexpr std::size_t align = std::max({alignof(void*), alignof(element), alignof(slot)});
    static constexpr bool fits = align <= alignof(std::max_align_t); // Otherwise there is no small form.
    using memory = raw_block<align, align>;

    static constexpr int rooms[8] = {1, 2, 3, 4, 8, 16, 32, 48};
    static constexpr int limit = 48; // More would make insertions slower than in a tree.
    static constexpr int first_room = sizeof(element) > 48 ? 1 : 2;
    static int code_of_room(int n) noexcept {
        int i = 0;
        while (rooms[i] < n) ++i;
        return i;
    }
    static int room_for(int n) noexcept { return rooms[code_of_room(n)]; }
    static int room_after(int n) noexcept { return n ? room_for(std::min(2 * n, limit)) : first_room; }

    static constexpr std::size_t round(std::size_t n, std::size_t to) noexcept { return (n + to - 1) / to * to; }
    static constexpr std::size_t keys_at(int room) noexcept {
        const std::size_t end = sizeof(void*) * static_cast<std::size_t>(room + 2);
        if constexpr (alignof(slot) <= sizeof(void*)) return end; // GCC would round it.
        else return round(end, alignof(slot));
    }
    static constexpr std::size_t places_at(int room) noexcept { return round(keys_at(room) + (has_keys ? sizeof(slot) * static_cast<std::size_t>(room) : 0), alignof(element)); }

    static std::byte* bytes(void* b) noexcept { return static_cast<std::byte*>(b); }
    static link** list(void* b) noexcept { return reinterpret_cast<link**>(b) + 1; }
    // An empty container has no block. Its keys are never read.
    static slot* keys(void* b, int room) noexcept { return reinterpret_cast<slot*>(reinterpret_cast<std::uintptr_t>(b) + keys_at(room)); }
    static std::uintptr_t before(void* b) noexcept { return *static_cast<std::uintptr_t*>(b); }
    static void* block_before(void* b) noexcept { return reinterpret_cast<void*>(before(b) & ~std::uintptr_t{7}); }
    static int room_before(void* b) noexcept { return before(b) ? rooms[before(b) & 7] : 0; }
    // If every element has memory of its own, see nodes.hpp, blocks have only the lists, and what was before them is
    // at their end. They start with the address of the functions for that, which the last of the rooms marks, because
    // it is never the one before.
    static constexpr std::uintptr_t mark = 7;
    // made counts the elements that have memory: those in the list, the free ones, and those that are being made
    // or destroyed meanwhile. There are never more than cells, so each of them can be listed.
    struct earlier { void* block; int room, made; };
    static bool alone(void* b) noexcept { return (before(b) & mark) == mark; }
    static const void* code_of(void* b) noexcept { return reinterpret_cast<const void*>(before(b) - mark); }
    static constexpr std::size_t earlier_at(int room) noexcept { return round(places_at(room), alignof(earlier)); }
    static earlier& earlier_of(void* b, int room) noexcept { return *reinterpret_cast<earlier*>(bytes(b) + earlier_at(room)); }
    template<class A>
    static void* allocate_alone(const A& alloc, int room) { return memory::allocate(alloc, earlier_at(room) + sizeof(earlier)).aligned(); }
    static memory alone_block(void* b, int room) noexcept {
        return {static_cast<typename memory::unit*>(b), round(earlier_at(room) + sizeof(earlier), align) / align};
    }
    // What elements remember as their home: the block, and in the low bits that it is
    // one, with the length of its list as far as a search needs it.
    static void* tag(void* b, int room) noexcept { return bytes(b) + 2 + (room < 8 ? 0 : room == 8 ? 1 : room == 16 ? 4 : 5); }
    static bool tagged(void* home) noexcept { return reinterpret_cast<std::uintptr_t>(home) & 2; }
    // Where a block lists x, which is there. Its home is given.
    static link** find(void* home, const link* x) noexcept {
        const auto low = reinterpret_cast<std::uintptr_t>(home) & 7;
        link** l = list(bytes(home) - low);
#if VIBES_BMINUS_AVX512
        if (low != 2) {
            if (low == 3) return l + std::countr_zero(eight_cells(l, x));
            const unsigned two = eight_cells(l, x) | eight_cells(l + 8, x) << 8;
            if (low == 6 || two) return l + std::countr_zero(two);
            l += 16; // The list has 32 or 48 cells.
            while (true) {
                if (const unsigned m = eight_cells(l, x) | eight_cells(l + 8, x) << 8) return l + std::countr_zero(m);
                l += 16;
            }
        }
#endif
        while (*l != x) ++l;
        return l;
    }
#if VIBES_BMINUS_AVX512
    static unsigned eight_cells(link* const* l, const link* x) noexcept {
        return _mm512_cmpeq_epi64_mask(_mm512_loadu_si512(l), _mm512_set1_epi64(reinterpret_cast<long long>(x)));
    }
#endif

    static memory block(void* b, int room, int places) noexcept {
        return {static_cast<typename memory::unit*>(b), round(places_at(room) + sizeof(element) * static_cast<std::size_t>(places), align) / align};
    }
    template<class A>
    static void* allocate(const A& alloc, int room, int places) {
        return memory::allocate(alloc, places_at(room) + sizeof(element) * static_cast<std::size_t>(places)).aligned();
    }
    // Make b a block that follows old. free_places becomes the list of its places.
    static void fill(void* b, int room, void* old, int old_room, void*& free_places) noexcept {
        const int places = room - old_room;
        ::new (b) std::uintptr_t(old ? reinterpret_cast<std::uintptr_t>(old) | static_cast<std::uintptr_t>(code_of_room(old_room)) : 0);
        std::byte* place = bytes(b) + places_at(room);
        free_places = place;
        for (int i = 1; i < places; ++i, place += sizeof(element)) ::new (static_cast<void*>(place)) free_place{reinterpret_cast<free_place*>(place + sizeof(element))};
        ::new (static_cast<void*>(place)) free_place{nullptr};
    }
    static void fill_alone(void* b, int room, void* old, int old_room, const void* code) noexcept {
        ::new (b) std::uintptr_t(reinterpret_cast<std::uintptr_t>(code) | mark);
        ::new (static_cast<void*>(&earlier_of(b, room))) earlier{old, old_room, old ? earlier_of(old, old_room).made : 0};
    }

    static void* place(void* b, int room, int i) noexcept { return bytes(b) + places_at(room) + sizeof(element) * static_cast<std::size_t>(i); }

    static void copy_keys(slot* to, const slot* from, int n) noexcept {
        if constexpr (has_keys) std::uninitialized_copy_n(from, n, to);
    }
    static void insert_key(slot* keys, int p, int n, const slot& k) noexcept {
        if constexpr (has_keys) {
            shift_up_some(keys, p, n);
            ::new (static_cast<void*>(keys + p)) slot(k);
        }
    }
    static void close_keys(slot* keys, int p, int n, int k) noexcept {
        if constexpr (has_keys) for (int i = p + k; i < n; ++i) ::new (static_cast<void*>(keys + i - k)) slot(keys[i]);
    }
};

// The same for containers whose elements may move. There is one block, with the
// arrays that a leaf has, but only as long as needed. It grows like a vector.
template<class Layout>
struct row_layout {
    using slot = typename Layout::leaf_slot;
    using Key = typename Layout::key_type;
    using Mapped = typename Layout::mapped_type;
    static constexpr bool with_slots = Layout::prefixed; // Otherwise the slots are the keys.
    static constexpr bool with_mapped = !std::is_same_v<Mapped, none>;
    static constexpr std::size_t align = std::max({alignof(slot), alignof(Key), alignof(Mapped)});
    static constexpr bool fits = align <= alignof(std::max_align_t);
    using memory = raw_block<align, align>;
    static constexpr int limit = capacity;

    static constexpr std::size_t round(std::size_t n, std::size_t to) noexcept { return (n + to - 1) / to * to; }
    static constexpr std::size_t keys_at(int room) noexcept { return with_slots ? round(sizeof(slot) * static_cast<std::size_t>(room), alignof(Key)) : 0; }
    static constexpr std::size_t mapped_at(int room) noexcept { return round(keys_at(room) + sizeof(Key) * static_cast<std::size_t>(room), alignof(Mapped)); }
    static constexpr std::size_t size(int room) noexcept { return round(mapped_at(room) + (with_mapped ? sizeof(Mapped) * static_cast<std::size_t>(room) : 0), align); }

    // At least n, and what else fits in the block malloc() uses for that many.
    static constexpr int room_for(int n) noexcept { return rooms.of[n]; }
    static constexpr int fitting(int n) noexcept {
        const std::size_t usable = std::max<std::size_t>(24, round(size(n) + 8, 16) - 8);
        while (n < limit && size(n + 1) <= usable) ++n;
        return n;
    }
    struct table { std::uint8_t of[limit + 1]; };
    static constexpr table rooms = [] {
        table t{};
        for (int n = 1; n <= limit; ++n) t.of[n] = static_cast<std::uint8_t>(fitting(n));
        return t;
    }();
    static constexpr int first_room = room_for(size(1) > 64 ? 1 : 2);
    static int room_after(int n) noexcept { return n == 0 ? first_room : n >= limit * 3 / 4 ? limit : room_for(std::min(2 * n, limit)); }

    static std::byte* bytes(void* b, std::size_t at) noexcept { return reinterpret_cast<std::byte*>(reinterpret_cast<std::uintptr_t>(b) + at); }
    static slot* slots_of(void* b) noexcept { return static_cast<slot*>(b); }
    static Key* keys(void* b, int room) noexcept { return reinterpret_cast<Key*>(bytes(b, keys_at(room))); }
    static Mapped* mapped(void* b, int room) noexcept { return reinterpret_cast<Mapped*>(bytes(b, mapped_at(room))); }

    template<class A>
    static void* allocate(const A& alloc, int room) { return memory::allocate(alloc, size(room)).aligned(); }
    template<class A>
    static void deallocate(const A& alloc, void* b, int room) noexcept {
        if (b) memory{static_cast<typename memory::unit*>(b), size(room) / align}.deallocate(alloc);
    }

    // Move n values to another array.
    template<class S>
    static void transfer(S* to, S* from, int n) noexcept {
        if constexpr (std::is_same_v<S, none>) return;
        else if constexpr (plain<S>) std::uninitialized_copy_n(from, n, to);
        else for (int i = 0; i < n; ++i) {
            ::new (static_cast<void*>(to + i)) S(std::move(from[i]));
            std::destroy_at(from + i);
        }
    }
    template<class S>
    static void close(S* a, int p, int n, int k) noexcept {
        if constexpr (!std::is_same_v<S, none>) for (int i = p + k; i < n; ++i) transfer(a + i - k, a + i, 1);
    }
};

} // namespace vibes::detail::bminus
