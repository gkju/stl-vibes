#pragma once

#include "inline_core.hpp"

// Leaves for lazyset, lazymap and the types in fastbuffer.hpp. New keys go to the end of a leaf, in the
// order they come. The first operation that needs a leaf in order sorts it with a
// network of AVX-512 instructions, and it stays sorted until the next key arrives.
// See wiki/bminus.md.
namespace vibes::detail::bminus {

#if VIBES_BMINUS_AVX512

// A bitonic sorting network for whole vectors of keys. With Carry, a 4- or 8-byte value
// of the key's size moves along with each key.
template<class K, direction D, bool Carry>
struct network {
    using wide = __m512i;
    static constexpr int lanes = 64 / static_cast<int>(sizeof(K));
    static constexpr bool small = sizeof(K) == 4;
    using mask = std::conditional_t<small, __mmask16, __mmask8>;

    template<bool Low>
    [[gnu::always_inline]] static wide pick(wide a, wide b) noexcept { // The smaller or the larger of each pair.
        if constexpr (std::is_same_v<K, float>) {
            const __m512 x = _mm512_castsi512_ps(a), y = _mm512_castsi512_ps(b);
            return _mm512_castps_si512(Low ? _mm512_min_ps(x, y) : _mm512_max_ps(x, y));
        } else if constexpr (std::is_same_v<K, double>) {
            const __m512d x = _mm512_castsi512_pd(a), y = _mm512_castsi512_pd(b);
            return _mm512_castpd_si512(Low ? _mm512_min_pd(x, y) : _mm512_max_pd(x, y));
        } else if constexpr (small && std::is_signed_v<K>) return Low ? _mm512_min_epi32(a, b) : _mm512_max_epi32(a, b);
        else if constexpr (small) return Low ? _mm512_min_epu32(a, b) : _mm512_max_epu32(a, b);
        else if constexpr (std::is_signed_v<K>) return Low ? _mm512_min_epi64(a, b) : _mm512_max_epi64(a, b);
        else return Low ? _mm512_min_epu64(a, b) : _mm512_max_epu64(a, b);
    }
    [[gnu::always_inline]] static wide first(wide a, wide b) noexcept { return pick<D == direction::up>(a, b); }
    [[gnu::always_inline]] static wide second(wide a, wide b) noexcept { return pick<D != direction::up>(a, b); }
    [[gnu::always_inline]] static wide blend(wide a, mask m, wide b) noexcept {
        if constexpr (small) return _mm512_mask_mov_epi32(a, m, b);
        else return _mm512_mask_mov_epi64(a, m, b);
    }
    [[gnu::always_inline]] static mask differ(wide a, wide b) noexcept {
        if constexpr (small) return _mm512_cmpneq_epi32_mask(a, b);
        else return _mm512_cmpneq_epi64_mask(a, b);
    }
    template<int Flip>
    [[gnu::always_inline]] static wide swapped(wide v) noexcept { // Lane i of the result is lane i ^ Flip.
        using number = std::conditional_t<small, std::uint32_t, std::uint64_t>;
        struct alignas(64) places {
            number at[lanes];
            constexpr places() : at() { for (int i = 0; i < lanes; ++i) at[i] = static_cast<number>(i ^ Flip); }
        };
        static constexpr places to;
        const wide p = _mm512_load_si512(to.at);
        if constexpr (small) return _mm512_permutexvar_epi32(p, v);
        else return _mm512_permutexvar_epi64(p, v);
    }

    // Order lanes i and i ^ Flip. The one with bit High gets the later key.
    template<int Flip, int High>
    [[gnu::always_inline]] static void within(wide& k, wide& v) noexcept {
        constexpr mask high = [] {
            unsigned m = 0;
            for (int i = 0; i < lanes; ++i) m |= (i & High ? 1u : 0u) << i;
            return static_cast<mask>(m);
        }();
        const wide was = k, other = swapped<Flip>(k);
        k = blend(first(k, other), high, second(k, other));
        if constexpr (Carry) v = blend(v, differ(was, k), swapped<Flip>(v));
    }
    [[gnu::always_inline]] static void between(wide& ka, wide& kb, wide& va, wide& vb) noexcept {
        const wide a = ka, b = kb;
        ka = first(a, b);
        kb = second(a, b);
        if constexpr (Carry) {
            const mask moved = differ(a, ka);
            const wide x = va, y = vb;
            va = blend(x, moved, y);
            vb = blend(y, moved, x);
        }
    }
    template<int Step>
    [[gnu::always_inline]] static void merge_within(wide* k, wide* v, int n) noexcept {
        if constexpr (Step > 0) {
#pragma GCC unroll 8
            for (int i = 0; i < n; ++i) within<Step, Step>(k[i], v[i]);
            merge_within<Step / 2>(k, v, n);
        }
    }
    template<int Run> // From sorted runs of Run / 2 lanes to sorted runs of Run.
    [[gnu::always_inline]] static void grow_within(wide* k, wide* v, int n) noexcept {
        if constexpr (Run <= lanes) {
#pragma GCC unroll 8
            for (int i = 0; i < n; ++i) within<Run - 1, Run / 2>(k[i], v[i]);
            merge_within<Run / 4>(k, v, n);
            grow_within<Run * 2>(k, v, n);
        }
    }
    template<int N, int Half>
    [[gnu::always_inline]] static void merge_between(wide* k, wide* v) noexcept {
        if constexpr (Half > 0) {
#pragma GCC unroll 8
            for (int i = 0; i < N; ++i) if (!(i & Half)) between(k[i], k[i | Half], v[i], v[i | Half]);
            merge_between<N, Half / 2>(k, v);
        }
    }
    template<int N, int Run>
    [[gnu::always_inline]] static void grow_between(wide* k, wide* v) noexcept {
        if constexpr (Run <= N) {
#pragma GCC unroll 8
            for (int i = 0; i < N; ++i) if (!(i & Run / 2)) {
                const int j = i ^ (Run - 1); // The mirror image within the run.
                k[j] = swapped<lanes - 1>(k[j]);
                if constexpr (Carry) v[j] = swapped<lanes - 1>(v[j]);
                between(k[i], k[j], v[i], v[j]);
                k[j] = swapped<lanes - 1>(k[j]);
                if constexpr (Carry) v[j] = swapped<lanes - 1>(v[j]);
            }
            merge_between<N, Run / 4>(k, v);
            merge_within<lanes / 2>(k, v, N);
            grow_between<N, Run * 2>(k, v);
        }
    }
    template<int N> // A power of two.
    [[gnu::always_inline]] static void sort(wide* k, wide* v) noexcept {
        grow_within<2>(k, v, N);
        grow_between<N, 2>(k, v);
    }
};

// One bit for each of 32 cells that equals q.
template<class K, int N = slots>
std::uint32_t equal_mask(const K* a, K q) noexcept {
    std::uint32_t mask = 0;
    for (int i = 0; i < N; i += 64 / static_cast<int>(sizeof(K))) {
        std::uint32_t m;
        if constexpr (std::is_same_v<K, float>) m = _mm512_cmp_ps_mask(_mm512_loadu_ps(a + i), _mm512_set1_ps(q), _CMP_EQ_OQ);
        else if constexpr (std::is_same_v<K, double>) m = _mm512_cmp_pd_mask(_mm512_loadu_pd(a + i), _mm512_set1_pd(q), _CMP_EQ_OQ);
        else if constexpr (sizeof(K) == 4) m = _mm512_cmpeq_epi32_mask(_mm512_loadu_si512(a + i), _mm512_set1_epi32(std::bit_cast<int>(q)));
        else m = _mm512_cmpeq_epi64_mask(_mm512_loadu_si512(a + i), _mm512_set1_epi64(std::bit_cast<long long>(q)));
        mask |= m << i;
    }
    return mask;
}

template<class Key, class Mapped, class Compare>
struct lazy_layout {
    using lazy_leaves = void; // What the tree looks for.
    static constexpr bool pinned = false, tight = false, prefixed = false, items_are_leaves = false;
    static constexpr guide inner_guide = guide::number, leaf_guide = guide::number;
    static constexpr direction dir = direction_of<Compare, Key>;
    static constexpr bool all_plain = plain<Key> && plain<Mapped>;
    static constexpr int leaf_slots = 64, leaf_capacity = leaf_slots - 1;
    static constexpr int leaf_least = leaf_slots / 4; // Fewer merges than with half.

    using key_type = Key;
    using mapped_type = Mapped;
    using end_type = none;
    using storage = absent<3>;
    using inner_slot = Key;
    using inner_item = none;
    using leaf_slot = Key;

    // Cells past the count can hold anything, so there is no padding.
    struct key_cells : cells<Key, leaf_capacity> {
        std::uint8_t count;
        bool sorted; // If not, the keys may still happen to be in order.
        bool late;   // Not sorted, but all keys except the last one are.
        void pad(int, int = 0) noexcept {}
    };
    struct alignas(64) leaf {
        key_cells keys;
        [[no_unique_address]] cells<std::conditional_t<std::is_same_v<Mapped, none>, absent<2>, Mapped>, leaf_capacity> mapped;

        void clear() noexcept {
            keys.count = 0;
            keys.sorted = true;
            keys.late = false;
        }
        index free_link() const noexcept {
            index i;
            std::memcpy(&i, static_cast<const void*>(this), sizeof i);
            return i;
        }
        void set_free_link(index i) noexcept { std::memcpy(static_cast<void*>(this), &i, sizeof i); }
        void take_all(leaf& o) noexcept {
            set_free_link(o.free_link());
            if (o.keys.count) move(*this, 0, o, 0, o.keys.count, 0);
            keys.count = o.keys.count;
            keys.sorted = o.keys.sorted;
            keys.late = o.keys.late;
        }
    };
    static_assert(sizeof(key_cells) == leaf_slots * sizeof(Key)); // The searches read the count's cell too.

    static const Key& key(const leaf& l, int i) noexcept { return l.keys[i]; }
    static inner_slot slot_of(const Key& k) noexcept { return k; }
    static inner_item last_item(const leaf&, index) noexcept { return {}; }

    // Which of N keys are k. For the changes that wait in fastbufferset.
    template<int N>
    static std::uint32_t matches(const Key* keys, Key k) noexcept { return equal_mask<Key, N>(keys, k); }
    // Where k is, in any order, or -1.
    static int find(const leaf& l, Key k) noexcept {
        const std::uint64_t found = both(equal_mask(l.keys.at, k), equal_mask(l.keys.at + slots, k)) & alive(l);
        return found ? std::countr_zero(found) : -1;
    }
    template<bool Inclusive>
    static int rank(const leaf& l, Key q) noexcept { return std::popcount(before<Inclusive>(l, q) & alive(l)); }
    // Where the least key is of those not before q, or with Inclusive of those after it. -1 if there is none.
    template<bool Inclusive>
    static int next(const leaf& l, Key q) noexcept { return least(l, alive(l) & ~before<Inclusive>(l, q)); }
    static int first(const leaf& l) noexcept { return least(l, alive(l)); }
    // Reads call this as well. Nodes are never const themselves.
    static void order(const leaf& l) noexcept {
        if (l.keys.sorted) return;
        leaf& in = const_cast<leaf&>(l);
        if (l.keys.late) return put_in_place(in);
        if (l.keys.count <= leaf_slots / 4) sort<leaf_slots / 4>(in);
        else if (l.keys.count <= leaf_slots / 2) sort<leaf_slots / 2>(in);
        else sort<leaf_slots>(in);
    }

    static void open(leaf& l, int p, int n = 1) noexcept {
        l.keys.move_up(p, l.keys.count, n);
        l.mapped.move_up(p, l.keys.count, n);
    }
    // Several at once only go from a sorted leaf, which stays sorted.
    static void close(leaf& l, int p, int n) noexcept {
        if (l.keys.sorted) {
            l.keys.move_down(p + n, l.keys.count, n);
            l.mapped.move_down(p + n, l.keys.count, n);
        } else {
            const int last = l.keys.count - 1;
            l.keys.sorted = l.keys.late && p == last;
            l.keys.late = false;
            if (p == last) return;
            l.keys.take_one(p, l.keys, last);
            l.mapped.take_one(p, l.mapped, last);
        }
    }
    static void move(leaf& to, int p, leaf& from, int i, int n, index) noexcept {
        to.keys.take(p, from.keys, i, n);
        to.mapped.take(p, from.mapped, i, n);
    }
    // At the end, or anywhere that keeps a sorted leaf in order.
    static void put(leaf& l, int p, Key&& k, Mapped&& m) noexcept {
        if (p > 0 && p == l.keys.count) {
            const bool after = Compare()(l.keys[p - 1], k);
            l.keys.late = l.keys.sorted && !after;
            l.keys.sorted &= after;
        }
        l.keys.make(p, k);
        l.mapped.make(p, std::move(m));
    }
    static void destroy(leaf& l, int p) noexcept { l.mapped.destroy(p); }

private:
    static constexpr bool is_map = !std::is_same_v<Mapped, none>;
    static constexpr bool carries = std::is_trivially_copyable_v<Mapped> && sizeof(Mapped) == sizeof(Key);

    static std::uint64_t both(std::uint32_t low, std::uint32_t high) noexcept { return low | std::uint64_t{high} << slots; }
    static std::uint64_t alive(const leaf& l) noexcept { return (std::uint64_t{1} << l.keys.count) - 1; }
    template<bool Inclusive>
    static std::uint64_t before(const leaf& l, Key q) noexcept {
        return both(before_mask<Inclusive, dir>(l.keys.at, q), before_mask<Inclusive, dir>(l.keys.at + slots, q));
    }
    // Every round leaves only the keys before one of them. In random order that takes about four.
    static int least(const leaf& l, std::uint64_t among) noexcept {
        int p = -1;
        while (among) {
            p = std::countr_zero(among);
            among &= before<false>(l, l.keys[p]);
        }
        return p;
    }

    // The last key is the only one that isn't in its place. Programs that look at a set after each change get here, and
    // sorting everything would take several times as long.
    [[gnu::noinline]] static void put_in_place(leaf& l) noexcept {
        const int last = l.keys.count - 1;
        const Key k = l.keys[last];
        const int p = std::popcount(both(before_mask<false, dir>(l.keys.at, k), before_mask<false, dir>(l.keys.at + slots, k)) & ((std::uint64_t{1} << last) - 1));
        decltype(l.mapped) one;
        one.take_one(0, l.mapped, last);
        l.keys.move_up(p, last, 1);
        l.mapped.move_up(p, last, 1);
        l.keys.make(p, k);
        l.mapped.take_one(p, one, 0);
        l.keys.sorted = true;
        l.keys.late = false;
    }
    template<int Cells> // At least as many as are in use.
    [[gnu::noinline]] static void sort(leaf& l) noexcept {
        using net = network<Key, dir, is_map>;
        using number = std::conditional_t<sizeof(Key) == 4, std::uint32_t, std::uint64_t>;
        constexpr int count = Cells / net::lanes;
        const int n = l.keys.count;
        const Key pad = padding<Key, dir>();
        // Unused cells sort as padding. The network only ever moves the later key of two to
        // the later cell, and leaves equal ones alone. So padding never moves, and a real
        // key that equals it stays in front with its value.
        __m512i k[count], v[count], fill;
        if constexpr (sizeof(Key) == 4) fill = _mm512_set1_epi32(std::bit_cast<int>(pad));
        else fill = _mm512_set1_epi64(std::bit_cast<long long>(pad));
        const std::uint64_t used = alive(l);
#pragma GCC unroll 8
        for (int i = 0; i < count; ++i) k[i] = net::blend(fill, static_cast<typename net::mask>(used >> (i * net::lanes)), _mm512_load_si512(l.keys.at + i * net::lanes));
        const auto store = [&](void* to, const __m512i* from) {
#pragma GCC unroll 8
            for (int i = 0; i < count; ++i) _mm512_store_si512(static_cast<__m512i*>(to) + i, from[i]);
        };
        if constexpr (!is_map) net::template sort<count>(k, v);
        else if constexpr (carries) {
            static_assert(sizeof(leaf) >= 2 * leaf_slots * sizeof(Key)); // Room for a value after the last one.
            void* values = l.mapped.at;
#pragma GCC unroll 8
            for (int i = 0; i < count; ++i) v[i] = _mm512_load_si512(static_cast<const __m512i*>(values) + i);
            net::template sort<count>(k, v);
            store(values, v);
        } else {
            alignas(64) number from[Cells];
            for (int i = 0; i < Cells; ++i) from[i] = static_cast<number>(i);
#pragma GCC unroll 8
            for (int i = 0; i < count; ++i) v[i] = _mm512_load_si512(from + i * net::lanes);
            net::template sort<count>(k, v);
            store(from, v);
            cells<Mapped, leaf_capacity> moved;
            for (int i = 0; i < n; ++i) moved.take_one(i, l.mapped, static_cast<int>(from[i]));
            l.mapped.take(0, moved, 0, n);
        }
        store(l.keys.at, k);
        l.keys.count = static_cast<std::uint8_t>(n); // The keys were stored over all three.
        l.keys.sorted = true;
        l.keys.late = false;
    }
};

// Only keys that vectors can compare gain from this. All others use the leaves of
// fastset and fastmap, and so does a build without AVX-512.
template<class Key, class Mapped, class Compare>
using write_layout = std::conditional_t<pick_guide<Key, Compare>(0) == guide::number && (sizeof(Key) == 4 || sizeof(Key) == 8),
                                        lazy_layout<Key, Mapped, Compare>, inline_layout<Key, Mapped, Compare>>;

#else

template<class Key, class Mapped, class Compare>
using write_layout = inline_layout<Key, Mapped, Compare>;

#endif

} // namespace vibes::detail::bminus
