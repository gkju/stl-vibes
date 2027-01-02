#pragma once

#include "narrow_nodes.hpp"
#include "text_hash.hpp"

#include <algorithm>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

// All translation units of a program must be built with the same ISA options.
#if !defined(VIBES_DISABLE_SIMD) && defined(__AVX512F__) && defined(__AVX512BW__) && defined(__AVX512VL__)
#include <immintrin.h>
#define VIBES_HASH_AVX512 1
#define VIBES_HASH_SSE2 0
#elif !defined(VIBES_DISABLE_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#include <emmintrin.h>
#define VIBES_HASH_AVX512 0
#define VIBES_HASH_SSE2 1
#else
#define VIBES_HASH_AVX512 0
#define VIBES_HASH_SSE2 0
#endif
#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

// The open-addressing table under every vibes unordered container.
//
// Cells come in groups. A key's hash picks its home group, and a cell in a full
// group overflows to the next group of the probe sequence. A full group records
// each key that overflowed past it in a small Bloom filter, so a search stops
// at the first group that has no record of its key. There are no tombstones.
//
// Two kinds of group share the probing, growth and erasure code:
//   key_groups  4 or 8-byte integer keys. The keys themselves fill one cache
//               line and are compared all at once.
//   tag_groups  any other key. One byte of each hash is compared first.
namespace vibes::detail::hashing {

struct inspect; // Defined by the tests.

// With at most this many keys that are not plain numbers, a search goes through all of them, with or without a hash.
#ifndef VIBES_MOST_WITHOUT_HASH
#define VIBES_MOST_WITHOUT_HASH 4
#endif

inline constexpr std::size_t npos = ~std::size_t{0};

// Whether the arguments are a single T, or two of which the first is a T. Not
// members of the containers, because GCC 13 doesn't take specializations there.
template<class T, class... Args>
inline constexpr bool just_one = false;
template<class T, class A>
inline constexpr bool just_one<T, A> = std::is_same_v<std::remove_cvref_t<A>, T>;
template<class T, class... Args>
inline constexpr bool first_of_two = false;
template<class T, class A, class B>
inline constexpr bool first_of_two<T, A, B> = std::is_same_v<std::remove_cvref_t<A>, T>;

// ------------------------------------------------------------------ hashes

// std::hash of an integer is usually the integer. Folding a 128-bit product
// spreads every input bit over the bits that pick groups and tags. A hasher
// that already does so can declare a member type is_avalanching.
inline std::uint64_t mix(std::uint64_t h) noexcept {
    constexpr std::uint64_t k = 0x9e3779b97f4a7c15ull;
#if defined(__SIZEOF_INT128__)
    __extension__ using wide = unsigned __int128;
    const wide p = static_cast<wide>(h) * k;
    return static_cast<std::uint64_t>(p) ^ static_cast<std::uint64_t>(p >> 64);
#elif defined(_MSC_VER) && defined(_M_X64)
    std::uint64_t high;
    const std::uint64_t low = _umul128(h, k, &high);
    return low ^ high;
#else
    h = (h ^ h >> 30) * 0xbf58476d1ce4e5b9ull;
    h = (h ^ h >> 27) * 0x94d049bb133111ebull;
    return h ^ h >> 31;
#endif
}

// The standard library hashes these strings by their bytes, in a function that
// is not inline. Nobody can replace it, so the tables may use a faster one.
// Strings of other types have no hash in the standard, and programs bring their own.
template<class C>
inline constexpr bool standard_letter = std::is_same_v<C, char> || std::is_same_v<C, wchar_t> || std::is_same_v<C, char8_t> || std::is_same_v<C, char16_t> || std::is_same_v<C, char32_t>;
template<class Hash>
inline constexpr bool standard_text_hash = false;
#if VIBES_WIDE_PRODUCT
template<class C>
inline constexpr bool standard_text_hash<std::hash<std::basic_string<C, std::char_traits<C>, std::allocator<C>>>> = standard_letter<C>;
template<class C>
inline constexpr bool standard_text_hash<std::hash<std::basic_string_view<C, std::char_traits<C>>>> = standard_letter<C>;

// The key may be anything that converts to the string that the hash takes.
template<class Text>
std::uint64_t hash_text(const std::hash<Text>&, const std::type_identity_t<Text>& text) noexcept {
    return hash_bytes(text.data(), text.size() * sizeof(typename Text::value_type));
}
#endif

template<class Hash, class Q>
std::uint64_t hash_with(const Hash& hash, const Q& q) noexcept(noexcept(hash(q))) {
#if VIBES_WIDE_PRODUCT
    if constexpr (standard_text_hash<Hash>) return hash_text(hash, q);
    else
#endif
    if constexpr (requires { typename Hash::is_avalanching; }) return static_cast<std::uint64_t>(hash(q));
    else return mix(static_cast<std::uint64_t>(hash(q)));
}

template<class T>
concept transparent = requires { typename T::is_transparent; };

// Keys that key_groups may compare bit by bit.
template<class Key, class Hash, class Equal>
inline constexpr bool plain_key = (std::is_integral_v<Key> || std::is_enum_v<Key> || std::is_pointer_v<Key>) &&
    (sizeof(Key) == 4 || sizeof(Key) == 8) &&
    (std::is_same_v<Equal, std::equal_to<Key>> || (std::is_same_v<Equal, std::equal_to<>> && !transparent<Hash>));

// Keys that are equal always have the same hash, because both come from the
// standard library. Programs may break that rule in their own functions, and
// also specialise std::hash and std::equal_to for their own types. For those,
// a hash has to match too. libstdc++ mostly checks that as well, but not always.
template<class Key>
inline constexpr bool library_key = std::is_arithmetic_v<Key>;
template<class C>
inline constexpr bool library_key<std::basic_string<C, std::char_traits<C>, std::allocator<C>>> = std::is_arithmetic_v<C>;
template<class C>
inline constexpr bool library_key<std::basic_string_view<C, std::char_traits<C>>> = std::is_arithmetic_v<C>;
template<class Key, class Hash, class Equal>
inline constexpr bool keys_suffice = library_key<Key> && std::is_same_v<Hash, std::hash<Key>> &&
    (std::is_same_v<Equal, std::equal_to<Key>> || std::is_same_v<Equal, std::equal_to<>>);

// a == b for strings. In large functions, GCC leaves the standard's as a call.
template<class Text>
[[gnu::always_inline]] inline bool same_text(const Text& a, const Text& b) noexcept {
    return a.size() == b.size() && !Text::traits_type::compare(a.data(), b.data(), a.size());
}
// same, as a branch. GCC would turn the result of comparing a single string into a value, and what
// depends on the search would wait for the whole comparison instead of going on with the likely answer.
[[gnu::always_inline]] inline bool branch_on(bool same) noexcept {
    if (!same) return false;
#if defined(__GNUC__) && !defined(__clang__)
    __asm__("");
#endif
    return true;
}

// ----------------------------------------------------------------- storage

// Aligned raw memory from any allocator. A small header in front remembers what
// to give back, so allocators need not support over-aligned types.
struct alignas(16) unit { std::byte bytes[16]; };
struct alignas(16) origin { unit* raw; std::size_t units; };
static_assert(sizeof(origin) == 16);

template<class A>
using unit_traits = typename std::allocator_traits<A>::template rebind_traits<unit>;

template<class A>
void* allocate(const A& alloc, std::size_t bytes, std::size_t align) {
    typename unit_traits<A>::allocator_type a(alloc);
    const std::size_t slack = align > 16 ? align - 16 : 0;
    const std::size_t units = 1 + (slack + bytes + 15) / 16;
    unit* raw = std::to_address(unit_traits<A>::allocate(a, units));
    auto at = reinterpret_cast<std::uintptr_t>(raw + 1);
    at = (at + slack) & ~static_cast<std::uintptr_t>(std::max<std::size_t>(align, 16) - 1);
    ::new (reinterpret_cast<void*>(at - 16)) origin{raw, units};
    return reinterpret_cast<void*>(at);
}
template<class A>
void deallocate(const A& alloc, void* p) noexcept {
    typename unit_traits<A>::allocator_type a(alloc);
    const origin o = *reinterpret_cast<origin*>(static_cast<std::byte*>(p) - 16);
    using pointer = typename unit_traits<A>::pointer;
    if constexpr (std::is_pointer_v<pointer>) unit_traits<A>::deallocate(a, o.raw, o.units);
    else unit_traits<A>::deallocate(a, std::pointer_traits<pointer>::pointer_to(*o.raw), o.units);
}

// What a table without memory points at: one group with nothing in it.
template<std::size_t Align>
alignas(Align) inline constexpr std::byte nothing[Align]{};
template<std::size_t Align>
std::byte* no_groups() noexcept { return const_cast<std::byte*>(nothing<Align>); }

inline void prefetch([[maybe_unused]] const void* p) noexcept {
#if defined(__GNUC__) || defined(__clang__)
    __builtin_prefetch(p);
#elif VIBES_HASH_AVX512 || VIBES_HASH_SSE2
    _mm_prefetch(static_cast<const char*>(p), _MM_HINT_T0);
#endif
}

// ------------------------------------------------------------------ groups

// A position is group << shift | index within the group.

// Fifteen tags and an 8-bit overflow filter in 16 bytes. The cells follow all
// the tags in one array.
template<class Cell>
class tag_groups {
    struct alignas(16) tags { std::uint8_t tag[15]; std::uint8_t overflow; };
    static_assert(sizeof(tags) == 16);

public:
    static constexpr std::size_t width = 15;
    static constexpr int shift = 4;
    static constexpr std::size_t alignment = std::max<std::size_t>(64, alignof(Cell));

private:
    tags* tags_ = reinterpret_cast<tags*>(no_groups<alignment>());
    Cell* cells_ = nullptr;

public:
    struct probe {
        std::uint8_t tag, bit;
        explicit probe(std::uint64_t h) noexcept : tag(static_cast<std::uint8_t>(h >> 56)), bit(static_cast<std::uint8_t>(1u << (h >> 56 & 7))) {
            tag |= tag == 0; // Zero marks an empty cell.
        }
    };

    Cell* cell(std::size_t pos) const noexcept { return cells_ + ((pos >> shift) * width + (pos & width)); }

protected:
    static constexpr std::size_t first_cell(std::size_t groups) noexcept {
        return (groups * sizeof(tags) + alignof(Cell) - 1) / alignof(Cell) * alignof(Cell);
    }
    // A lone group may have room for fewer than 15 cells. Free cells are taken
    // from the front, so the missing ones are never reached.
    static constexpr std::size_t cells_for_few(std::size_t n) noexcept { return n <= 3 ? 3 : n <= 7 ? 7 : 15; }
    static constexpr std::size_t bytes(std::size_t groups, std::size_t cells) noexcept { return first_cell(groups) + cells * sizeof(Cell); }

    void* base() const noexcept { return tags_; }
    bool has_cells() const noexcept { return cells_ != nullptr; }
    void attach(void* p, std::size_t groups) noexcept {
        tags_ = static_cast<tags*>(p);
        cells_ = reinterpret_cast<Cell*>(static_cast<std::byte*>(p) + first_cell(groups));
    }
    void detach() noexcept { *this = tag_groups(); }
    void empty_groups(std::size_t groups) noexcept { std::memset(static_cast<void*>(tags_), 0, groups * sizeof(tags)); }

    unsigned equal_tags(std::size_t g, std::uint8_t tag) const noexcept {
        const tags& t = tags_[g];
#if VIBES_HASH_AVX512
        return _mm_mask_cmpeq_epi8_mask(0x7fff, _mm_load_si128(reinterpret_cast<const __m128i*>(&t)), _mm_set1_epi8(static_cast<char>(tag)));
#elif VIBES_HASH_SSE2
        return static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128(reinterpret_cast<const __m128i*>(&t)),
            _mm_set1_epi8(static_cast<char>(tag))))) & 0x7fff;
#else
        unsigned m = 0;
        for (unsigned i = 0; i < width; ++i) m |= static_cast<unsigned>(t.tag[i] == tag) << i;
        return m;
#endif
    }
    // Writes all 16 bytes. The next search reads them at once, and after writing only one the CPU would make it wait.
    void set_tag(std::size_t g, std::size_t i, std::uint8_t tag) noexcept {
#if VIBES_HASH_AVX512
        auto* const at = reinterpret_cast<__m128i*>(&tags_[g]);
        _mm_store_si128(at, _mm_mask_set1_epi8(_mm_load_si128(at), static_cast<__mmask16>(1u << i), static_cast<char>(tag)));
#else
        tags_[g].tag[i] = tag;
#endif
    }
    unsigned free(std::size_t g) const noexcept { return equal_tags(g, 0); }
    unsigned used(std::size_t g) const noexcept { return free(g) ^ 0x7fff; }

    // The tag filters, then same(cell) decides.
    template<class Key, class Same>
    int find_in(std::size_t g, const probe& p, const Key&, Same& same) const {
        const Cell* cells = cells_ + g * width;
        for (unsigned m = equal_tags(g, p.tag); m; m &= m - 1) {
            const int i = std::countr_zero(m);
            if (same(cells[i])) [[likely]] return i;
        }
        return -1;
    }
    // The same for table::seek().
    template<class Key, class Same>
    [[gnu::always_inline]] Cell* seek_in(std::size_t g, std::uint64_t h, const Key&, Same& same) const {
        const unsigned tag = static_cast<unsigned>(h >> 56);
        Cell* const cells = cells_ + g * width;
        for (unsigned m = equal_tags(g, static_cast<std::uint8_t>(tag + (tag == 0))); m; m &= m - 1) {
            Cell* const c = cells + std::countr_zero(m);
            if (same(*c)) [[likely]] return c;
        }
        return nullptr;
    }
    bool passed(std::size_t g, std::uint64_t h) const noexcept { return tags_[g].overflow >> (h >> 56 & 7) & 1; }
    // For buckets, see bucket_shape. Which cells can have keys of a part.
    static unsigned part(std::uint64_t h) noexcept { return probe(h).tag; }
    unsigned in_part(std::size_t g, unsigned part, unsigned parts) const noexcept {
#if VIBES_HASH_AVX512 || VIBES_HASH_SSE2
        const __m128i all = _mm_load_si128(reinterpret_cast<const __m128i*>(tags_ + g));
        const __m128i same = _mm_cmpeq_epi8(_mm_and_si128(all, _mm_set1_epi8(static_cast<char>(parts - 1))), _mm_set1_epi8(static_cast<char>(part)));
        return static_cast<unsigned>(_mm_movemask_epi8(same)) & used(g);
#else
        unsigned m = 0;
        for (unsigned i = 0; i < width; ++i) m |= static_cast<unsigned>((tags_[g].tag[i] & (parts - 1)) == part) << i;
        return m & used(g);
#endif
    }
    // Tag 1 also stands for 0, which has another bit.
    bool part_overflowed(std::size_t g, unsigned part) const noexcept { return tags_[g].overflow & (1u << (part & 7) | (part == 1)); }
    // Cells and tags are apart in memory. Asking for both at once saves waiting
    // for one after the other in a table larger than the cache.
    void expect(std::size_t g) const noexcept { prefetch(cells_ + g * width); }
    void fetch(std::size_t g) const noexcept { prefetch(tags_ + g); expect(g); }

    bool overflowed(std::size_t g, const probe& p) const noexcept { return tags_[g].overflow & p.bit; }
    bool overflowed(std::size_t g) const noexcept { return tags_[g].overflow; }
    void set_overflow(std::size_t g, const probe& p) noexcept { tags_[g].overflow |= p.bit; }
    template<class Key>
    void place_in(std::size_t g, std::size_t i, const probe& p, const Key&, Cell value) noexcept {
        cells_[g * width + i] = value;
        set_tag(g, i, p.tag);
    }
    void unmark(std::size_t pos) noexcept {
        if constexpr (requires { requires Cell::busy(); }) unmark_in_a_call(pos);
        else set_tag(pos >> shift, pos & width, 0);
    }
    // Erasing such elements is long already. Any more code, and GCC stops inlining searches nearby.
    [[gnu::noinline]] void unmark_in_a_call(std::size_t pos) noexcept { set_tag(pos >> shift, pos & width, 0); }
    void refresh(std::size_t i, std::uint64_t h) noexcept { tags_[0].tag[i] = probe(h).tag; }
    // Fills an empty lone group with what each(put) passes to put(hash, cell). Writes all tags at once, since reading
    // 16 bytes just after writing some of them one by one makes the CPU wait.
    template<class Each>
    std::size_t fill_group(Each each) noexcept {
        std::uint64_t word[2]{};
        std::size_t n = 0;
        each([&](std::uint64_t h, Cell value) {
            word[n / 8] |= std::uint64_t{probe(h).tag} << n % 8 * 8;
            cells_[n++] = value;
        });
#if VIBES_HASH_AVX512 || VIBES_HASH_SSE2
        _mm_store_si128(reinterpret_cast<__m128i*>(tags_), _mm_set_epi64x(static_cast<long long>(word[1]), static_cast<long long>(word[0])));
#else
        tags t{};
        for (std::size_t i = 0; i < n; ++i) t.tag[i] = static_cast<std::uint8_t>(word[i / 8] >> i % 8 * 8);
        tags_[0] = t;
#endif
        return n;
    }
    // A group as in another table, with to(cell) for each cell.
    template<class To>
    void copy_group(std::size_t g, const tag_groups& o, To to) noexcept {
        tags_[g] = o.tags_[g];
        const unsigned used = o.used(g);
        if (!(used & (used + 1))) {
            const auto count = static_cast<std::size_t>(std::popcount(used));
            for (std::size_t j = 0; j < count; ++j) cells_[g * width + j] = to(o.cells_[g * width + j]);
            return;
        }
        for (unsigned m = used; m; m &= m - 1) {
            const std::size_t i = g * width + static_cast<std::size_t>(std::countr_zero(m));
            cells_[i] = to(o.cells_[i]);
        }
    }
};

template<class Key, class Word>
struct alignas(64) key_line {
    static constexpr std::size_t width = 64 / sizeof(Key) - 1;
    Key key[width];
    Word marks; // Low half: which keys are in use. High half: the overflow filter.
};
template<class Cell, std::size_t N>
struct cell_array { alignas(Cell) std::byte bytes[N * sizeof(Cell)]; };
template<std::size_t N>
struct cell_array<void, N> {};

// One cache line with 15 or 7 keys and their marks. Each group's cells follow
// its keys directly. Cell is void for a set.
template<class Key, class Cell>
class key_groups {
    using word = std::conditional_t<sizeof(Key) == 4, std::uint32_t, std::uint64_t>;
    using line = key_line<Key, word>;
    static_assert(sizeof(line) == 64);
    struct group : line, cell_array<Cell, line::width> {};

public:
    static constexpr std::size_t width = line::width;
    static constexpr int shift = sizeof(Key) == 4 ? 4 : 3;
    static constexpr std::size_t alignment = alignof(group);

private:
    group* groups_ = reinterpret_cast<group*>(no_groups<alignment>());
    static constexpr int half = sizeof(word) * CHAR_BIT / 2;
    static constexpr word all = (word{1} << width) - 1;

public:
    struct probe {
        word bit;
        explicit probe(std::uint64_t h) noexcept : bit(word{1} << (half + static_cast<int>(h >> (sizeof(Key) == 4 ? 60 : 59)))) {}
    };

    const Key& key(std::size_t pos) const noexcept { return groups_[pos >> shift].key[pos & width]; }
    Cell* cell(std::size_t pos) const noexcept requires (!std::is_void_v<Cell>) {
        return cell_in(pos >> shift, pos & width);
    }
    Cell* cell_in(std::size_t g, std::size_t i) const noexcept requires (!std::is_void_v<Cell>) {
        return reinterpret_cast<Cell*>(groups_[g].bytes) + i;
    }

protected:
    static constexpr std::size_t cells_for_few(std::size_t) noexcept { return width; }
    static constexpr std::size_t bytes(std::size_t groups, std::size_t) noexcept { return groups * sizeof(group); }

    void* base() const noexcept { return groups_; }
    void attach(void* p, std::size_t) noexcept { groups_ = static_cast<group*>(p); }
    void detach() noexcept { *this = key_groups(); }
    void empty_groups(std::size_t groups) noexcept { for (std::size_t g = 0; g < groups; ++g) groups_[g].marks = 0; }

    unsigned used(std::size_t g) const noexcept { return static_cast<unsigned>(groups_[g].marks & all); }
    unsigned free(std::size_t g) const noexcept { return static_cast<unsigned>(~groups_[g].marks & all); }

    // At most one key can match, so same() is not needed.
    unsigned matches(std::size_t g, const Key& k) const noexcept {
        const group& at = groups_[g];
        unsigned m;
#if VIBES_HASH_AVX512
        const __m512i keys = _mm512_load_si512(&at);
        if constexpr (sizeof(Key) == 4) m = _mm512_cmpeq_epi32_mask(keys, _mm512_set1_epi32(std::bit_cast<int>(k)));
        else m = _mm512_cmpeq_epi64_mask(keys, _mm512_set1_epi64(std::bit_cast<long long>(k)));
#else
        // Vectors of two keys gain too little.
#if VIBES_NARROW
        if constexpr (VIBES_NARROW == 32 || sizeof(Key) == 4) m = narrow::match_cells<width + 1>(at.key, k);
        else
#endif
        {
            m = 0;
            for (unsigned i = 0; i < width; ++i) m |= static_cast<unsigned>(at.key[i] == k) << i;
        }
#endif
        // The spare bit after the keys stays clear. The filter starts above
        // all comparison bits, including the lane containing the marks.
        return m & static_cast<unsigned>(at.marks);
    }
    // The same, but reads the marks only as one word. Reading them with the keys right after erasing an element,
    // which writes them, would make the CPU wait.
    unsigned matches_apart(std::size_t g, const Key& k) const noexcept {
#if VIBES_HASH_AVX512
        const Key* const keys = groups_[g].key;
        constexpr std::size_t second = width - 32 / sizeof(Key);
        const __m256i low = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(keys));
        const __m256i high = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(keys + second));
        unsigned m;
        if constexpr (sizeof(Key) == 4) {
            const __m256i q = _mm256_set1_epi32(std::bit_cast<int>(k));
            m = _mm256_cmpeq_epi32_mask(low, q) | static_cast<unsigned>(_mm256_cmpeq_epi32_mask(high, q)) << second;
        } else {
            const __m256i q = _mm256_set1_epi64x(std::bit_cast<long long>(k));
            m = _mm256_cmpeq_epi64_mask(low, q) | static_cast<unsigned>(_mm256_cmpeq_epi64_mask(high, q)) << second;
        }
        return m & static_cast<unsigned>(groups_[g].marks);
#else
        return matches(g, k);
#endif
    }
    template<class Same>
    int find_in(std::size_t g, const probe&, const Key& k, Same&) const noexcept {
        const unsigned m = matches(g, k);
        return m ? std::countr_zero(m) : -1;
    }
    template<class Same>
    [[gnu::always_inline]] Cell* seek_in(std::size_t g, std::uint64_t, const Key& k, Same&) const noexcept requires (!std::is_void_v<Cell>) {
        const unsigned m = matches(g, k);
        return m ? cell_in(g, static_cast<std::size_t>(std::countr_zero(m))) : nullptr;
    }
    bool passed(std::size_t g, std::uint64_t h) const noexcept { return groups_[g].marks >> (half + static_cast<int>(part(h))) & 1; }
    static unsigned part(std::uint64_t h) noexcept { return static_cast<unsigned>(h >> (sizeof(Key) == 4 ? 60 : 59)); }
    unsigned in_part(std::size_t g, unsigned, unsigned) const noexcept { return used(g); } // The caller hashes the keys.
    bool part_overflowed(std::size_t g, unsigned part) const noexcept {
        if constexpr (sizeof(Key) == 4) return groups_[g].marks >> (half + static_cast<int>(part)) & 1;
        else return groups_[g].marks >> half & std::uint64_t{0x01010101} << part;
    }
    void expect(std::size_t) const noexcept {}
    void fetch(std::size_t g) const noexcept { prefetch(groups_ + g); }

    bool overflowed(std::size_t g, const probe& p) const noexcept {
#if VIBES_NARROW && defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__)
        // GCC uses the zero of a & again as the null that a failed search returns. What the
        // caller makes of that then waits for this group to arrive from memory, although the
        // CPU has guessed the answer long ago. With AVX-512 this costs hash joins more than it gains.
        bool yes;
        asm("test %2, %1" : "=@ccnz"(yes) : "r"(groups_[g].marks), "r"(p.bit));
        return yes;
#else
        return groups_[g].marks & p.bit;
#endif
    }
    bool overflowed(std::size_t g) const noexcept { return groups_[g].marks >> half; }
    void set_overflow(std::size_t g, const probe& p) noexcept { groups_[g].marks |= p.bit; }
    template<class C>
    void place_in(std::size_t g, std::size_t i, const probe&, const Key& k, C value) noexcept {
        group& at = groups_[g];
        // The first free bit is in the key field, so the carry stops before the filter.
        const word marks = at.marks;
        *cell_in(g, i) = value;
        ::new (static_cast<void*>(at.key + i)) Key(k);
        at.marks = marks | (marks + 1);
    }
    void refresh(std::size_t i, const Key& k) noexcept { groups_[0].key[i] = k; }
    // A group as in another table, with to(cell) for each cell.
    template<class To>
    void copy_group(std::size_t g, const key_groups& o, To to) noexcept {
        static_cast<line&>(groups_[g]) = o.groups_[g];
        const unsigned used = o.used(g);
        if (!(used & (used + 1))) {
            const auto count = static_cast<std::size_t>(std::popcount(used));
            for (std::size_t i = 0; i < count; ++i) *cell_in(g, i) = to(*o.cell_in(g, i));
            return;
        }
        for (unsigned m = used; m; m &= m - 1) {
            const auto i = static_cast<std::size_t>(std::countr_zero(m));
            *cell_in(g, i) = to(*o.cell_in(g, i));
        }
    }
    void unmark_match(std::size_t g, unsigned m) noexcept { groups_[g].marks ^= m; }
    void unmark(std::size_t pos) noexcept { groups_[pos >> shift].marks &= ~(word{1} << (pos & width)); }
};

// ----------------------------------------------------------------- buckets

// The tables have no chains, so the buckets of the standard's interface are made up. There are
// exactly as many as a table takes elements before it grows, since programs expect that nothing
// happens until size() is bucket_count(). A bucket has the keys with the same home group whose
// tag or overflow bit ends in one of a few values next to each other, its parts.
struct bucket_shape {
    std::size_t groups = 1, buckets = 1;
    unsigned parts = 1; // Of a group, a power of two and at least as many as it has buckets.

    std::size_t in_group(std::size_t g) const noexcept { return (buckets >> std::countr_zero(groups)) + (g < (buckets & (groups - 1))); }
    std::size_t bucket(std::size_t g, std::size_t part) const noexcept { return g + groups * (part * in_group(g) >> std::countr_zero(parts)); }
};

// ------------------------------------------------------------------- table

// Finds, places and removes cells. The container on top constructs and destroys
// what is in them, and frees the memory with release().
// With Asked, the container on top asks allocated() before any search, as it may have an element without a table.
// The mask answers that, since a search needs it anyway.
template<class Groups, bool Asked = false>
class table : public Groups {
    static constexpr std::size_t no_groups_yet = Asked ? ~std::size_t{0} : 0;
    std::size_t mask_ = no_groups_yet; // Number of groups - 1. The number is a power of two.
    std::size_t size_ = 0;
    std::size_t limit_ = 0; // Grow or rebuild when size_ would exceed this.

    friend struct inspect;

public:
    using Groups::width, Groups::shift;
    using probe = typename Groups::probe;

    std::size_t size() const noexcept { return size_; }
    std::size_t limit() const noexcept { return limit_; }
    std::size_t groups() const noexcept { return mask_ + 1; }
    std::size_t home(std::uint64_t h) const noexcept { return static_cast<std::size_t>(h) & mask_; }
    // Not by the address of no_groups(): a program and its plugins can each have their own.
    // Tags have a pointer that is null without memory. Asking it costs SymEngine's 'series' nothing, the number
    // of cells 3%, because GCC then inlines other things.
    bool allocated() const noexcept {
        if constexpr (Asked) return mask_ != no_groups_yet;
        else if constexpr (requires { this->has_cells(); }) return this->has_cells();
        else return cells_and_state_ >> 2 != 0;
    }
    const void* memory() const noexcept { return this->base(); }

    // ------------------------------------------------------- sizes

    // One group may fill up completely. More groups stay at most 7/8 full.
    static constexpr std::size_t limit_of(std::size_t cells) noexcept { return cells <= width ? cells : cells - cells / 8; }
    static constexpr std::size_t groups_of(std::size_t cells) noexcept { return cells <= width ? 1 : cells / width; }

    // The smallest table, in cells, that takes n elements without growing.
    static constexpr std::size_t cells_for(std::size_t n) noexcept {
        if (n <= width) return Groups::cells_for_few(n);
        std::size_t groups = std::bit_ceil(n / width + 1);
        while (limit_of(groups * width) < n) groups *= 2;
        return groups * width;
    }
    std::size_t cells() const noexcept { return static_cast<std::size_t>(cells_and_state_ >> 2); }

    // Two bits for the container on top. Only release() forgets them.
    unsigned state() const noexcept { return static_cast<unsigned>(cells_and_state_ & 3); }
    void set_state(unsigned s) noexcept { cells_and_state_ = (cells_and_state_ & ~std::uint64_t{3}) | s; }

    // Erasing next to an overflowed group lowers limit_, because the overflow
    // filter keeps its bits. If that is why we ran out, the same size will do.
    std::size_t cells_for_one_more() const noexcept {
        const std::size_t most = limit_of(cells());
        // Automatic growth buys a whole group of pointers. Avoid rehashing at 4 and 8.
        if (most < width) return width;
        return size_ < most - most / 4 ? cells() : cells_for(most + 1);
    }

    // ------------------------------------------------------- memory

    template<class A>
    void allocate(const A& alloc, std::size_t cells) {
        allocate_unset(alloc, cells);
        this->empty_groups(groups());
    }
    // The groups hold nothing sensible until copy_places() fills them.
    template<class A>
    void allocate_unset(const A& alloc, std::size_t cells) {
        const std::size_t groups = groups_of(cells);
        this->attach(hashing::allocate(alloc, Groups::bytes(groups, cells), Groups::alignment), groups);
        mask_ = groups - 1;
        size_ = 0;
        cells_and_state_ = std::uint64_t{cells} << 2 | state();
        limit_ = limit_of(cells);
    }
    template<class A>
    void release(const A& alloc) noexcept {
        if (allocated()) hashing::deallocate(alloc, this->base());
        *this = table();
    }
    // Not as a whole, because Clang would copy that in pieces that overlap. When the table is moved on, the CPU
    // would have to wait before it can read those.
    void steal(table& o) noexcept {
        static_cast<Groups&>(*this) = o;
        mask_ = o.mask_;
        size_ = o.size_;
        limit_ = o.limit_;
        cells_and_state_ = o.cells_and_state_;
        o = table();
    }
    void forget_all() noexcept { // Every cell is free again. The memory stays.
        size_ = 0;
        if (!allocated()) return;
        this->empty_groups(groups());
        limit_ = limit_of(cells());
    }
    // A container may keep its first few elements out of the table. While the
    // table has no memory, it only counts them.
    void count_one() noexcept { ++size_; }
    template<class Each>
    void fill(Each each) noexcept { size_ = this->fill_group(each); }
    // In one group only the keys or tags change. The cells still point to live elements.
    template<class KeyOf>
    void refresh_group(KeyOf key) noexcept {
        const auto update = [&](std::size_t i) { this->refresh(i, key(*this->cell(i))); };
        const unsigned m = this->used(0);
        if (m & (m + 1)) {
            for (auto mask = m; mask; mask &= mask - 1) update(static_cast<std::size_t>(std::countr_zero(mask)));
        } else for (std::size_t i = 0; i != size_; ++i) update(i);
    }
    void uncount_one() noexcept { --size_; }
    // Tables with equal keys count all elements, but have a cell only for the first of each key.
    void count_as(std::size_t n) noexcept { size_ = n; }
    // Byte for byte, from a table with as many cells. For trivially copyable cells.
    void copy_bytes(const table& o) noexcept {
        std::memcpy(this->base(), o.base(), Groups::bytes(groups(), cells()));
        size_ = o.size_;
        limit_ = o.limit_;
    }

    // Every key where another table has it, which has as many cells. to(cell) gives the new cells.
    template<class To>
    void copy_places(const table& o, To to) noexcept {
        for (std::size_t g = 0; g <= mask_; ++g) this->copy_group(g, o, to);
        size_ = o.size_;
        limit_ = o.limit_;
    }

    // ------------------------------------------------------- lookup

    // For plain keys, whether k is here, or the address of its cell. Neither
    // packs a position.
    template<bool Value, class Key>
#if defined(_MSC_VER) && !defined(__clang__)
    // Otherwise MSVC can call this once per key in a membership loop.
    __forceinline
#endif
    auto lookup_key(std::uint64_t h, const Key& k) const noexcept {
        const probe p(h);
        std::size_t g = home(h);
        for (std::size_t step = 0;;) {
            const unsigned m = this->matches(g, k);
            if constexpr (Value) {
                if (m) return this->cell_in(g, std::countr_zero(m));
                if (!this->overflowed(g, p)) [[likely]] break;
            } else {
                // Whether this group has overflowed is easy to guess. Whether it has the key is not.
                if (!this->overflowed(g, p)) [[likely]] return m != 0;
                if (m) return true;
            }
            if (++step > mask_) break;
            g = (g + step) & mask_;
        }
        if constexpr (Value) return static_cast<decltype(this->cell_in(0, 0))>(nullptr);
        else return false;
    }

    // The position of the key, or npos. same(cell) compares one candidate.
    template<class Key, class Same>
    std::size_t find(std::uint64_t h, const Key& k, Same same) const {
        const probe p(h);
        std::size_t g = home(h);
        this->expect(g);
        for (std::size_t step = 0;;) {
            const int i = this->find_in(g, p, k, same);
            if (i >= 0) [[likely]] return g << shift | static_cast<std::size_t>(i);
            if (!this->overflowed(g, p)) [[likely]] return npos;
            if (++step > mask_) return npos;
            g = (g + step) & mask_;
        }
    }

    // The cell of the key, or null. Only the first group is searched inline, where nearly all keys are.
    template<class Key, class Same>
    [[gnu::always_inline]] auto seek(std::uint64_t h, const Key& k, Same same) const {
        const std::size_t g = home(h);
        this->expect(g);
        auto* const c = this->seek_in(g, h, k, same);
        if (c || !this->passed(g, h)) [[likely]] return c;
        return seek_on(g, h, k, same);
    }
    // For an insertion, which often follows an erasure.
    template<class Key>
    auto seek_apart(std::uint64_t h, const Key& k) const noexcept {
        const std::size_t g = home(h);
        if (const unsigned m = this->matches_apart(g, k)) return this->cell_in(g, static_cast<std::size_t>(std::countr_zero(m)));
        if (!this->passed(g, h)) [[likely]] return decltype(this->cell_in(g, 0))(nullptr);
        return seek_on(g, h, k, k);
    }
    // In a table with one group, a plain key needs no hash.
    template<class Key>
    [[gnu::always_inline]] auto seek_lone(const Key& k) const noexcept { return this->seek_in(0, 0, k, k); }

    // ----------------------------------------------------- changes

    // Start loading the group that a key will probably go to.
    void prefetch_home(std::uint64_t h) const noexcept { this->fetch(home(h)); }

    // The element is already constructed. Keep group and slot separate
    // so that writing the cell needs no second group address calculation.
    template<class Key, class Cell>
    void place(std::uint64_t h, const Key& k, Cell value) noexcept { place_here(h, k, value); }
    // The same, always inlined, for loops. As a call, it would write size_ in memory, and GCC then reads
    // several members at once after each call, which waits until that write has reached the cache.
    template<class Key, class Cell>
    [[gnu::always_inline]] void place_here(std::uint64_t h, const Key& k, Cell value) noexcept {
        const probe p(h);
        std::size_t g = home(h);
        for (std::size_t step = 0;;) {
            if (const unsigned m = this->free(g)) [[likely]] {
                this->place_in(g, static_cast<std::size_t>(std::countr_zero(m)), p, k, value);
                ++size_;
                return;
            }
            this->set_overflow(g, p);
            g = (g + ++step) & mask_;
        }
    }
    // Fills a small table that is still empty. Counting what each group has avoids reading tags or marks
    // that were written just before, which makes the CPU wait.
    class newcomers {
    public:
        static constexpr std::size_t most = 256;
        explicit newcomers(table& to) noexcept : to_(to) { std::memset(count_, 0, to.groups()); }
        newcomers(const newcomers&) = delete;
        template<class Key, class Cell>
        void place(std::uint64_t h, const Key& k, Cell value) noexcept {
            const probe p(h);
            std::size_t g = to_.home(h);
            for (std::size_t step = 0; count_[g] == width; g = (g + ++step) & to_.mask_) to_.set_overflow(g, p);
            to_.place_in(g, count_[g]++, p, k, value);
        }

    private:
        table& to_;
        std::uint8_t count_[most];
    };
    // Whole keys have a single matching bit. Use it directly and keep the
    // group address for the cell, without packing and unpacking a position.
    template<class Key>
    auto remove_key(std::uint64_t h, const Key& k) noexcept {
        const probe p(h);
        std::size_t g = home(h);
        for (std::size_t step = 0;;) {
            if (const unsigned m = this->matches(g, k)) [[likely]] {
                auto* cell = this->cell_in(g, static_cast<std::size_t>(std::countr_zero(m)));
                --size_;
                this->unmark_match(g, m);
                limit_ -= this->overflowed(g);
                return cell;
            }
            if (!this->overflowed(g, p) || ++step > mask_) break;
            g = (g + step) & mask_;
        }
        return static_cast<decltype(this->cell_in(g, 0))>(nullptr);
    }
    void remove(std::size_t pos) noexcept {
        this->unmark(pos);
        --size_;
        limit_ -= this->overflowed(pos >> shift);
    }

    // --------------------------------------------------- iteration

    std::size_t first() const noexcept { return first_from(0); }
    std::size_t next(std::size_t pos) const noexcept {
        const unsigned m = this->used(pos >> shift) >> (pos & width) >> 1;
        if (m) [[likely]] return pos + 1 + static_cast<std::size_t>(std::countr_zero(m));
        return first_from((pos >> shift) + 1);
    }
    // Whether some key is at a position that may come from an older table.
    bool holds(std::size_t pos) const noexcept { return pos >> shift <= mask_ && this->used(pos >> shift) >> (pos & width) & 1; }

    // ----------------------------------------------------- buckets

    // While the table has no memory, the container keeps up to few elements without it.
    bucket_shape shape(std::size_t few) const noexcept {
        if (!allocated()) return {1, few, static_cast<unsigned>(std::bit_ceil(few))};
        return {groups(), limit_of(cells()), static_cast<unsigned>(width + 1)};
    }
    static std::size_t bucket(const bucket_shape& s, std::uint64_t h) noexcept {
        return s.bucket(static_cast<std::size_t>(h) & (s.groups - 1), Groups::part(h) & (s.parts - 1));
    }
    // f(position) for all keys of a bucket, as numbered when the table had the shape s, and maybe for others.
    // The table may have grown since. The keys of one group are then at home in every group with the same
    // low bits, and some positions may come twice.
    template<class F>
    void each_near(const bucket_shape& s, std::size_t bucket, F f) const {
        const std::size_t first = bucket & (s.groups - 1);
        unsigned from = 0, to = s.parts;
        while (s.bucket(first, from) != bucket) ++from;
        while (s.bucket(first, to - 1) != bucket) --to;
        for (std::size_t home = first; home < groups(); home += s.groups)
            for (std::size_t g = home, step = 0;;) {
                unsigned m = 0;
                bool more = false;
                for (unsigned part = from; part < to; ++part) {
                    m |= this->in_part(g, part, s.parts);
                    more = more || this->part_overflowed(g, part);
                }
                for (; m; m &= m - 1) f(g << shift | static_cast<std::size_t>(std::countr_zero(m)));
                if (!more || ++step >= groups()) break;
                g = (g + step) & mask_;
            }
    }
    // About how many cells are taken, from a few groups. A cell can stand for many elements.
    std::size_t taken() const noexcept {
        const std::size_t some = std::min<std::size_t>(groups(), 16);
        std::size_t n = 0;
        for (std::size_t g = 0; g < some; ++g) n += static_cast<std::size_t>(std::popcount(this->used(g)));
        return n * (groups() / some);
    }
    // f may remove the position it is given.
    template<class F>
    void for_each(F f) const {
        if (!size_) return;
        for (std::size_t g = 0; g <= mask_; ++g)
            for (unsigned m = this->used(g); m; m &= m - 1) {
                const std::size_t pos = g << shift | static_cast<std::size_t>(std::countr_zero(m));
                if constexpr (std::is_same_v<decltype(f(pos)), bool>) {
                    if (!f(pos)) return;
                } else f(pos);
            }
    }

private:
    template<class Key, class Same>
    [[gnu::noinline]] auto seek_on(std::size_t g, std::uint64_t h, const Key& k, Same same) const {
        for (std::size_t step = 1; step <= mask_; ++step) {
            g = (g + step) & mask_;
            auto* const c = this->seek_in(g, h, k, same);
            if (c || !this->passed(g, h)) return c;
        }
        return decltype(this->seek_in(g, h, k, same))(nullptr);
    }
    std::size_t first_from(std::size_t g) const noexcept {
        for (; g <= mask_; ++g)
            if (const unsigned m = this->used(g)) return g << shift | static_cast<std::size_t>(std::countr_zero(m));
        return npos;
    }

    // The state takes no extra space. It is always written with the rest: after writing only a part, the
    // CPU has to wait before it can read the whole, for instance when a small table is moved.
    std::uint64_t cells_and_state_ = 0;
};

} // namespace vibes::detail::hashing
