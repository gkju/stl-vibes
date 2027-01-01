#pragma once

#include "checked.hpp"
#include "failure.hpp"
#include "found.hpp"
#include "hash_table.hpp"
#include "plain_keys.hpp"
#include "values.hpp"

#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>

// The table under growset and growmap.
//
// Lines of 64 bytes are compared all at once. A line holds 8 or 16 keys, or for longer
// keys a 32-bit print of each of 16, and is filled from the front. The values, or the
// longer keys with their values, follow it. A key whose line is full goes to the next
// line. Nothing is ever erased, so a search can stop at the first line with a free cell,
// and there is nothing else to keep up to date.
//
// The first line for a key is (key * factor) >> shift. With a large odd factor this is
// Fibonacci hashing. With 2^64 / span as the factor, where span is the distance between
// the smallest and the largest key, the same two instructions spread the keys over the
// table in their own order. Then keys that are close, such as neighbours in a mesh or in a
// sparse matrix, share cache lines and pages. Whenever the table grows it looks at some of
// its keys, tries that, and goes back to hashing if too many would miss their first line.
// Tables from this many bytes on have bits that answer for most missing keys. Tests make it small.
#ifndef VIBES_GROW_BITS_FROM
#define VIBES_GROW_BITS_FROM (std::size_t{8} << 20)
#endif
namespace vibes::detail::growing {

template<class Key, class Mapped>
struct entry {
    Key key;
    Mapped value;
    template<class... Args>
    explicit entry(const Key& k, Args&&... args) : key(k), value(std::forward<Args>(args)...) {}
};
template<class Key>
struct entry<Key, void> {
    Key key;
    explicit entry(const Key& k) : key(k) {}
};

// Lines of whole keys. One value stands for a free cell, and a key that equals it has a
// place of its own behind the table.
template<class Key, class Mapped>
struct whole_line {
    using mark = typename plain::code<Key>::type;
    using cell = Mapped; // void for sets.
    static constexpr int width = 64 / sizeof(mark);
    static constexpr mark free = static_cast<mark>(0x8f3c1a5b7d2e4961u);
    static constexpr bool one_word = true;
};
// Lines of prints. A print is odd, so 0 stands for a free cell.
template<class Key, class Mapped>
struct print_line {
    using mark = std::uint32_t;
    using cell = entry<Key, Mapped>;
    static constexpr int width = 16;
    static constexpr mark free = 0;
    static constexpr bool one_word = false;
};

template<class Mark>
struct alignas(64) free_line {
    Mark at[64 / sizeof(Mark)];
    constexpr explicit free_line(Mark free) : at() { for (Mark& m : at) m = free; }
};
template<class Line>
inline constexpr free_line<typename Line::mark> nowhere{Line::free};

// Which marks of a line equal m, one bit for each.
template<class Mark>
[[gnu::always_inline]] inline unsigned match(const std::byte* line, Mark m) noexcept {
#if VIBES_HASH_AVX512
    const __m512i v = _mm512_load_si512(line);
    __mmask16 mask;
    if constexpr (sizeof(Mark) == 4) mask = _mm512_cmpeq_epi32_mask(v, _mm512_set1_epi32(static_cast<int>(m)));
    else mask = _mm512_cmpeq_epi64_mask(v, _mm512_set1_epi64(static_cast<long long>(m)));
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ == 14 && __GNUC_MINOR__ <= 2
    // GCC 14.2 can spill a byte or word and reload four bytes, turning misses into hits.
    // Moving directly from a mask register clears the high bits for either width.
    unsigned bits;
    __asm__("kmovw {%1, %0|%0, %1}" : "=r"(bits) : "k"(mask));
    return bits;
#else
    return mask;
#endif
#elif VIBES_HASH_SSE2
    const auto* v = reinterpret_cast<const __m128i*>(line);
    unsigned found = 0;
    if constexpr (sizeof(Mark) == 4) {
        const __m128i w = _mm_set1_epi32(static_cast<int>(m));
        const auto two = [&](int i) { return _mm_packs_epi32(_mm_cmpeq_epi32(_mm_load_si128(v + i), w), _mm_cmpeq_epi32(_mm_load_si128(v + i + 1), w)); };
        found = static_cast<unsigned>(_mm_movemask_epi8(_mm_packs_epi16(two(0), two(2))));
    } else {
        const __m128i w = _mm_set1_epi64x(static_cast<long long>(m));
        // Both halves of a key have to match. There is no such comparison before SSE4.1.
        const auto one = [&](int i) {
            const __m128i e = _mm_cmpeq_epi32(_mm_load_si128(v + i), w);
            return static_cast<unsigned>(_mm_movemask_pd(_mm_castsi128_pd(_mm_and_si128(e, _mm_shuffle_epi32(e, 0xb1)))));
        };
        found = one(0) | one(1) << 2 | one(2) << 4 | one(3) << 6;
    }
    return found;
#else
    unsigned found = 0;
    for (unsigned i = 0; i < 64 / sizeof(Mark); ++i) found |= static_cast<unsigned>(reinterpret_cast<const Mark*>(line)[i] == m) << i;
    return found;
#endif
}

template<class Table, bool Const>
class grow_iterator;

template<class Mapped> struct map_types { using mapped_type = Mapped; };
template<> struct map_types<void> {};

template<class Key, class Mapped, class Allocator>
class grow_table : public map_types<Mapped> {
    static_assert(plain::usable<Key>(), "Keys must be numbers, enums or pointers, or pairs, tuples, arrays or structs without padding of them. Use vibes::fast_unordered_map or fast_unordered_set for others.");
    static constexpr bool is_map = !std::is_void_v<Mapped>;

    template<class, bool> friend class grow_iterator;
    friend struct inspect; // Defined by the tests.

    using line = typename std::conditional_t<plain::whole<Key>, std::type_identity<whole_line<Key, Mapped>>, std::type_identity<print_line<Key, Mapped>>>::type;
    using mark = typename line::mark;
    static constexpr bool one_word = line::one_word;
    static constexpr int width = line::width;
    using alloc_traits = std::allocator_traits<Allocator>;
    using mapped = std::conditional_t<is_map, Mapped, char>; // Keeps the signatures below valid for sets.

    // The cells of a line lie behind it. Only a set of short keys has none.
    static constexpr bool has_cells = !std::is_void_v<typename line::cell>;
    using cell = std::conditional_t<has_cells, typename line::cell, char>;
    static_assert(alignof(cell) <= 64, "Values are aligned to 64 bytes at most. Use vibes::unordered_map for others.");
    static constexpr std::size_t cell_bytes() noexcept { return has_cells ? sizeof(cell) : 0; }
    static constexpr std::size_t stride() noexcept { return 64 + (width * cell_bytes() + 63) / 64 * 64; }

    struct spot {
        std::byte* at = nullptr; // The line.
        unsigned i = 0;
        explicit operator bool() const noexcept { return at != nullptr; }
    };
    struct placed { spot where; bool added; };

public:
    using key_type = Key;
    using value_type = std::conditional_t<is_map, std::pair<const Key, mapped>, Key>;
    using allocator_type = Allocator;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using const_iterator = grow_iterator<grow_table, true>;
    using iterator = std::conditional_t<is_map, grow_iterator<grow_table, false>, const_iterator>;

    grow_table() = default;
    explicit grow_table(const Allocator& alloc) noexcept : alloc_(alloc) {}
    explicit grow_table(size_type n, const Allocator& alloc = Allocator()) : alloc_(alloc) { reserve(n); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    grow_table(I first, I last, const Allocator& alloc = Allocator()) : grow_table(alloc) { insert(first, last); } // The destructor runs if that throws.
    grow_table(std::initializer_list<value_type> values, const Allocator& alloc = Allocator()) : grow_table(values.begin(), values.end(), alloc) {}
    grow_table(const grow_table& o) : grow_table(o, alloc_traits::select_on_container_copy_construction(o.alloc_)) {}
    grow_table(const grow_table& o, const std::type_identity_t<Allocator>& alloc) : alloc_(alloc) { copy(o); }
    grow_table(grow_table&& o) noexcept : alloc_(std::move(o.alloc_)), state_(std::exchange(o.state_, state())) {}
    ~grow_table() { drop(); }

    grow_table& operator=(const grow_table& o) {
        if (this == std::addressof(o)) return *this;
        drop();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        copy(o);
        return *this;
    }
    grow_table& operator=(grow_table&& o) noexcept(alloc_traits::is_always_equal::value || alloc_traits::propagate_on_container_move_assignment::value) {
        if (this == std::addressof(o)) return *this;
        drop();
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) alloc_ = std::move(o.alloc_);
        if (alloc_ == o.alloc_) state_ = std::exchange(o.state_, state());
        else {
            o.for_each_spot([&](spot from) {
                if constexpr (is_map) put(o.key_at(from), std::move(o.value_at(from)));
                else put(o.key_at(from));
            });
            o.drop();
        }
        return *this;
    }
    grow_table& operator=(std::initializer_list<value_type> values) {
        clear();
        insert(values);
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    size_type size() const noexcept { return state_.size + state_.apart; }
    size_type max_size() const noexcept { return static_cast<size_type>(std::numeric_limits<difference_type>::max()) / (4 * (sizeof(mark) + cell_bytes())); }
    // How many elements fit before the table grows.
    size_type capacity() const noexcept { return std::max(state_.wanted, room()); }

    void reserve(size_type n) {
        if (n <= capacity()) return;
        if (n > max_size()) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        // How a large table is best laid out depends on its keys, so it is only made when there are some.
        if (const shape s = shape_for(n); s.lines < first_ordered || state_.size >= first_look) rebuild(s);
        else state_.wanted = n;
    }
    // Keeps the memory, unless most of it was free. Clearing would then take longer than the loop that filled it.
    void clear() noexcept {
        if (state_.lines > 8 && state_.size < state_.lines) return drop();
        destroy_cells();
        if (state_.limit) for (size_type l = 0; l < state_.lines; ++l) free_all(state_.first + l * stride());
        if (state_.asked) std::memset(state_.asked, 0, 4 * bit_words(state_.lines));
        state_.size = 0;
        state_.apart = false;
    }
    void swap(grow_table& o) noexcept {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(state_, o.state_);
    }
    friend void swap(grow_table& a, grow_table& b) noexcept { a.swap(b); }

    // ------------------------------------------------------- lookup

    bool contains(const Key& k) const noexcept {
        if constexpr (one_word) {
            const mark m = mark_of(k);
            if (m == line::free) [[unlikely]] return state_.apart;
            if (state_.asked && !may_have(state_, words_of(k))) return false;
            for (std::byte* at = home(k);; at = after(at)) {
                // Whether the line is full is easy to guess, and whether it has the key is not. So only the former is a branch.
                const unsigned found = match(at, m);
                if (!full(at)) [[likely]] return found != 0;
                if (found) return true;
            }
        } else return static_cast<bool>(search(k));
    }
    size_type count(const Key& k) const noexcept { return contains(k); }
    iterator find(const Key& k) noexcept { return iterator(this, search(k), k); }
    const_iterator find(const Key& k) const noexcept { return const_iterator(this, search(k), k); }
    // The value, or nothing. Like a pointer without ++, and good until the next insertion.
    found<mapped> get(const Key& k) noexcept requires is_map { return value_or_nothing(search(k)); }
    found<const mapped> get(const Key& k) const noexcept requires is_map { return value_or_nothing(search(k)); }
    mapped& at(const Key& k) requires is_map { return value_at(existing(search(k))); }
    const mapped& at(const Key& k) const requires is_map { return value_at(existing(search(k))); }
    mapped& operator[](const Key& k) requires is_map { return value_at(put(k).where); }

    iterator begin() noexcept { return iterator(this, first()); }
    const_iterator begin() const noexcept { return const_iterator(this, first()); }
    const_iterator cbegin() const noexcept { return begin(); }
    iterator end() noexcept { return iterator(); }
    const_iterator end() const noexcept { return const_iterator(); }
    const_iterator cend() const noexcept { return end(); }

    // f(key) for a set, f(key, value) for a map. If f returns a bool, false stops the loop. f must not insert.
    template<class F>
    void for_each(F f) const { for_each_spot([&](spot at) { return call(f, *this, at); }); }
    template<class F> requires is_map
    void for_each(F f) { for_each_spot([&](spot at) { return call(f, *this, at); }); }

    // ---------------------------------------------------- insertion

    std::pair<iterator, bool> insert(const value_type& v) {
        if constexpr (is_map) return result(put(v.first, v.second), v.first);
        else return result(put(v), v);
    }
    std::pair<iterator, bool> insert(value_type&& v) {
        if constexpr (is_map) return result(put(v.first, std::move(v.second)), v.first);
        else return result(put(v), v);
    }
    template<class P> requires (is_map && std::is_constructible_v<std::pair<Key, mapped>, P &&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    std::pair<iterator, bool> insert(P&& p) {
        std::pair<Key, mapped> v(std::forward<P>(p));
        return result(put(v.first, std::move(v.second)), v.first);
    }
    iterator insert(const const_iterator&, const value_type& v) { return insert(v).first; } // For std::inserter.
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) insert(*first); }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) {
        if constexpr (!is_map) return insert(Key(std::forward<Args>(args)...));
        else if constexpr (hashing::first_of_two<Key, Args...>) return try_emplace(std::forward<Args>(args)...);
        else return insert(std::pair<Key, mapped>(std::forward<Args>(args)...));
    }
    template<class... Args> requires is_map
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return result(put(k, std::forward<Args>(args)...), k); }
    template<class M> requires is_map
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) {
        const placed p = put(k, std::forward<M>(m));
        if (!p.added) value_at(p.where) = std::forward<M>(m);
        return result(p, k);
    }

    friend bool operator==(const grow_table& a, const grow_table& b) {
        if (a.size() != b.size()) return false;
        bool same = true;
        a.for_each_spot([&](spot at) {
            const spot other = b.search(a.key_at(at));
            if (!other) same = false;
            else if constexpr (is_map) same = a.value_at(at) == b.value_at(other);
            return same;
        });
        return same;
    }

private:
    struct state {
        std::byte* first = const_cast<std::byte*>(reinterpret_cast<const std::byte*>(&nowhere<line>));
        std::uint32_t* asked = nullptr;              // Of a large table: bits for keys that may be there.
        std::uint64_t factor = 0, second_factor = 0; // The second is for the second word of long keys.
        std::uint8_t shift = 63;                     // 64 - log2(lines), and 63 for one line, whose factors are 0.
        bool apart = false;                          // Whether there is the key that looks like a free cell.
        std::uint8_t tries = 0;                      // How often this size has had to change its factor.
        std::size_t lines = 1;
        std::size_t size = 0; // Without the one apart.
        std::size_t limit = 0;
        std::size_t wanted = 0; // From reserve().
    };
    // Lines, and for a single line how many cells it has.
    struct shape { std::size_t lines, limit; };

    [[no_unique_address]] Allocator alloc_;
    state state_;

    // ------------------------------------------------------- sizes

    // Hashing fills some lines long before others, and each full one makes searches go on to the next. Keys in their
    // order are spread more evenly. Large tables have bits that mostly prevent it.
    static constexpr std::size_t limit_of(std::size_t lines, bool in_order = false) noexcept { return lines * width / 8 * (width == 16 || in_order || bit_words(lines) ? 6 : 5); }
    static constexpr shape shape_for(std::size_t n) noexcept {
        // The last cell of a lone line stays free, or a search would not end.
        if (n < static_cast<std::size_t>(width)) {
            constexpr auto most = static_cast<std::size_t>(width - 1);
            if (cell_bytes() == 0) return {1, most};
            // Without many small steps if the values are small.
            const std::size_t cheap = 128 / std::max<std::size_t>(1, cell_bytes());
            return {1, n <= 3 && cheap < 7 ? 3 : n <= 7 && (cheap < most || most == 7) ? 7 : most};
        }
        std::size_t lines = 2;
        while (limit_of(lines) < n) lines *= 2;
        return {lines, limit_of(lines)};
    }
    // The cell apart is the last one.
    static constexpr std::size_t before_last(shape s) noexcept { return s.lines == 1 ? 64 + s.limit * cell_bytes() : s.lines * stride(); }
    static constexpr std::size_t before_bits(shape s) noexcept { return (before_last(s) + (one_word ? cell_bytes() : 0) + 63) / 64 * 64; }
    static constexpr std::size_t bytes_of(shape s) noexcept { return before_bits(s) + 4 * bit_words(s.lines); }
    static std::uint32_t* bits_in(std::byte* first, shape s) noexcept { return bit_words(s.lines) ? reinterpret_cast<std::uint32_t*>(first + before_bits(s)) : nullptr; }
    // How many elements fit into the memory there is.
    std::size_t room() const noexcept { return state_.lines == 1 ? state_.limit : limit_of(state_.lines, in_order()); }
    shape current() const noexcept { return {state_.lines, state_.limit}; }

    // ------------------------------------------------------- cells

    static mark* marks(std::byte* at) noexcept { return reinterpret_cast<mark*>(at); }
    static cell* cells(std::byte* at) noexcept { return reinterpret_cast<cell*>(at + 64); }
    static bool full(std::byte* at) noexcept { return marks(at)[width - 1] != line::free; }
    static unsigned filled(std::byte* at) noexcept { return static_cast<unsigned>(std::countr_zero(match(at, line::free) | 1u << width)); }
    static void free_all(std::byte* at) noexcept { std::memcpy(at, &nowhere<line>, 64); }
    std::byte* line_end() const noexcept { return state_.first + state_.lines * stride(); }
    // The only place where i is width.
    spot apart() const noexcept { return {state_.first + before_last(current()) - 64 - width * cell_bytes(), static_cast<unsigned>(width)}; }
    static cell* cell_of(spot s) noexcept { return cells(s.at) + s.i; }
    static Key key_at(spot s) noexcept {
        if constexpr (one_word) return plain::code<Key>::from(s.i == static_cast<unsigned>(width) ? line::free : marks(s.at)[s.i]);
        else return cell_of(s)->key;
    }
    static mapped& value_at(spot s) noexcept requires is_map {
        if constexpr (one_word) return *cell_of(s);
        else return cell_of(s)->value;
    }
    found<mapped> value_or_nothing(spot s) const noexcept requires is_map { return s ? found<mapped>(value_at(s)) : nullptr; }
    static spot existing(spot s) {
        if (!s) ::vibes::detail::fail<std::out_of_range>("vibes: no such key");
        return s;
    }
    template<class F, class Self>
    static decltype(auto) call(F& f, Self& self, spot at) {
        if constexpr (!is_map) return f(self.key_at(at));
        else if constexpr (std::is_const_v<Self>) return f(self.key_at(at), std::as_const(self.value_at(at)));
        else return f(self.key_at(at), self.value_at(at));
    }

    // ----------------------------------------------------- hashing

    static constexpr std::uint64_t golden = 0x9e3779b97f4a7c15, second_golden = 0xd6e8feb86659fd93;
    struct words { std::uint64_t a, b; };
    static words words_of(const Key& k) noexcept {
        if constexpr (one_word) return {plain::code<Key>::number_of(plain::code<Key>::to(k)), 0};
        else {
            const auto j = plain::words_of(k);
            constexpr std::size_t n = sizeof(j.word) / 8;
            std::uint64_t b = n > 1 ? j.word[1] : 0;
            for (std::size_t i = 2; i < n; ++i) b = hashing::mix(b) + j.word[i];
            return {j.word[0], b};
        }
    }
    static mark mark_of(const Key& k) noexcept {
        if constexpr (one_word) return plain::code<Key>::to(k);
        else {
            const words w = words_of(k);
            return static_cast<std::uint32_t>((w.a * 0xbb67ae8584caa73b + w.b * 0x3c6ef372fe94f82b) >> 32) | 1;
        }
    }
    static std::uint64_t product(const state& s, words w) noexcept {
        std::uint64_t h = w.a * s.factor;
        if constexpr (!one_word) h += w.b * s.second_factor;
        return h;
    }
    static std::size_t home_of(const state& s, words w) noexcept { return product(s, w) >> s.shift; }
    std::byte* home(const Key& k) const noexcept { return state_.first + home_of(state_, words_of(k)) * stride(); }

    // The bits of the product after those that pick the line pick one of 32 or 64 bits that belong to it. If that is
    // clear, no key like this has the line as its first, and the line needn't be read. The bits take a 16th to a
    // 48th of the memory, so in a large table they are much closer than the lines.
    static constexpr int bits_each = width == 8 ? 5 : 6;
    static constexpr std::size_t bit_words(std::size_t lines) noexcept {
        return lines * stride() >= VIBES_GROW_BITS_FROM ? lines * width / 8 : 0;
    }
    static bool may_have(const state& s, words w) noexcept {
        const std::uint64_t bit = product(s, w) >> (s.shift - bits_each);
        return s.asked[bit >> 5] >> (bit & 31) & 1;
    }
    static void will_have(const state& s, words w) noexcept {
        const std::uint64_t bit = product(s, w) >> (s.shift - bits_each);
        s.asked[bit >> 5] |= std::uint32_t{1} << (bit & 31);
    }
    std::byte* after(std::byte* at) const noexcept {
        at += stride();
        return at == line_end() ? state_.first : at;
    }

    // ------------------------------------------------------ search

    spot search(const Key& k) const noexcept {
        const mark m = mark_of(k);
        if constexpr (one_word) if (m == line::free) [[unlikely]] return state_.apart ? apart() : spot();
        if (state_.asked && !may_have(state_, words_of(k))) return {};
        for (std::byte* at = home(k);; at = after(at)) {
            if constexpr (one_word) {
                // Which value it is depends on the line, and waiting for that takes long if both are far away.
                if constexpr (is_map && width * sizeof(cell) <= 64) hashing::prefetch(at + 64);
                if (const unsigned found = match(at, m)) [[likely]] return {at, static_cast<unsigned>(std::countr_zero(found))};
            } else {
                for (unsigned found = match(at, m); found; found &= found - 1) {
                    const spot s{at, static_cast<unsigned>(std::countr_zero(found))};
                    if (plain::same(cell_of(s)->key, k)) [[likely]] return s;
                }
            }
            if (!full(at)) [[likely]] return {};
        }
    }

    template<class... Args>
    void make(spot s, const Key& k, Args&&... args) {
        if constexpr (!one_word) alloc_traits::construct(alloc_, cell_of(s), k, std::forward<Args>(args)...);
        else if constexpr (is_map) alloc_traits::construct(alloc_, cell_of(s), std::forward<Args>(args)...);
    }
    template<class... Args>
    placed put(const Key& key, Args&&... args) {
        const Key k = key; // It may be part of an element, which could move.
        const mark m = mark_of(k);
        if constexpr (one_word) if (m == line::free) [[unlikely]] return put_apart(k, std::forward<Args>(args)...);
        std::size_t steps = 0;
        for (std::byte* at = home(k);; at = after(at), ++steps) {
            for (unsigned found = match(at, m); found; found &= found - 1) {
                const spot s{at, static_cast<unsigned>(std::countr_zero(found))};
                if constexpr (one_word) return {s, false};
                else if (plain::same(cell_of(s)->key, k)) [[likely]] return {s, false};
            }
            if (full(at)) [[unlikely]] continue;
            if (state_.size >= state_.limit || steps > far()) [[unlikely]] return {put_grown(k, std::forward<Args>(args)...), true};
            const spot s{at, static_cast<unsigned>(std::countr_zero(match(at, line::free)))};
            make(s, k, std::forward<Args>(args)...);
            marks(at)[s.i] = m;
            if (state_.asked) will_have(state_, words_of(k));
            ++state_.size;
            return {s, true};
        }
    }
    template<class... Args>
    [[gnu::noinline, gnu::cold]] spot put_grown(const Key& k, Args&&... args) {
        // The arguments may refer to elements that are about to move.
        std::conditional_t<is_map, std::optional<mapped>, char> made{};
        if constexpr (is_map) made.emplace(std::forward<Args>(args)...);
        if (state_.size < state_.limit) change_factor();
        else if (state_.wanted > state_.size && (state_.size >= first_look || shape_for(state_.size + 1).lines >= first_ordered)) rebuild(shape_for(state_.wanted));
        else rebuild(shape_for(state_.limit ? 2 * std::max(state_.size, room()) : 1));
        const spot s = vacant(state_, k);
        if constexpr (is_map) make(s, k, std::move(*made));
        else make(s, k);
        marks(s.at)[s.i] = mark_of(k);
        if (state_.asked) will_have(state_, words_of(k));
        ++state_.size;
        return s;
    }
    template<class... Args>
    [[gnu::noinline, gnu::cold]] placed put_apart(const Key& k, Args&&... args) {
        if (state_.apart) return {apart(), false};
        if (!state_.limit) rebuild(shape_for(1));
        make(apart(), k, std::forward<Args>(args)...);
        state_.apart = true;
        return {apart(), true};
    }
    std::pair<iterator, bool> result(placed p, const Key& k) noexcept { return {iterator(this, p.where, k), p.added}; }

    // The first free cell for a key that isn't there.
    static spot vacant(const state& s, const Key& k) noexcept {
        std::byte* at = s.first + home_of(s, words_of(k)) * stride();
        while (full(at)) {
            at += stride();
            if (at == s.first + s.lines * stride()) at = s.first;
        }
        return {at, static_cast<unsigned>(std::countr_zero(match(at, line::free)))};
    }

    // ------------------------------------------------------ growth

    // How many lines a new key may be from its first one. More means that the factor doesn't suit the keys.
    // A hash gets there by chance only in huge tables. After a few tries we take what comes.
    std::size_t far() const noexcept { return state_.tries > 3 ? ~std::size_t{0} : in_order() ? 8 : 64; }
    bool in_order() const noexcept { return state_.factor && !state_.tries && state_.factor != golden; }

    std::byte* allocate(shape s) {
        std::byte* const to = static_cast<std::byte*>(hashing::allocate(alloc_, bytes_of(s), 64));
        for (std::size_t l = 0; l < s.lines; ++l) free_all(to + l * stride());
        if (std::uint32_t* const b = bits_in(to, s)) std::memset(b, 0, 4 * bit_words(s.lines));
        return to;
    }
    void hashed(state& s) const noexcept {
        s.factor = golden;
        s.second_factor = second_golden;
        for (int i = 0; i < s.tries; ++i) {
            s.factor = hashing::mix(s.factor) | 1;
            s.second_factor = hashing::mix(s.second_factor) | 1;
        }
    }

    void rebuild(shape to) {
        static_assert(!is_map || std::is_nothrow_move_constructible_v<mapped>, "Values move when the table grows, and must not throw then. Use vibes::unordered_map if they can.");
        state fresh;
        fresh.lines = to.lines;
        fresh.limit = to.limit;
        if (to.lines > 1) {
            fresh.shift = static_cast<std::uint8_t>(64 - std::countr_zero(to.lines));
            hashed(fresh);
            if (to.lines >= first_ordered) if (const std::uint64_t f = ordered_factor(limit_of(to.lines, true)); f && spreads(f, fresh)) {
                fresh.factor = f;
                fresh.second_factor = 0;
                fresh.limit = limit_of(to.lines, true);
            }
        }
        move_to(fresh);
    }
    void change_factor() {
        state fresh;
        fresh.lines = state_.lines;
        fresh.shift = state_.shift;
        // Iterators see by the limit that elements have moved. If there are too many for hashing, the next insertion
        // makes the table grow.
        fresh.limit = std::min(state_.limit, limit_of(state_.lines)) - 1;
        fresh.tries = in_order() ? 0 : static_cast<std::uint8_t>(state_.tries + 1);
        hashed(fresh);
        move_to(fresh);
    }
    // How many cells of each new line are taken.
    struct counts {
        const Allocator& alloc;
        std::uint8_t few[1024];
        std::uint8_t* of;
        counts(const Allocator& a, std::size_t lines) : alloc(a), of(lines <= sizeof few ? few : static_cast<std::uint8_t*>(hashing::allocate(a, lines, 1))) { std::memset(of, 0, lines); }
        counts(const counts&) = delete;
        ~counts() { if (of != few) hashing::deallocate(alloc, of); }
    };
    void move_to(state& fresh) {
        counts taken(alloc_, fresh.lines);
        fresh.first = allocate({fresh.lines, fresh.limit});
        fresh.asked = bits_in(fresh.first, {fresh.lines, fresh.limit});
        // Which cells are in use is written down for some lines at once, so that no loop has a length that is hard to guess.
        constexpr std::size_t some = 32;
        std::uint16_t used[(some + 1) * width];
        for (std::size_t l = 0; l < state_.lines && state_.size; l += some) {
            std::byte* const part = state_.first + l * stride();
            std::size_t n = 0;
            for (std::size_t i = 0; i < std::min(some, state_.lines - l); ++i) {
                for (std::size_t j = 0; j < static_cast<std::size_t>(width); ++j) used[n + j] = static_cast<std::uint16_t>(i * width + j);
                n += filled(part + i * stride());
            }
            for (std::size_t u = 0; u < n; ++u) {
                const spot from{part + used[u] / width * stride(), used[u] % static_cast<unsigned>(width)};
                const words w = words_of(key_at(from));
                std::size_t h = home_of(fresh, w);
                while (taken.of[h] == width) h = (h + 1) & (fresh.lines - 1);
                const spot to{fresh.first + h * stride(), taken.of[h]++};
                if (fresh.asked) will_have(fresh, w);
                marks(to.at)[to.i] = marks(from.at)[from.i];
                move_cell(to, from);
            }
        }
        fresh.size = state_.size;
        fresh.apart = state_.apart;
        if (state_.wanted > (fresh.lines == 1 ? fresh.limit : limit_of(fresh.lines))) fresh.wanted = state_.wanted;
        const state old = state_;
        if constexpr (one_word && has_cells) if (old.apart) {
            const spot from = apart();
            state_ = fresh;
            move_cell(apart(), from);
        }
        state_ = fresh;
        if (old.limit) hashing::deallocate(alloc_, old.first);
    }
    void move_cell(spot to, spot from) noexcept {
        if constexpr (has_cells) {
            alloc_traits::construct(alloc_, cell_of(to), std::move(*cell_of(from)));
            alloc_traits::destroy(alloc_, cell_of(from));
        }
    }

    // ----------------------------------------- keys in their order

    static constexpr std::size_t first_look = 256; // Elements, before reserve() makes a large table.

    // Smaller tables are close enough whatever the order, and hashing fills their lines more evenly.
    static constexpr std::size_t first_ordered = std::max<std::size_t>(8, 65536 / stride());

    // 2^64 / the span of the keys, guessed from a few, or 0. The outer ones don't count, as programs like to use
    // some special key far from the others.
    std::uint64_t ordered_factor(std::size_t n_later) const noexcept {
        std::int64_t some[64];
        std::size_t n = 0, up = 0, down = 0;
        const std::size_t step = std::max<std::size_t>(1, state_.lines / 64);
        for (std::size_t l = 0; l < state_.lines && n < 64; l += step) {
            std::byte* const at = state_.first + l * stride();
            if (marks(at)[0] == line::free) continue;
            some[n++] = static_cast<std::int64_t>(words_of(key_at({at, 0})).a);
            unsigned last = width - 1;
            while (marks(at)[last] == line::free) --last;
            const auto newer = static_cast<std::int64_t>(words_of(key_at({at, last})).a);
            up += newer > some[n - 1];
            down += newer < some[n - 1];
        }
        if (n < 16) return 0;
        // Lines are filled from the front. If the later keys are neither mostly larger nor mostly smaller than the
        // earlier ones, the program doesn't go through its keys in order, and has nothing to gain.
        if (!in_order() && std::max(up, down) < (up + down) * 3 / 4 + 1) return 0;
        std::sort(some, some + n);
        const std::size_t out = n / 8;
        const double inner = static_cast<double>(static_cast<std::uint64_t>(some[n - 1 - out]) - static_cast<std::uint64_t>(some[out]));
        // If the table is to grow a lot at once, after reserve(), the keys will go on beyond these.
        const double later = std::max(1.0, static_cast<double>(n_later) / static_cast<double>(2 * state_.size));
        const double span = inner * later * static_cast<double>(n - 1) / static_cast<double>(n - 1 - 2 * out);
        if (span < 1) return 0;
        return static_cast<std::uint64_t>(std::min(0x1p64 / span, 0x1p63));
    }
    // Whether the keys in some parts of the new table would mostly be in their first lines.
    bool spreads(std::uint64_t factor, const state& fresh) const {
        // Blocks of 64 lines, one of every 8 if there are that many.
        constexpr std::size_t block = 64;
        const std::size_t part = fresh.lines >= 8 * block ? 8 : 1, all = fresh.lines / part;
        const counts count(alloc_, all);
        for (std::byte* at = state_.first; at != line_end(); at += stride())
            for (unsigned i = 0; i < static_cast<unsigned>(width) && marks(at)[i] != line::free; ++i) {
                const std::size_t h = words_of(key_at({at, i})).a * factor >> fresh.shift;
                if (h / block % part) continue;
                std::uint8_t& c = count.of[h / (block * part) * block + h % block];
                c = static_cast<std::uint8_t>(c + (c != 255));
            }
        std::size_t over = 0, waiting = 0, here = 0;
        bool good = true;
        for (std::size_t l = 0; l < all && good; ++l) {
            if (l % block == 0) waiting = 0;
            const std::size_t now = count.of[l] + waiting;
            here += count.of[l];
            waiting = now > static_cast<std::size_t>(width) ? now - static_cast<std::size_t>(width) : 0;
            over += waiting;
            good = waiting <= 4 * static_cast<std::size_t>(width);
        }
        return good && over <= here / 4 && here;
    }

    // -------------------------------------------------------- rest

    spot first() const noexcept { return on(state_.first); }
    // The first element of this line or a later one.
    spot on(std::byte* at) const noexcept {
        for (; at != line_end(); at += stride()) if (marks(at)[0] != line::free) return {at, 0};
        return state_.apart ? apart() : spot();
    }
    spot next(spot s) const noexcept {
        if (s.i == static_cast<unsigned>(width)) return {};
        if (++s.i < static_cast<unsigned>(width) && marks(s.at)[s.i] != line::free) [[likely]] return s;
        return on(s.at + stride());
    }
    template<class F>
    void for_each_spot(F f) const {
        const auto go_on = [&](spot s) {
            if constexpr (std::is_same_v<decltype(f(s)), bool>) return f(s);
            else return f(s), true;
        };
        if (state_.size) for (std::byte *at = state_.first, *const last = line_end(); at != last; at += stride())
            for (unsigned i = 0; i < static_cast<unsigned>(width) && marks(at)[i] != line::free; ++i)
                if (!go_on({at, i})) return;
        if (state_.apart) go_on(apart());
    }
    void destroy_cells() noexcept {
        if constexpr (has_cells && !std::is_trivially_destructible_v<cell>) for_each_spot([&](spot s) { alloc_traits::destroy(alloc_, cell_of(s)); });
    }
    void drop() noexcept {
        destroy_cells();
        if (state_.limit) hashing::deallocate(alloc_, state_.first);
        state_ = state();
    }
    // Into an empty table without memory. Every element keeps its place.
    void copy(const grow_table& o) {
        if (o.empty()) return;
        const shape s = o.current();
        state fresh = o.state_;
        fresh.first = static_cast<std::byte*>(hashing::allocate(alloc_, bytes_of(s), 64));
        fresh.asked = bits_in(fresh.first, s);
        if constexpr (!has_cells || std::is_trivially_copyable_v<cell>) std::memcpy(static_cast<void*>(fresh.first), o.state_.first, bytes_of(s));
        else {
            for (std::size_t l = 0; l < s.lines; ++l) free_all(fresh.first + l * stride());
            if (fresh.asked) std::memcpy(fresh.asked, o.state_.asked, 4 * bit_words(s.lines));
            fresh.size = 0;
            fresh.apart = false;
            state_ = fresh; // From here on the destructor, or drop(), frees what is there.
            VIBES_TRY {
                o.for_each_spot([&](spot from) {
                    const spot to{state_.first + (from.at - o.state_.first), from.i};
                    alloc_traits::construct(alloc_, cell_of(to), std::as_const(*cell_of(from)));
                    if (from.i == static_cast<unsigned>(width)) state_.apart = true;
                    else {
                        marks(to.at)[to.i] = marks(from.at)[from.i];
                        ++state_.size;
                    }
                });
            } VIBES_CATCH(...) {
                drop();
                VIBES_THROW_AGAIN;
            }
            return;
        }
        state_ = fresh;
    }
};

// Points at a cell, and holds a copy of the key. The table does nothing for it. That the table has grown shows in
// its limit, and only then the iterator looks its key up again.
template<class Table, bool Const>
class grow_iterator {
    static constexpr bool is_map = Table::is_map;
    using key_type = typename Table::key_type;
    using mapped = std::conditional_t<Const, const typename Table::mapped, typename Table::mapped>;
    using spot = typename Table::spot;

public:
    using iterator_category = std::input_iterator_tag; // *it gives a key itself, or a pair with one, and no reference.
    using iterator_concept = std::forward_iterator_tag;
    using value_type = typename Table::value_type;
    using difference_type = std::ptrdiff_t;
    using reference = typename std::conditional_t<is_map, std::type_identity<std::pair<const key_type, mapped&>>, std::type_identity<key_type>>::type;
    struct pointer {
        reference value;
        const reference* operator->() const noexcept { return std::addressof(value); }
    };

    grow_iterator() = default;
    template<bool C> requires (Const && !C)
    grow_iterator(const grow_iterator<Table, C>& o) noexcept : table_(o.table_), at_(o.at_), seen_(o.seen_), key_(o.key_) {}

    reference operator*() const noexcept {
        if constexpr (!is_map) return key_;
        else return reference(key_, Table::value_at(place()));
    }
    pointer operator->() const noexcept { return {**this}; }

    // After an insertion that made the table grow, this goes on from the new place of the element. So a loop that
    // inserts may skip or repeat elements.
    grow_iterator& operator++() noexcept { return *this = grow_iterator(table_, table_->next(place())); }
    grow_iterator operator++(int) noexcept { grow_iterator old = *this; ++*this; return old; }

    template<bool C>
    friend bool operator==(const grow_iterator& a, const grow_iterator<Table, C>& b) noexcept {
        if (!a.at_ || !b.at_) return !a.at_ == !b.at_;
        return plain::same(a.key_, b.key_);
    }

private:
    template<class, class, class> friend class grow_table;
    template<class, bool> friend class grow_iterator;

    grow_iterator(const Table* t, spot s) noexcept : table_(t), at_(s), seen_(t->state_.limit), key_(s ? Table::key_at(s) : plain::some_key<key_type>()) {}
    grow_iterator(const Table* t, spot s, const key_type& k) noexcept : table_(t), at_(s), seen_(t->state_.limit), key_(k) {}
    spot place() const noexcept {
        if (seen_ == table_->state_.limit) [[likely]] return at_;
        return moved(table_, key_);
    }
    [[gnu::noinline, gnu::cold]] static spot moved(const Table* t, key_type k) noexcept { return t->search(k); }

    const Table* table_ = nullptr;
    spot at_;
    std::size_t seen_ = 0;
    key_type key_ = plain::some_key<key_type>();
};

} // namespace vibes::detail::growing
