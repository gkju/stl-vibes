#pragma once

#include "failure.hpp"
#include "hash_table.hpp"

#include <limits>
#include <memory>
#include <stdexcept>

// The hash table under the fast unordered containers.
//
// It is a set of segments, each a small open-addressing table. The top bits of a
// 32-bit part of the hash pick the segment through a directory, and the low bits
// pick a home group inside it. A segment that is full splits in two and leaves
// the others alone, so growth never copies the whole table at once, and the
// memory in use never doubles. A small table is a single segment that doubles.
// This is extendible hashing (Fagin, Nievergelt, Pippenger and Strong, 1979),
// with small tables in place of its buckets.
//
// Every group starts with one 64-byte line that is compared all at once:
//   line_of_keys     7 or 14 whole integer keys.
//   line_of_tags     16 bits of each of 28 hashes.
//   line_of_numbers  32 bits of each of 7 hashes, and the numbers of 7 elements
//                    that are stored elsewhere.
//
// A key whose home group is full goes to a later group of the probe sequence.
// Each full group on its way counts it, in one of 12 or 16 counters picked by the
// hash. A search stops at the first group whose counter for its key is zero.
// Erasing the key takes it out of the counts again, so erasures leave no marks
// behind, and the table never has to be rebuilt because of them.
namespace vibes::detail::hashing {

// Segments double up to about this size, and then split. Larger ones make a
// search a little faster, because more tables have only one, and the longest
// insertion longer.
#ifndef VIBES_SEGMENT_BYTES
#define VIBES_SEGMENT_BYTES (1 << 20)
#endif

// ------------------------------------------------------------------- lines

// The last 8 bytes of a line. The low bits tell which cells are in use, and the
// rest is counters.
template<unsigned Width>
struct line_marks {
    static constexpr unsigned width = Width;
    static constexpr unsigned all = (1u << Width) - 1;

    static std::uint64_t& marks(std::byte* g) noexcept { return reinterpret_cast<std::uint64_t*>(g)[7]; }
    static void clear(std::byte* g) noexcept { marks(g) = 0; }
    static unsigned used(std::byte* g) noexcept { return static_cast<unsigned>(marks(g)) & all; }
    static void use(std::byte* g, unsigned i) noexcept { marks(g) |= std::uint64_t{1} << i; }
    static void unuse(std::byte* g, unsigned i) noexcept { marks(g) &= ~(std::uint64_t{1} << i); }

    // How many keys like this one went on to a later group.
    static unsigned counter(std::byte* g, std::uint64_t h) noexcept { return static_cast<unsigned>(marks(g) >> place(h)) & most; }
    static bool passed(std::byte* g, std::uint64_t h) noexcept {
#if defined(__clang__)
        // Otherwise Clang takes these 8 bytes out of the vector that has the line, which is slower than a load.
        __asm__("" : "+r"(g));
#endif
        return counter(g, h) != 0;
    }
    // A counter that is full stays full. That costs a few searches a step more.
    static void count(std::byte* g, std::uint64_t h) noexcept {
        if (counter(g, h) != most) marks(g) += std::uint64_t{1} << place(h);
    }
    static void uncount(std::byte* g, std::uint64_t h) noexcept {
        if (counter(g, h) != most) marks(g) -= std::uint64_t{1} << place(h);
    }
    static constexpr unsigned most = 7;

private:
    static constexpr unsigned kinds = Width <= 16 ? 16 : 12;
    static_assert(Width + 3 * kinds <= 64);
    static unsigned place(std::uint64_t h) noexcept {
        const unsigned part = static_cast<unsigned>(h) >> 14;
        return 64 - 3 * kinds + 3 * (kinds == 16 ? part & 15 : (part & 255) * kinds / 256);
    }
};

template<class Cell>
struct cell_size { static constexpr std::size_t value = sizeof(Cell); };
template<>
struct cell_size<void> { static constexpr std::size_t value = 0; };

template<class Key, class Cell>
struct line_of_keys : line_marks<56 / sizeof(Key)> {
    static constexpr bool has_keys = true;
    using cell = Cell;
    static constexpr std::size_t cells_at = 64;

    static Key* keys(std::byte* g) noexcept { return reinterpret_cast<Key*>(g); }
    static unsigned match(std::byte* g, std::uint64_t, const Key& k) noexcept {
#if VIBES_HASH_AVX512
        // Bits between the cells and bit 16 start clear and are never set.
        // The comparison has at most 16 bits, so it cannot see a counter.
        const __m512i line = _mm512_load_si512(g);
        if constexpr (sizeof(Key) == 4) return _mm512_cmpeq_epi32_mask(line, _mm512_set1_epi32(std::bit_cast<int>(k))) & static_cast<unsigned>(line_of_keys::marks(g));
        else return _mm512_cmpeq_epi64_mask(line, _mm512_set1_epi64(std::bit_cast<long long>(k))) & static_cast<unsigned>(line_of_keys::marks(g));
#else
        unsigned m = 0;
        for (unsigned i = 0; i < line_of_keys::width; ++i) m |= static_cast<unsigned>(keys(g)[i] == k) << i;
        return m & line_of_keys::used(g);
#endif
    }
    static void set(std::byte* g, unsigned i, std::uint64_t, const Key& k) noexcept { ::new (static_cast<void*>(keys(g) + i)) Key(k); }
    static void copy(std::byte* to, unsigned j, std::byte* from, unsigned i) noexcept { ::new (static_cast<void*>(keys(to) + j)) Key(keys(from)[i]); }
};

template<class Cell>
struct line_of_tags : line_marks<28> {
    static constexpr bool has_keys = false;
    using cell = Cell;
    static constexpr std::size_t cells_at = 64;

    static std::uint16_t* tags(std::byte* g) noexcept { return reinterpret_cast<std::uint16_t*>(g); }
    template<class Key>
    static unsigned match(std::byte* g, std::uint64_t h, const Key&) noexcept {
        const auto tag = static_cast<std::uint16_t>(h >> 48);
#if VIBES_HASH_AVX512
        return _mm512_cmpeq_epi16_mask(_mm512_load_si512(g), _mm512_set1_epi16(static_cast<short>(tag))) & used(g);
#elif VIBES_HASH_SSE2
        const auto* v = reinterpret_cast<const __m128i*>(g);
        const __m128i t = _mm_set1_epi16(static_cast<short>(tag));
        const auto two = [&](int i) {
            return static_cast<unsigned>(_mm_movemask_epi8(_mm_packs_epi16(_mm_cmpeq_epi16(_mm_load_si128(v + i), t), _mm_cmpeq_epi16(_mm_load_si128(v + i + 1), t))));
        };
        return (two(0) | two(2) << 16) & used(g);
#else
        unsigned m = 0;
        for (unsigned i = 0; i < width; ++i) m |= static_cast<unsigned>(tags(g)[i] == tag) << i;
        return m & used(g);
#endif
    }
    template<class Key>
    static void set(std::byte* g, unsigned i, std::uint64_t h, const Key&) noexcept { tags(g)[i] = static_cast<std::uint16_t>(h >> 48); }
    static void copy(std::byte* to, unsigned j, std::byte* from, unsigned i) noexcept { tags(to)[j] = tags(from)[i]; }
};

struct line_of_numbers : line_marks<7> {
    static constexpr bool has_keys = false;
    using cell = std::uint32_t;
    static constexpr std::size_t cells_at = 28;

    static std::uint32_t* hashes(std::byte* g) noexcept { return reinterpret_cast<std::uint32_t*>(g); }
    template<class Key>
    static unsigned match(std::byte* g, std::uint64_t h, const Key&) noexcept {
        const auto part = static_cast<std::uint32_t>(h);
#if VIBES_HASH_AVX512
        // Bit 7 stays clear and the counters start at bit 16.
        return _mm256_cmpeq_epi32_mask(_mm256_load_si256(reinterpret_cast<const __m256i*>(g)), _mm256_set1_epi32(static_cast<int>(part))) & static_cast<unsigned>(marks(g));
#else
        unsigned m = 0;
        for (unsigned i = 0; i < width; ++i) m |= static_cast<unsigned>(hashes(g)[i] == part) << i;
        return m & used(g);
#endif
    }
    template<class Key>
    static void set(std::byte* g, unsigned i, std::uint64_t h, const Key&) noexcept { hashes(g)[i] = static_cast<std::uint32_t>(h); }
    static void copy(std::byte* to, unsigned j, std::byte* from, unsigned i) noexcept { hashes(to)[j] = hashes(from)[i]; }
};

// ---------------------------------------------------------------- segments

// In front of the groups of a segment.
struct alignas(16) segment_head { std::uint32_t size, limit, depth; };
// What a table without memory points at: a group with nothing in it and no room.
struct alignas(64) no_segment { std::byte pad[64 - sizeof(segment_head)]; segment_head head; std::byte group[64]; };
inline constexpr no_segment nowhere{};

// Finds, places and removes cells. The container on top constructs and destroys
// what is in them, and says how to hash a cell again. Growth moves cells, which
// must not throw.
template<class Line>
class segments {
public:
    using line = Line;
    using cell = typename Line::cell;
    static constexpr unsigned width = Line::width;
    static constexpr std::size_t cell_bytes = cell_size<cell>::value;
    static constexpr std::size_t stride = (Line::cells_at + width * cell_bytes + 63) / 64 * 64;
    static constexpr int shift = std::bit_width(width - 1u);

    // One cell. It is good until the next growth.
    struct spot {
        std::byte* g = nullptr;
        unsigned i = 0;
        explicit operator bool() const noexcept { return g != nullptr; }
    };
    static cell* cell_at(spot at) noexcept requires (cell_bytes != 0) { return reinterpret_cast<cell*>(at.g + Line::cells_at) + at.i; }

private:
    static_assert(alignof(std::conditional_t<cell_bytes != 0, std::add_lvalue_reference_t<cell>, char>) <= 64);

    std::byte* one_ = const_cast<std::byte*>(nowhere.group); // The only segment, or the first.
    std::byte** dir_ = nullptr;                              // 2^depth_ segments, if there are several.
    std::size_t mask_ = 0;                                   // Groups in each segment - 1.
    std::size_t size_ = 0;
    unsigned depth_ = 0;
    unsigned down_ = 32;                                     // 32 - depth_.

    friend struct inspect;

    static segment_head& head(std::byte* s) noexcept { return reinterpret_cast<segment_head*>(s)[-1]; }
    static std::size_t home(std::uint64_t h, std::size_t mask) noexcept { return static_cast<std::size_t>(h) & mask; }
    std::size_t slot(std::uint64_t h) const noexcept { return std::size_t{static_cast<std::uint32_t>(h)} >> down_; }
    void set_depth(unsigned d) noexcept { depth_ = d, down_ = 32 - d; }
    std::byte* segment(std::uint64_t h) const noexcept {
        // Always easy to guess. Without the hint, Clang computes both and loads what a conditional move picks,
        // and then everything waits for that load.
        if (!depth_) [[likely]] return one_;
        return dir_[slot(h)];
    }
    std::byte* segment_in(std::size_t slot) const noexcept { return depth_ ? dir_[slot] : one_; }
    // The directory slot of a group number. The number of groups in a segment is a power of two.
    std::size_t slot_of(std::size_t group) const noexcept { return group >> std::bit_width(mask_); }
    // The number of directory slots that share the segment.
    std::size_t span(std::byte* s) const noexcept { return std::size_t{1} << (depth_ - head(s).depth); }

    // -------------------------------------------------------- sizes

    // Four, because elements move at the next one, and a table with so few costs hardly more than its line.
    static constexpr std::size_t few = Line::has_keys ? 3 : 4;
    // A lone group may have room for only some of its cells. Free cells are
    // taken from the front, so the missing ones are never reached.
    static constexpr std::size_t room(std::size_t n) noexcept {
        // Whole-key sets and lines of numbers already pay for every slot.
        if constexpr (Line::cells_at + width * cell_bytes <= 64) return width;
        return n <= few ? few : n <= 7 ? 7 : n <= 14 && width > 15 ? 14 : width;
    }
    // One group may fill up completely. More groups stay at most 7/8 full, or 3/4 if the line has 7 whole keys.
    // Groups that small overflow more often, and it is searches that end nowhere that then take longer.
    static constexpr bool keys_of_8 = width == 7 && Line::has_keys;
    static constexpr std::size_t limit_of(std::size_t groups) noexcept { return groups == 1 ? width : groups * width - groups * width / (keys_of_8 ? 4 : 8); }
    static constexpr std::size_t groups_for(std::size_t n) noexcept {
        std::size_t groups = std::bit_ceil(n / width + (n % width != 0));
        while (limit_of(groups) < n) groups *= 2;
        return groups;
    }
    // Segments for n cells, as a power of two. A few cells are left free, for segments that get more than others.
    static constexpr unsigned depth_for(std::size_t n, std::size_t limit) noexcept {
        return static_cast<unsigned>(std::countr_zero(std::bit_ceil(n / (limit - limit / 16) + 1)));
    }
    static constexpr std::size_t most_groups = std::max<std::size_t>(1, std::bit_floor(VIBES_SEGMENT_BYTES / stride));
    static constexpr std::size_t bytes(std::size_t groups, std::size_t limit) noexcept {
        return groups > 1 ? groups * stride : std::max<std::size_t>(64, Line::cells_at + limit * cell_bytes);
    }

    // ------------------------------------------------------- memory

    template<class A>
    static std::byte* create(const A& alloc, std::size_t groups, std::size_t limit, unsigned depth) {
        std::byte* s = static_cast<std::byte*>(hashing::allocate(alloc, 64 + bytes(groups, limit), 64)) + 64;
        ::new (static_cast<void*>(&head(s))) segment_head{0, static_cast<std::uint32_t>(limit), depth};
        for (std::size_t g = 0; g < groups; ++g) Line::clear(s + g * stride);
        return s;
    }
    template<class A>
    static void drop(const A& alloc, std::byte* s) noexcept { hashing::deallocate(alloc, s - 64); }
    template<class A>
    [[gnu::noinline]] void release_directory(const A& alloc, std::byte** dir, std::size_t slots) const noexcept {
        for (std::size_t i = 0; i < slots;) {
            auto* const s = dir[i];
            i += span(s);
            drop(alloc, s);
        }
        hashing::deallocate(alloc, dir);
    }
    template<class A>
    static std::byte** create_directory(const A& alloc, unsigned depth) {
        return static_cast<std::byte**>(hashing::allocate(alloc, sizeof(std::byte*) << depth, alignof(std::byte*)));
    }

    // Lends out memory for as long as something may still throw.
    template<class A>
    struct lender {
        const A& alloc;
        std::byte* s = nullptr;
        std::byte** dir = nullptr;
        ~lender() {
            if (s) drop(alloc, s);
            if (dir) hashing::deallocate(alloc, dir);
        }
    };

    // Frees a table that was not put to use, or the old one after a swap.
    template<class A>
    struct owner {
        segments& table;
        const A& alloc;
        ~owner() { table.release(alloc); }
    };

    // ------------------------------------------------------- cells

    static spot place(std::byte* s, std::size_t mask, std::uint64_t h) noexcept {
        std::size_t g = home(h, mask);
        for (std::size_t step = 0;;) {
            std::byte* const at = s + g * stride;
            auto& marks = Line::marks(at);
            const unsigned free = ~static_cast<unsigned>(marks) & Line::all;
            if (free) [[likely]] {
                const auto i = static_cast<unsigned>(std::countr_zero(free));
                // The first zero is a cell bit. Carry stops before any counters.
                marks |= marks + 1;
                ++head(s).size;
                return {at, i};
            }
            Line::count(at, h);
            g = (g + ++step) & mask;
        }
    }
    // The cell that place() will take. Nothing changes yet.
    static spot vacant(std::byte* s, std::size_t mask, std::uint64_t h) noexcept {
        std::size_t g = home(h, mask);
        for (std::size_t step = 0;; g = (g + ++step) & mask)
            if (const unsigned m = ~Line::used(s + g * stride) & Line::all) [[likely]] return spot{s + g * stride, static_cast<unsigned>(std::countr_zero(m))};
    }
    static void take_out(std::byte* s, std::size_t mask, std::uint64_t h, spot at) noexcept {
        Line::unuse(at.g, at.i);
        --head(s).size;
        std::size_t g = home(h, mask);
        for (std::size_t step = 0; s + g * stride != at.g; g = (g + ++step) & mask) Line::uncount(s + g * stride, h);
    }
    static void relocate(spot to, spot from) noexcept {
        Line::copy(to.g, to.i, from.g, from.i);
        if constexpr (cell_bytes != 0) {
            cell* const c = cell_at(from);
            ::new (static_cast<void*>(cell_at(to))) cell(std::move(*c));
            c->~cell();
        }
    }
    // f(spot, group number) for every cell of a segment. f may remove the cell.
    template<class F>
    void each_in(std::byte* s, F f) const {
        for (std::size_t g = 0; g <= mask_; ++g)
            for (unsigned m = Line::used(s + g * stride); m; m &= m - 1) f(spot{s + g * stride, static_cast<unsigned>(std::countr_zero(m))}, g);
    }

    // ------------------------------------------------------ growth

    template<class A>
    void create_all(const A& alloc, std::size_t groups, std::size_t limit, unsigned depth) {
        lender<A> l{alloc};
        if (depth) l.dir = create_directory(alloc, depth);
        std::size_t done = 0;
        VIBES_TRY {
            for (; done < std::size_t{1} << depth; ++done) {
                std::byte* s = create(alloc, groups, limit, depth);
                if (depth) l.dir[done] = s;
                else one_ = s;
            }
        } VIBES_CATCH(...) {
            while (done) drop(alloc, l.dir[--done]);
            VIBES_THROW_AGAIN;
        }
        if (depth) one_ = l.dir[0];
        dir_ = std::exchange(l.dir, nullptr);
        mask_ = groups - 1;
        set_depth(depth);
    }
    // The low halves of all hashes in the order of for_each, if hashing may throw. It then does so before
    // anything has changed.
    template<class A, class HashOf>
    struct early_hashes {
        static constexpr bool needed = !noexcept(std::declval<HashOf&>()(spot()));
        const A& alloc;
        HashOf& hash_of;
        std::uint32_t* part = nullptr;

        template<class Each>
        early_hashes(const A& a, HashOf& f, std::size_t n, Each each) : alloc(a), hash_of(f) {
            if constexpr (needed) {
                part = static_cast<std::uint32_t*>(hashing::allocate(alloc, n * sizeof(std::uint32_t), alignof(std::uint32_t)));
                struct undo {
                    early_hashes* self;
                    ~undo() { if (self) hashing::deallocate(self->alloc, self->part); }
                } guard{this};
                std::size_t i = 0;
                each([&](spot at) { part[i++] = static_cast<std::uint32_t>(hash_of(at)); });
                guard.self = nullptr;
            }
        }
        early_hashes(const early_hashes&) = delete;
        ~early_hashes() { if (part) hashing::deallocate(alloc, part); }
        std::uint64_t operator()(spot at, [[maybe_unused]] std::size_t i) const noexcept {
            if constexpr (needed) return part[i];
            else return hash_of(at);
        }
    };

    // Moves everything to a new table, and puts that in the place of this one.
    template<class A, class HashOf>
    void rebuild(const A& alloc, std::size_t groups, std::size_t limit, unsigned depth, HashOf hash_of) {
        const early_hashes<A, HashOf> hash(alloc, hash_of, size_, [&](auto f) { for_each(f); });
        segments fresh;
        const owner<A> guard{fresh, alloc};
        // Many equal hashes may put more than its share in one segment. Fewer and larger ones then take the
        // same memory.
        while ((depth ? most_in_one(alloc, depth, hash) : size_) > limit) {
            groups *= 2;
            limit = limit_of(groups);
            if (depth) --depth;
        }
        fresh.create_all(alloc, groups, limit, depth);
        std::size_t i = 0;
        for_each([&](spot from) {
            const std::uint64_t h = hash(from, i++);
            relocate(place(fresh.segment(h), fresh.mask_, h), from);
        });
        fresh.size_ = size_;
        std::swap(*this, fresh);
    }
    template<class A, class Hash>
    std::size_t most_in_one(const A& alloc, unsigned depth, const Hash& hash) const {
        const std::size_t n = std::size_t{1} << depth;
        auto* counts = static_cast<std::uint32_t*>(hashing::allocate(alloc, n * sizeof(std::uint32_t), alignof(std::uint32_t)));
        std::fill_n(counts, n, 0);
        std::size_t i = 0;
        for_each([&](spot at) { ++counts[std::uint64_t{static_cast<std::uint32_t>(hash(at, i++))} << depth >> 32]; });
        const std::uint32_t most = *std::max_element(counts, counts + n);
        hashing::deallocate(alloc, counts);
        return most;
    }

    // Room for a list of cells that are not in their home group.
    template<class A>
    struct displaced {
        struct entry { std::uint32_t g, i, hash; };
        const A& alloc;
        entry* list;
        displaced(const A& a, std::size_t n) : alloc(a), list(static_cast<entry*>(hashing::allocate(a, n * sizeof(entry), alignof(entry)))) {}
        displaced(const displaced&) = delete;
        ~displaced() { hashing::deallocate(alloc, list); }
    };

    // Moves the cells whose next bit is set to a new segment.
    template<class A, class HashOf>
    void split(const A& alloc, std::uint64_t any, HashOf hash_of) {
        std::byte* const s = segment(any);
        const unsigned depth = head(s).depth;
        lender<A> l{alloc};
        const early_hashes<A, HashOf> hash(alloc, hash_of, head(s).size, [&](auto f) { each_in(s, [&](spot at, std::size_t) { f(at); }); });
        if (depth == depth_) {
            l.dir = create_directory(alloc, depth_ + 1);
            for (std::size_t i = 0; i < std::size_t{1} << depth_; ++i) l.dir[2 * i] = l.dir[2 * i + 1] = segment_in(i);
        }
        // More than this many are away from home only if many hashes are equal.
        const std::size_t most_away = head(s).size / 4 + 1;
        const displaced<A> away(alloc, most_away);
        std::byte* const t = create(alloc, mask_ + 1, limit_of(mask_ + 1), depth + 1);

        // Nothing below throws.
        if (l.dir) {
            std::swap(dir_, l.dir); // The old one is freed on the way out.
            set_depth(depth_ + 1);
        }
        head(s).depth = depth + 1;
        const std::size_t shared = span(s) * 2, first = slot(any) / shared * shared;
        for (std::size_t i = first + shared / 2; i < first + shared; ++i) dir_[i] = t;

        const std::uint32_t bit = std::uint32_t{1} << (31 - depth);
        std::size_t n = 0, seen = 0;
        each_in(s, [&](spot at, std::size_t g) {
            const std::uint64_t h = hash(at, seen++);
            if (h & bit) {
                relocate(place(t, mask_, h), at);
                take_out(s, mask_, h, at);
            } else if (home(h, mask_) != g && n < most_away) {
                away.list[n++] = {static_cast<std::uint32_t>(g), at.i, static_cast<std::uint32_t>(h)};
            }
        });
        // There is room now, so bring back the cells that had to go elsewhere. Searches that
        // go on to a second group are the slow ones.
        while (n--) {
            const std::uint64_t h = away.list[n].hash;
            const spot from{s + away.list[n].g * stride, away.list[n].i};
            std::size_t g = home(h, mask_);
            for (std::size_t step = 0; s + g * stride != from.g; g = (g + ++step) & mask_)
                if (Line::used(s + g * stride) != Line::all) {
                    relocate(place(s, mask_, h), from);
                    take_out(s, mask_, h, from);
                    break;
                }
        }
    }

public:
    std::size_t size() const noexcept { return size_; }
    std::size_t groups() const noexcept { return (mask_ + 1) << depth_; }
    // Not by the address of nowhere: a program and its plugins can each have their own.
    bool allocated() const noexcept { return head(one_).limit != 0; }
    bool lone_segment() const noexcept { return depth_ == 0; }
    // About how many cells fit before a segment has to grow.
    std::size_t limit() const noexcept {
        if (!depth_) return head(one_).limit;
        std::size_t n = 0;
        each_segment([&](std::byte* s) { n += head(s).limit; });
        return n;
    }

    // f(segment) for each segment once.
    template<class F>
    void each_segment(F f) const {
        for (std::size_t i = 0; i < std::size_t{1} << depth_;) {
            std::byte* const s = segment_in(i);
            i += span(s); // f may free the segment.
            f(s);
        }
    }

    template<class A>
    void release(const A& alloc) noexcept {
        if (dir_) [[unlikely]] release_directory(alloc, dir_, std::size_t{1} << depth_);
        else if (allocated()) drop(alloc, one_);
        *this = segments();
    }
    void forget_all() noexcept { // Every cell is free again. The memory stays.
        if (!allocated()) return;
        each_segment([&](std::byte* s) {
            head(s).size = 0;
            for (std::size_t g = 0; g <= mask_; ++g) Line::clear(s + g * stride);
        });
        size_ = 0;
    }
    enum class reuse { none, prefix, whole };

    reuse space_for(const segments& o) const noexcept {
        if (!o.size_ || mask_ != o.mask_ || depth_ != o.depth_) return reuse::none;
        if (!depth_) {
            if (mask_) return reuse::whole;
            // A lone group may be short. Equal occupied prefixes fit even
            // when the groups have different amounts of room left.
            const unsigned used = Line::used(one_);
            if (used == Line::used(o.one_) && std::has_single_bit(used + 1))
                return reuse::prefix;
            return head(one_).limit == head(o.one_).limit ? reuse::whole : reuse::none;
        }
        // Each segment must cover the same run of directory slots.
        for (std::size_t i = 0; i < std::size_t{1} << depth_; i += span(dir_[i]))
            if (head(dir_[i]).depth != head(o.dir_[i]).depth) return reuse::none;
        return reuse::whole;
    }
    void copy_over(const segments& o, reuse how) {
        if (how == reuse::prefix) {
            if constexpr (copies_bytes) std::memcpy(one_, o.one_, bytes(1, size_));
            else copy_prefix(o);
            return;
        }
        each_pair(o, [&](std::byte* to, std::byte* from) {
            if constexpr (cell_bytes && !std::is_trivially_destructible_v<cell>)
                each_in(to, [](spot at, std::size_t) { std::destroy_at(cell_at(at)); });
            head(to).size = head(from).size;
            copy_lines(to, from, bytes(mask_ + 1, head(from).limit));
        });
        copy_cells<false>(o);
    }
    // Into an empty table without memory. A moved cell in o must still be destroyed.
    template<bool Move, class A>
    void copy_all(const A& alloc, const segments& o) {
        if (!o.size_) return;
        const std::size_t groups = o.mask_ + 1;
        if (!o.depth_) {
            one_ = copy_segment(alloc, o.one_, groups);
        } else copy_directory(alloc, o, groups);
        mask_ = o.mask_;
        set_depth(o.depth_);
        VIBES_TRY {
            copy_cells<Move>(o);
        } VIBES_CATCH(...) {
            release(alloc);
            VIBES_THROW_AGAIN;
        }
    }

    // The directory can have 2^31 slots, as only 32 bits of a hash are for it. Nobody may ask for more than half of that.
    static constexpr std::size_t most_cells = static_cast<std::size_t>(std::min<std::uint64_t>(std::uint64_t{limit_of(most_groups) - limit_of(most_groups) / 16} << 30, std::numeric_limits<std::size_t>::max() / 2));

    // Room for n cells. With several segments, that is only very likely: chance
    // may put more than its share into one of them.
    template<class A, class HashOf>
    void rebuild_for(const A& alloc, std::size_t n, HashOf hash_of) {
        const std::size_t groups = groups_for(n);
        if (groups == 1) return rebuild(alloc, 1, room(n), 0, hash_of);
        if (groups <= most_groups) return rebuild(alloc, groups, limit_of(groups), 0, hash_of);
        rebuild(alloc, most_groups, limit_of(most_groups), depth_for(n, limit_of(most_groups)), hash_of);
    }

    // ------------------------------------------------------- lookup

    // same(cell) decides after the line has. It is not asked about whole keys.
    template<class Key, class Same>
    spot find(std::uint64_t h, const Key& k, Same same) const {
        std::byte* const at = segment(h) + home(h, mask_) * stride;
        for (unsigned m = Line::match(at, h, k); m; m &= m - 1) {
            const spot found{at, static_cast<unsigned>(std::countr_zero(m))};
            if (same(found)) [[likely]] return found;
        }
        if (!Line::passed(at, h)) [[likely]] return {};
        return find_further<Key>(h, k, same);
    }

    // Whether there is only one group. Then no operation needs a hash, except to find a cell by its line.
    bool lone() const noexcept { return !(mask_ | depth_); }
    // Goes through the cells of the only group and asks same(cell) about each.
    template<class Same>
    spot find_in_only(const Same& same) const {
        const unsigned used = Line::used(one_);
        if (used == (1u << size_) - 1) [[likely]] { // As long as nothing was erased.
            for (unsigned i = 0, n = static_cast<unsigned>(size_); i != n; ++i)
                if (same(spot{one_, i})) return {one_, i};
            return {};
        }
        for (unsigned m = used; m; m &= m - 1) {
            const spot at{one_, static_cast<unsigned>(std::countr_zero(m))};
            if (same(at)) return at;
        }
        return {};
    }
    // The only cell. Usually it is the first, and guessing so lets the CPU load it before it has loaded the line.
    spot single() const noexcept {
        unsigned i = 0;
        const unsigned used = Line::used(one_);
        if (!(used & 1)) [[unlikely]] i = static_cast<unsigned>(std::countr_zero(used));
        return {one_, i};
    }

    // Whether a whole key is here. Whether the group was passed is easy to
    // guess, and whether it has the key is not, so only the former is a branch.
    template<class Key>
    bool has(std::uint64_t h, const Key& k) const noexcept requires (Line::has_keys) {
        std::byte* const s = segment(h);
        std::size_t g = home(h, mask_);
        for (std::size_t step = 0;;) {
            std::byte* const at = s + g * stride;
            const unsigned m = Line::match(at, h, k);
            if (!Line::passed(at, h)) [[likely]] return m != 0;
            if (m) return true;
            if (++step > mask_) return false;
            g = (g + step) & mask_;
        }
    }

    // ----------------------------------------------------- changes

    bool has_room(std::uint64_t h) const noexcept {
        const segment_head& s = head(segment(h));
        return s.size < s.limit;
    }
    template<class A, class HashOf>
    void make_room(const A& alloc, std::uint64_t h, HashOf hash_of) {
        while (!has_room(h)) [[unlikely]] grow(alloc, h, hash_of);
    }
    // For elements whose construction may throw: the cell that add_at(h) would
    // return, and then what it does to the table.
    spot next_at(std::uint64_t h) const noexcept { return vacant(segment(h), mask_, h); }
    void take(spot at, std::uint64_t h) noexcept {
        std::byte* const s = segment(h);
        std::size_t g = home(h, mask_);
        for (std::size_t step = 0; s + g * stride != at.g; g = (g + ++step) & mask_) Line::count(s + g * stride, h);
        Line::use(at.g, at.i);
        ++head(s).size;
        ++size_;
    }
    // A cell for a new key. Needs has_room(h). The caller fills it, and gives
    // the line its key.
    spot add_at(std::uint64_t h) noexcept {
        ++size_;
        return place(segment(h), mask_, h);
    }
    void remove(spot at, std::uint64_t h) noexcept {
        --size_;
        take_out(segment(h), mask_, h, at);
    }

    // --------------------------------------------------- iteration

    // f(spot) may remove the cell. If it returns a bool, false stops.
    template<class F>
    void for_each(F f) const {
        if (!size_) return;
        for (std::size_t i = 0; i < std::size_t{1} << depth_;) {
            std::byte* const s = segment_in(i);
            i += span(s);
            for (std::size_t g = 0; g <= mask_; ++g)
                for (unsigned m = Line::used(s + g * stride); m; m &= m - 1) {
                    const spot at = spot{s + g * stride, static_cast<unsigned>(std::countr_zero(m))};
                    if constexpr (std::is_same_v<decltype(f(at)), bool>) {
                        if (!f(at)) return;
                    } else f(at);
                }
        }
    }

    // The same cells by number, for iterators: directory slot, group and cell.
    // Numbers mean something else after growth.
    std::size_t number(spot at, std::uint64_t h) const noexcept {
        std::byte* const s = segment(h);
        const std::size_t i = depth_ ? slot(h) & ~(span(s) - 1) : 0;
        return (i * (mask_ + 1) + static_cast<std::size_t>(at.g - s) / stride) << shift | at.i;
    }
    spot at(std::size_t number) const noexcept {
        const std::size_t g = number >> shift;
        return {segment_in(slot_of(g)) + (g & mask_) * stride, static_cast<unsigned>(number & ((1u << shift) - 1))};
    }
    bool holds(std::size_t number) const noexcept {
        if (number >> shift >= groups()) return false;
        const spot p = at(number);
        return p.i < width && Line::used(p.g) >> p.i & 1;
    }
    // The number that number() gives this cell. After growth, one from before can lead to it through a later slot
    // of the same segment.
    std::size_t usual(std::size_t number) const noexcept {
        const std::size_t i = slot_of(number >> shift);
        return number - ((i & (span(segment_in(i)) - 1)) * (mask_ + 1) << shift);
    }
    // The first one that is not before from.
    std::size_t first(std::size_t from) const noexcept { return size_ ? first_from(from >> shift) : npos; }
    // The first of all, unless the first group is empty.
    spot first_in_first_group() const noexcept {
        const unsigned m = Line::used(one_);
        return m ? spot{one_, static_cast<unsigned>(std::countr_zero(m))} : spot();
    }
    // Goes on to the next one if it is in the same segment. Needs both the cell and its number.
    bool step(spot& at, std::size_t& number) const noexcept {
        if (const unsigned m = Line::used(at.g) & ~1u << at.i) [[likely]] { // The next step waits for as little as possible.
            const auto i = static_cast<unsigned>(std::countr_zero(m));
            number = number - at.i + i;
            at.i = i;
            return true;
        }
        std::byte* s = at.g;
        for (std::size_t g = number >> shift; (g & mask_) != mask_;) {
            ++g;
            s += stride;
            if (const unsigned m = Line::used(s)) [[likely]] {
                at = {s, static_cast<unsigned>(std::countr_zero(m))};
                number = g << shift | at.i;
                return true;
            }
        }
        return false;
    }
    std::size_t next(std::size_t number) const noexcept {
        const spot p = at(number);
        if (const unsigned m = Line::used(p.g) >> p.i >> 1) [[likely]] return number + 1 + static_cast<unsigned>(std::countr_zero(m));
        // Several directory slots may share a segment. Go on from the first one after them.
        const std::size_t g = number >> shift, i = slot_of(g), n = span(segment_in(i));
        return first_from((g & mask_) != mask_ ? (i & ~(n - 1)) * (mask_ + 1) + (g & mask_) + 1 : ((i & ~(n - 1)) + n) * (mask_ + 1));
    }

private:
    // The groups after the first. Apart from find(), so that the common case
    // needs fewer registers.
    template<class Key, class Same>
    [[gnu::noinline]] spot find_further(std::uint64_t h, std::conditional_t<Line::has_keys, Key, const Key&> k, Same same) const {
        std::byte* const s = segment(h);
        std::size_t g = home(h, mask_);
        for (std::size_t step = 1; step <= mask_; ++step) {
            g = (g + step) & mask_;
            std::byte* const at = s + g * stride;
            for (unsigned m = Line::match(at, h, k); m; m &= m - 1) {
                const spot found{at, static_cast<unsigned>(std::countr_zero(m))};
                if (same(found)) [[likely]] return found;
            }
            if (!Line::passed(at, h)) return {};
        }
        return {};
    }

    std::size_t first_from(std::size_t group) const noexcept {
        std::size_t i = slot_of(group), g = group & mask_;
        while (i < std::size_t{1} << depth_) {
            std::byte* const s = segment_in(i);
            if (head(s).size) for (; g <= mask_; ++g)
                if (const unsigned m = Line::used(s + g * stride)) return (i * (mask_ + 1) + g) << shift | static_cast<unsigned>(std::countr_zero(m));
            g = 0;
            i += span(s);
        }
        return npos;
    }

    template<class A, class HashOf>
    void grow(const A& alloc, std::uint64_t h, HashOf hash_of) {
        if (!allocated()) return create_all(alloc, 1, room(1), 0);
        const std::size_t twice = 2 * (mask_ + 1);
        if (!depth_) {
            if (const std::size_t limit = head(one_).limit; limit < width) return rebuild(alloc, 1, room(limit + 1), 0, hash_of);
            if (mask_ + 1 < most_groups) return rebuild(alloc, twice, limit_of(twice), 0, hash_of);
        }
        // Splitting can't separate keys with equal hashes. If this segment is much deeper than the number of
        // elements calls for, there are many of those, and they get larger segments instead.
        const unsigned depth = head(segment(h)).depth;
        const auto fair = static_cast<unsigned>(std::bit_width(size_ / limit_of(mask_ + 1)));
        if (depth >= fair + 5 || depth >= 31) return rebuild(alloc, twice, limit_of(twice), depth_for(size_, limit_of(twice)), hash_of);
        split(alloc, h, hash_of);
    }
    template<class F>
    void each_pair(const segments& o, F f) {
        if (!depth_) f(one_, o.one_);
        else for (std::size_t i = 0; i < std::size_t{1} << depth_; i += span(dir_[i])) f(dir_[i], o.dir_[i]);
    }
    // Keep the destination limit. Reconstruct even assignable cells
    // so that a reference member binds to the same object as in the source.
    [[gnu::noinline]] void copy_prefix(const segments& o) {
        const auto n = size_;
        cell* const to = cell_at({one_, 0});
        const cell* const from = cell_at({o.one_, 0});
        std::memcpy(one_, o.one_, std::size_t{64});
        std::destroy_n(to, n);
        VIBES_TRY {
            std::uninitialized_copy_n(from, n, to);
        } VIBES_CATCH(...) {
            forget_all();
            VIBES_THROW_AGAIN;
        }
    }
    static void copy_lines(std::byte* to, const std::byte* s, std::size_t n) noexcept {
        if constexpr (copies_bytes) std::memcpy(to, s, n);
        else for (std::size_t at = 0; at < n; at += stride)
            std::memcpy(to + at, s + at, std::size_t{64});
    }
    template<class A>
    [[gnu::noinline]] void copy_directory(const A& alloc, const segments& o, std::size_t groups) {
        auto** const dir = create_directory(alloc, o.depth_);
        std::size_t i = 0;
        VIBES_TRY {
            while (i < std::size_t{1} << o.depth_) {
                std::byte* const s = copy_segment(alloc, o.dir_[i], groups);
                for (std::size_t n = o.span(s); n; --n) dir[i++] = s;
            }
        } VIBES_CATCH(...) {
            o.release_directory(alloc, dir, i);
            VIBES_THROW_AGAIN;
        }
        dir_ = dir;
        one_ = dir_[0];
    }
    template<class A>
    static std::byte* copy_segment(const A& alloc, std::byte* s, std::size_t groups) {
        const std::size_t n = bytes(groups, head(s).limit);
        std::byte* const to = static_cast<std::byte*>(hashing::allocate(alloc, 64 + n, 64)) + 64;
        ::new (static_cast<void*>(&head(to))) segment_head(head(s));
        copy_lines(to, s, n);
        return to;
    }
    template<bool Move>
    void copy_cells(const segments& o) {
        if constexpr (!copies_bytes) {
            // The lines already have the final marks. Only a prefix of this traversal
            // has live cells if a constructor throws.
            std::size_t done = 0;
            VIBES_TRY {
                each_pair(o, [&](std::byte* to, std::byte* from) {
                    o.each_in(from, [&](spot at, std::size_t g) {
                        cell* const dst = cell_at({to + g * stride, at.i});
                        using source = std::conditional_t<Move, cell&&, const cell&>;
                        ::new (static_cast<void*>(dst)) cell(static_cast<source>(*cell_at(at)));
                        ++done;
                    });
                });
            } VIBES_CATCH(...) {
                size_ = done;
                for_each([&](spot to) {
                    std::destroy_at(cell_at(to));
                    return --done != 0;
                });
                forget_all();
                VIBES_THROW_AGAIN;
            }
        }
        size_ = o.size_;
    }
    static constexpr bool copies_bytes = cell_bytes == 0 ||
        (std::is_trivially_copyable_v<cell> && std::is_trivially_copy_constructible_v<cell>);
};

// ------------------------------------------------- elements by number

// Elements that stay where they are, for tables that hold only their numbers.
// They live in chunks, each twice as large as the one before. New elements go to
// the end, or to the place of an erased one.
template<class Element>
class element_store {
    static constexpr std::size_t size_of = std::max(sizeof(Element), sizeof(std::uint32_t));
    static constexpr std::size_t align = std::max<std::size_t>(alignof(Element), 64);
    static constexpr std::size_t room = (size_of + alignof(Element) - 1) / alignof(Element) * alignof(Element);
    static_assert(alignof(Element) <= room);
    static constexpr std::uint32_t none = ~std::uint32_t{0};
    static constexpr unsigned small = 2; // The first chunk has 4 elements.

    // Shifted, so that the chunk of element n starts at chunks_[c] + (4 << c) * room.
    std::byte** chunks_ = nullptr;
    unsigned chunk_count_ = 0, chunk_room_ = 0;
    std::uint32_t end_ = 0;      // Numbers from here on were never used.
    std::uint32_t free_ = none;  // An erased element, whose memory holds the next.

    friend struct inspect;

    // Which chunk, for n + 4.
    static unsigned which(std::uint64_t n4) noexcept { return static_cast<unsigned>(std::bit_width(n4)) - 1 - small; }
    static constexpr std::uint64_t count(unsigned c) noexcept { return std::uint64_t{1} << (c + small); }
    std::byte* raw(std::uint32_t n) const noexcept {
        const std::uint64_t at = std::uint64_t{n} + (1u << small);
        return chunks_[which(at)] + at * room;
    }
    // One bit for each element of a chunk, behind the elements.
    std::uint64_t* live(unsigned c) const noexcept {
        return reinterpret_cast<std::uint64_t*>(chunks_[c] + 2 * count(c) * room);
    }
    void flip(std::uint32_t n) noexcept {
        const std::uint64_t at = std::uint64_t{n} + (1u << small);
        const unsigned c = which(at);
        const std::uint64_t i = at - count(c);
        live(c)[i / 64] ^= std::uint64_t{1} << i % 64;
    }

    template<class A>
    void add_chunk(const A& alloc) {
        if (chunk_count_ == chunk_room_) {
            const unsigned more = std::max(2u, 2 * chunk_room_);
            auto** bigger = static_cast<std::byte**>(hashing::allocate(alloc, more * sizeof(std::byte*), alignof(std::byte*)));
            if (chunks_) {
                std::copy_n(chunks_, chunk_count_, bigger);
                hashing::deallocate(alloc, chunks_);
            }
            chunks_ = bigger;
            chunk_room_ = more;
        }
        const std::uint64_t n = count(chunk_count_);
        if (std::uint64_t{end_} + n > none - 8) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        auto* chunk = static_cast<std::byte*>(hashing::allocate(alloc, n * room + (n + 63) / 64 * 8, align));
        chunks_[chunk_count_] = chunk - n * room;
        std::memset(live(chunk_count_), 0, (n + 63) / 64 * 8);
        ++chunk_count_;
    }

public:
    Element& operator[](std::uint32_t n) const noexcept { return *reinterpret_cast<Element*>(raw(n)); }

    // A number for a new element. Nothing is taken until commit(), so that
    // constructing the element may throw.
    struct ticket { std::uint32_t n, next; };
    template<class A>
    ticket prepare(const A& alloc) {
        if (free_ != none) {
            std::uint32_t next;
            std::memcpy(&next, raw(free_), sizeof next);
            return {free_, next};
        }
        const std::uint64_t at = std::uint64_t{end_} + (1u << small);
        if (which(at) == chunk_count_) add_chunk(alloc);
        return {end_, none};
    }
    void cancel(ticket t) noexcept { if (t.n != end_) std::memcpy(raw(t.n), &t.next, sizeof t.next); }
    void commit(ticket t) noexcept {
        if (t.n == end_) ++end_;
        else free_ = t.next;
        flip(t.n);
    }
    // The caller has destroyed the element.
    void give_back(std::uint32_t n) noexcept {
        std::memcpy(raw(n), &free_, sizeof free_);
        free_ = n;
        flip(n);
    }

    bool holds(std::size_t n) const noexcept {
        if (n >= end_) return false;
        const std::uint64_t at = n + (1u << small);
        const unsigned c = which(at);
        const std::uint64_t i = at - count(c);
        return live(c)[i / 64] >> i % 64 & 1;
    }
    std::size_t first(std::size_t from) const noexcept { return first_from(from); }
    std::size_t next(std::size_t n) const noexcept { return first_from(n + 1); }

    // An element, its word of bits, and its bit there.
    struct spot {
        Element* e = nullptr;
        const std::uint64_t* word = nullptr;
        unsigned i = 0;
        explicit operator bool() const noexcept { return e != nullptr; }
    };
    spot at(std::size_t n) const noexcept {
        const std::uint64_t at = n + (1u << small);
        const unsigned c = which(at);
        const std::uint64_t i = at - count(c);
        return {reinterpret_cast<Element*>(chunks_[c] + at * room), live(c) + i / 64, static_cast<unsigned>(i % 64)};
    }
    // Goes on to the next element if its bit is in the same word. Needs both the spot and the number.
    static bool step(spot& at, std::size_t& n) noexcept {
        const std::uint64_t m = *at.word >> at.i >> 1;
        if (!m) return false;
        const unsigned on = 1 + static_cast<unsigned>(std::countr_zero(m));
        at.e = reinterpret_cast<Element*>(reinterpret_cast<std::byte*>(at.e) + on * room);
        at.i += on;
        n += on;
        return true;
    }

    // f(element) in the order of the numbers. If it returns a bool, false stops.
    template<class F>
    void for_each(F f) const {
        for (unsigned c = 0; c < chunk_count_; ++c) {
            const std::uint64_t* bits = live(c);
            for (std::uint64_t w = 0; w < (count(c) + 63) / 64; ++w)
                for (std::uint64_t m = bits[w]; m; m &= m - 1) {
                    Element& e = *reinterpret_cast<Element*>(chunks_[c] + (count(c) + w * 64 + static_cast<unsigned>(std::countr_zero(m))) * room);
                    if constexpr (std::is_same_v<decltype(f(e)), bool>) {
                        if (!f(e)) return;
                    } else f(e);
                }
        }
    }

    // Elements with the same numbers as in o, each made by make(to, from). If one
    // fails, the caller destroys the elements that exist and calls release().
    template<class A, class Make>
    void copy_all(const A& alloc, const element_store& o, Make make) {
        while (chunk_count_ < o.chunk_count_ && (chunk_count_ == 0 || count(chunk_count_) - (1u << small) < o.end_)) add_chunk(alloc);
        for (std::size_t n = o.first(0); n != npos; n = o.next(n)) {
            const auto i = static_cast<std::uint32_t>(n);
            make(reinterpret_cast<Element*>(raw(i)), o[i]);
            flip(i);
        }
        for (std::uint32_t n = o.free_; n != none;) {
            std::memcpy(raw(n), o.raw(n), sizeof n);
            std::memcpy(&n, o.raw(n), sizeof n);
        }
        end_ = o.end_;
        free_ = o.free_;
    }
    // The elements must be gone already.
    template<class A>
    void release(const A& alloc) noexcept {
        for (unsigned c = 0; c < chunk_count_; ++c) hashing::deallocate(alloc, chunks_[c] + count(c) * room);
        if (chunks_) hashing::deallocate(alloc, chunks_);
        *this = element_store();
    }
    void forget_all() noexcept {
        for (unsigned c = 0; c < chunk_count_; ++c) std::memset(live(c), 0, (count(c) + 63) / 64 * 8);
        end_ = 0;
        free_ = none;
    }

private:
    std::size_t first_from(std::size_t n) const noexcept {
        while (n < end_) {
            const std::uint64_t at = n + (1u << small);
            const unsigned c = which(at);
            const std::uint64_t i = at - count(c);
            if (const std::uint64_t m = live(c)[i / 64] >> i % 64) return n + static_cast<unsigned>(std::countr_zero(m));
            n += std::min(64 - i % 64, count(c) - i);
        }
        return npos;
    }
};

} // namespace vibes::detail::hashing
