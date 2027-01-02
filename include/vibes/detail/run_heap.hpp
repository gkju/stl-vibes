#pragma once

#include "queue_avx2.hpp"
#include "queue_code.hpp"
#include "sort_base.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

// A priority queue of codes in which the smallest one is first. It has three parts:
//
//   front    a few sorted codes, none of which comes after any code elsewhere
//   waiting  up to one node of new codes in any order
//   heap     a binary heap whose nodes are sorted runs of codes. No code of a child
//            comes before a code of its parent
//
// Popping takes from the front. When that is empty, the root of the heap refills it, so
// one trip down the heap serves a whole node of pops. A trip merges two nodes per level
// with vector instructions and has no branch that depends on the codes. A new code goes
// into the front if it belongs there, and waits otherwise. A full waiting node is sorted
// and becomes a node of the heap. The heap of runs is that of Deo and Prasad (1992), as
// in vector_heap.hpp. Sorted buffers in front of a heap are an old idea too, see Sanders,
// Fast Priority Queues for Cached Memory (2000).

#if VIBES_VECTOR_QUEUE
namespace vibes::detail::queue {

// Two codes in order, without a branch.
template<class C>
VIBES_SORT_INLINE std::pair<C, C> in_order(C a, C b) {
    // Otherwise GCC takes a vector minimum and maximum, which take longer than two moves.
    __asm__("" : "+r"(a), "+r"(b));
    return {b < a ? b : a, b < a ? a : b};
}
template<class C> requires std::derived_from<C, wide>
VIBES_SORT_INLINE std::pair<C, C> in_order(C a, C b) {
    bool later;
    if constexpr (std::same_as<C, wide>) later = b.number() < a.number(); else later = b < a;
    const auto swap = -static_cast<std::uint64_t>(later);
    const auto high = (a.high ^ b.high) & swap, low = (a.low ^ b.low) & swap;
    a.high ^= high; a.low ^= low; b.high ^= high; b.low ^= low;
    return {a, b};
}

// The vector operations for one kind of code. A part is one register of codes in memory.
// Only the parts of large queues are aligned.
#if VIBES_SORT_AVX512
template<class C>
struct lanes {
    using order = sorting::order<C, false>;
    static constexpr std::size_t w = order::lanes;
    static constexpr C last_code = static_cast<C>(~C{0});
    struct part { C at[w]; };
    using reg = __m512i;

    static C get(const part& p, std::size_t i) { return p.at[i]; }
    static void set(part& p, std::size_t i, C c) { p.at[i] = c; }
    static reg load(const part& p) { return _mm512_loadu_si512(&p); }
    static void store(part& p, reg v) { _mm512_storeu_si512(&p, v); }
    // Lanes below 'first' read as zero.
    static reg load_from(const part& p, std::size_t first) {
        if constexpr (w == 16) return _mm512_maskz_loadu_epi32(static_cast<__mmask16>(0xffffu << first), &p);
        else return _mm512_maskz_loadu_epi64(static_cast<__mmask8>(0xffu << first), &p);
    }
    static reg fill(C c) { return sorting::broadcast(c); }
    static reg fill_from(reg v, std::size_t first, reg x) {
        if constexpr (w == 16) return _mm512_mask_mov_epi32(v, static_cast<__mmask16>(0xffffu << first), x);
        else return _mm512_mask_mov_epi64(v, static_cast<__mmask8>(0xffu << first), x);
    }
    static C lowest(reg v) {
        if constexpr (w == 16) return static_cast<C>(_mm_cvtsi128_si32(_mm512_castsi512_si128(v)));
        else return static_cast<C>(_mm_cvtsi128_si64(_mm512_castsi512_si128(v)));
    }
    static bool any_before(reg a, reg b) { return sorting::below<C>(a, b) != 0; }
    // 'here' is sorted and 'next' has the code after each of its lanes. Codes before x move
    // down by one lane and x takes the free one. Every lane takes its own code, the next
    // one or x, and the middle one of these three is right.
    static reg insert(reg here, reg next, reg x) { return order::last(here, order::first(x, next)); }
    static void exchange(reg& a, reg& b) { order::exchange(a, b); }
    // Every lane moves down by one, and the lowest lane of b becomes the highest.
    static reg shift(reg a, reg b) {
        if constexpr (w == 16) return _mm512_alignr_epi32(b, a, 1);
        else return _mm512_alignr_epi64(b, a, 1);
    }
    static reg reverse(reg v) { return sorting::swap_lanes<C, w - 1>(v); }
    template<std::size_t X, std::size_t High> static reg exchange_lanes(reg v) { return sorting::exchange_lanes<order, X, High>(v); }
};

template<class C>
struct wide_lanes {
    using half = std::uint64_t;
    static constexpr std::size_t w = 8;
    static constexpr C make(half high, half low) { if constexpr (std::same_as<C, wide>) return {high, low}; else return {{high, low}}; }
    static constexpr C last_code = make(~half{0}, ~half{0});
    struct part { half high[w], low[w]; };
    struct reg { __m512i high, low; };

    static C get(const part& p, std::size_t i) { return make(p.high[i], p.low[i]); }
    static void set(part& p, std::size_t i, C c) { p.high[i] = c.high; p.low[i] = c.low; }
    static reg load(const part& p) { return {_mm512_loadu_si512(p.high), _mm512_loadu_si512(p.low)}; }
    static void store(part& p, reg v) { _mm512_storeu_si512(p.high, v.high); _mm512_storeu_si512(p.low, v.low); }
    static reg load_from(const part& p, std::size_t first) {
        const auto m = static_cast<__mmask8>(0xffu << first);
        return {_mm512_maskz_loadu_epi64(m, p.high), _mm512_maskz_loadu_epi64(m, p.low)};
    }
    static reg fill(C c) { return {sorting::broadcast(c.high), sorting::broadcast(c.low)}; }
    static reg fill_from(reg v, std::size_t first, reg x) { return pick(static_cast<__mmask8>(0xffu << first), v, x); }
    static C lowest(reg v) { return make(lanes<half>::lowest(v.high), lanes<half>::lowest(v.low)); }
    static __mmask8 before(reg a, reg b) {
        if constexpr (!std::same_as<C, wide>) return _mm512_cmplt_epu64_mask(a.high, b.high);
        const auto less = _mm512_cmplt_epu64_mask(a.high, b.high), same = _mm512_cmpeq_epi64_mask(a.high, b.high);
        return static_cast<__mmask8>(less | (same & _mm512_cmplt_epu64_mask(a.low, b.low)));
    }
    // Lanes of b where the mask has a bit, else those of a.
    static reg pick(__mmask8 m, reg a, reg b) { return {_mm512_mask_blend_epi64(m, a.high, b.high), _mm512_mask_blend_epi64(m, a.low, b.low)}; }
    static bool any_before(reg a, reg b) { return before(a, b) != 0; }
    static reg insert(reg here, reg next, reg x) {
        return pick(before(next, x), pick(before(here, x), here, x), next);
    }
    static reg shift(reg a, reg b) { return {_mm512_alignr_epi64(b.high, a.high, 1), _mm512_alignr_epi64(b.low, a.low, 1)}; }
    static reg reverse(reg v) { return {sorting::swap_lanes<half, w - 1>(v.high), sorting::swap_lanes<half, w - 1>(v.low)}; }

    static constexpr bool whole = std::same_as<C, wide>;
    static void exchange(reg& a, reg& b) {
        const auto first = _mm512_min_epu64(a.high, b.high), last = _mm512_max_epu64(a.high, b.high);
        const auto moved = _mm512_cmpneq_epi64_mask(first, a.high);
        auto low_a = _mm512_mask_blend_epi64(moved, a.low, b.low), low_b = _mm512_mask_blend_epi64(moved, b.low, a.low);
        if constexpr (whole) {
            const auto same = _mm512_cmpeq_epi64_mask(a.high, b.high);
            low_a = _mm512_mask_min_epu64(low_a, same, a.low, b.low);
            low_b = _mm512_mask_max_epu64(low_b, same, a.low, b.low);
        }
        a = {first, low_a};
        b = {last, low_b};
    }
    template<std::size_t X, std::size_t High> static reg exchange_lanes(reg v) {
        constexpr __mmask8 upper = High == 1 ? 0xaa : High == 2 ? 0xcc : 0xf0;
        const reg other{sorting::swap_lanes<std::uint64_t, X>(v.high), sorting::swap_lanes<std::uint64_t, X>(v.low)};
        const auto high = _mm512_mask_max_epu64(_mm512_min_epu64(v.high, other.high), upper, v.high, other.high);
        auto low = _mm512_mask_blend_epi64(_mm512_cmpneq_epi64_mask(high, v.high), v.low, other.low);
        if constexpr (whole) {
            const auto best = _mm512_mask_max_epu64(_mm512_min_epu64(v.low, other.low), upper, v.low, other.low);
            low = _mm512_mask_blend_epi64(_mm512_cmpeq_epi64_mask(v.high, other.high), low, best);
        }
        return {high, low};
    }
};
template<> struct lanes<wide> : wide_lanes<wide> {};
template<> struct lanes<keyed> : wide_lanes<keyed> {};
#else
template<class C> struct lanes : avx2_lanes<C> {};
#endif

// Sorted runs of R registers.
template<class L, std::size_t R>
struct run {
    using reg = typename L::reg;
    using part = typename L::part;
    static constexpr std::size_t w = L::w, size = R * w;
    struct node { part p[R]; };
    reg v[R];

    static auto get(const node& n, std::size_t i) { return L::get(n.p[i / w], i % w); }
    VIBES_SORT_INLINE static run load(const node& n) {
        run r;
        sorting::repeat<R>([&](auto i) { r.v[i] = L::load(n.p[i]); });
        return r;
    }
    VIBES_SORT_INLINE void store(node& n) const {
        sorting::repeat<R>([&](auto i) { L::store(n.p[i], v[i]); });
    }
    auto lowest() const { return L::lowest(v[0]); }

    // Codes from place n on become x.
    VIBES_SORT_INLINE void fill_from(std::size_t n, reg x) {
        sorting::repeat<R>([&](auto i) { v[i] = L::fill_from(v[i], n > i * w ? std::min(n - i * w, w) : 0, x); });
    }
    VIBES_SORT_INLINE void sort() {
        // New codes often come in order already, if they depend on the ones that were popped.
        bool sorted = true;
        sorting::repeat<R>([&](auto i) {
            if constexpr (i + 1 < R) sorted &= !L::any_before(L::shift(v[i], v[i + 1]), v[i]);
            else sorted &= !L::any_before(L::shift(v[i], L::fill(L::last_code)), v[i]);
        });
        if (!sorted) sort_parts<R>(v);
    }
    // The first codes of both stay in a and the last ones go to b, sorted.
    VIBES_SORT_INLINE static void merge(run& a, run& b) { merge_parts<R>(a.v, b.v); }

private:
    // Bitonic merges and sorts, as in sort_base.hpp.
    template<std::size_t X> VIBES_SORT_INLINE static reg merge_lanes(reg v) {
        if constexpr (X == 0) return v;
        else return merge_lanes<X / 2>(L::template exchange_lanes<X, X>(v));
    }
    template<std::size_t N = 2> VIBES_SORT_INLINE static reg sort_lanes(reg v) {
        if constexpr (N > w) return v;
        else return sort_lanes<N * 2>(merge_lanes<N / 4>(L::template exchange_lanes<N - 1, N / 2>(v)));
    }
    template<std::size_t N> VIBES_SORT_INLINE static void finish(reg* v) {
        if constexpr (N == 1) v[0] = merge_lanes<w / 2>(v[0]);
        else {
            sorting::repeat<N / 2>([&](auto i) { L::exchange(v[i], v[i + N / 2]); });
            finish<N / 2>(v);
            finish<N / 2>(v + N / 2);
        }
    }
    template<std::size_t N> VIBES_SORT_INLINE static void merge_parts(reg* a, reg* b) {
        reg back[N];
        sorting::repeat<N>([&](auto i) { back[i] = L::reverse(b[N - 1 - i]); });
        sorting::repeat<N>([&](auto i) {
            L::exchange(a[i], back[i]);
            b[i] = back[i];
        });
        finish<N>(a);
        finish<N>(b);
    }
    template<std::size_t N> VIBES_SORT_INLINE static void sort_parts(reg* v) {
        if constexpr (N == 1) v[0] = sort_lanes(v[0]);
        else {
            sort_parts<N / 2>(v);
            sort_parts<N / 2>(v + N / 2);
            merge_parts<N / 2>(v, v + N / 2);
        }
    }
};

// The choices that decide the speed. bench/queue/variants.cpp compares others.
struct tuning {
    static constexpr std::size_t registers = VIBES_SORT_AVX512 ? 2 : 4; // in a node, a power of two
    static constexpr std::size_t few = 8;            // Shorter fronts are changed code by code.
    static constexpr std::size_t aligned_nodes = 8;  // Smaller blocks are not aligned.
    static constexpr std::size_t far = 32768;        // bytes from the root, from where nodes are prefetched
    static constexpr bool inlines = true;            // Short fronts are changed without a call.
    static constexpr bool keeps_gap = true;          // The root stays empty until the next node comes.
    static constexpr bool prepends = true;           // Check whether a new code is the first one.
};

template<class C, class Tuning = tuning, class L = lanes<C>>
class run_heap {
    using run = queue::run<L, Tuning::registers>;
    using node = typename run::node;
    using part = typename L::part;
    static constexpr std::size_t w = L::w, W = run::size;
    static constexpr std::size_t front_nodes = 2, front_size = front_nodes * W;

    // One block of memory. The codes of the front end where the waiting node begins, and
    // the heap follows it. A small queue has only the last registers of the front.
    node* waiting_ = nullptr; // Node i of the heap is waiting_[i], with the root at 1.
    std::size_t stored_ = 0;  // codes in the heap
    std::size_t room_ = 0;    // for nodes, with the waiting one
    C limit_ = L::last_code;  // Codes up to this one belong in the front.
    std::uint8_t front_ = 0, front_room_ = 0, waits_ = 0; // codes. At most 64
    static constexpr std::size_t few = std::min(Tuning::few, w), aligned_nodes = Tuning::aligned_nodes;
    bool gap_ = false;        // The root has given all its codes to the front.
    static_assert(front_size <= 255);

    std::size_t nodes() const { return stored_ / W + gap_; } // The last one.
    part* front_end() const { return reinterpret_cast<part*>(waiting_); }
    // The n-th code from the end of the front.
    C from_end(std::size_t n) const { return L::get(front_end()[-1 - static_cast<std::ptrdiff_t>((n - 1) / w)], (0 - n) % w); }

    static node* allocate(std::size_t front, std::size_t nodes) {
        const auto ahead = front / w * sizeof(part);
        const auto bytes = ahead + nodes * sizeof(node);
        // Asking for alignment is slow, and for a small queue it matters little.
        const auto memory = static_cast<char*>(nodes >= aligned_nodes ? ::operator new(bytes, std::align_val_t{64}) : ::operator new(bytes));
        return reinterpret_cast<node*>(memory + ahead);
    }
    static void release(node* waiting, std::size_t front, std::size_t nodes) noexcept {
        if (!waiting) return;
        const auto memory = reinterpret_cast<char*>(waiting) - front / w * sizeof(part);
        if (nodes >= aligned_nodes) ::operator delete(memory, std::align_val_t{64});
        else ::operator delete(memory);
    }
    // Copy everything to the new block.
    void copy_to(node* to) const noexcept {
        if (!waiting_) return;
        const auto front = (front_ + w - 1) / w * sizeof(part);
        const auto heap = stored_ || waits_ ? (nodes() + 1) * sizeof(node) : 0;
        std::memcpy(reinterpret_cast<char*>(to) - front, reinterpret_cast<const char*>(waiting_) - front, front + heap);
    }
    VIBES_SORT_APART void resize(std::size_t front, std::size_t nodes) {
        const auto to = allocate(front, nodes);
        copy_to(to);
        release(waiting_, front_room_, room_);
        waiting_ = to;
        front_room_ = static_cast<std::uint8_t>(front);
        room_ = nodes;
    }
    void reserve_node() {
        if (nodes() + 2 > room_) resize(front_size, room_ > 1 ? 2 * room_ + front_nodes : front_nodes);
    }

    // The path from 'hole' up to 'top' is sorted. Move x up to its place in it.
    VIBES_SORT_INLINE void rise(std::size_t hole, run x, std::size_t top) {
        const auto heap = waiting_;
        while (hole > top && x.lowest() < run::get(heap[hole / 2], W - 1)) {
            auto first = run::load(heap[hole / 2]);
            run::merge(first, x);
            x.store(heap[hole]);
            x = first;
            hole /= 2;
        }
        x.store(heap[hole]);
    }
    // Give the empty node 'hole' and the run x their places in the subtree at 'hole'.
    VIBES_SORT_INLINE void place(std::size_t hole, const run& x) {
        const auto heap = waiting_;
        const auto top = hole, last = nodes();
        // Fill the hole with the first codes of its two children. The rest goes to the
        // child with the later last code, because everything below that child comes after
        // this code. The other child is the new hole. Choosing it takes two scalar loads,
        // so the merges of all levels overlap in the pipeline.
        std::size_t child;
        while ((child = 2 * hole) < last) {
            const std::size_t left_is_later = run::get(heap[child + 1], W - 1) < run::get(heap[child], W - 1);
            // The nodes this far down may not be in the first cache.
            if (hole * sizeof(node) >= Tuning::far && 4 * hole + 3 <= last)
                for (std::size_t i = 0; i < 4 * sizeof(node); i += 64) _mm_prefetch(reinterpret_cast<const char*>(heap + 4 * hole) + i, _MM_HINT_T0);
            auto first = run::load(heap[child]), rest = run::load(heap[child + 1]);
            run::merge(first, rest);
            first.store(heap[hole]);
            hole = child + left_is_later;
            rest.store(heap[child + 1 - left_is_later]);
        }
        if (child == last) {
            run::load(heap[child]).store(heap[hole]);
            hole = child;
        }
        rise(hole, x, top);
    }
    VIBES_SORT_INLINE void add(const run& x) {
        stored_ += W;
        if (gap_) {
            gap_ = false;
            place(1, x);
        } else rise(nodes(), x, 1);
    }
    // The last node goes to the root if that is empty.
    VIBES_SORT_INLINE void close_gap() {
        const auto x = run::load(waiting_[nodes()]);
        gap_ = false;
        place(1, x);
    }

    // The front has no room for one more code.
    VIBES_SORT_APART void make_room() {
        if (front_room_ < front_size) return resize(front_room_ ? 2 * front_room_ : w, room_);
        // The later half becomes a node of the heap.
        reserve_node();
        const auto front = waiting_ - front_nodes;
        add(run::load(front[1]));
        run::load(front[0]).store(front[1]);
        front_ = W;
        limit_ = from_end(1);
    }
    VIBES_SORT_APART void add_waiting() {
        auto x = run::load(*waiting_);
        x.sort();
        add(x);
        waits_ = 0;
    }
    // Codes that only compare their keys can be equal to the ones that refill puts into the
    // unused places. Of the n codes from 'node' on, these two move the unused ones behind or
    // before all others.
    static void set(node* from, std::size_t i, C c) { L::set(from[i / W].p[i % W / w], i % w, c); }
    VIBES_SORT_APART static void unused_last(node* from, std::size_t n) {
        std::size_t kept = 0;
        for (std::size_t i = 0; i < n; ++i)
            if (const C c = run::get(from[i / W], i % W); c.number() != L::last_code.number()) set(from, kept++, c);
        for (; kept < n; ++kept) set(from, kept, L::last_code);
    }
    VIBES_SORT_APART static void unused_first(node* from, std::size_t n) {
        std::size_t kept = n;
        for (std::size_t i = n; i-- > 0;)
            if (const C c = run::get(from[i / W], i % W); c.number() != 0) set(from, --kept, c);
        while (kept > 0) set(from, --kept, C{});
    }
    // The front is empty and the heap is not.
    VIBES_SORT_APART void refill() {
        if (gap_) close_gap();
        auto first = run::load(waiting_[1]);
        if (waits_) {
            // The first of the codes in the root and the waiting ones, however few wait.
            auto rest = run::load(*waiting_);
            rest.fill_from(waits_, L::fill(L::last_code));
            rest.sort();
            run::merge(first, rest);
            rest.store(*waiting_);
        }
        first.store(waiting_[-1]);
        if constexpr (std::same_as<C, keyed>)
            if (waits_ && run::get(*waiting_, waits_ - 1).high == L::last_code.high) [[unlikely]] unused_last(waiting_ - 1, 2 * W);
        front_ = W;
        // The gap can wait for the next new node. One trip down the heap then does for the
        // new node and for the last one, which stays where it is.
        stored_ -= W;
        gap_ = stored_ > 0;
        if (gap_ && !Tuning::keeps_gap) close_gap();
        limit_ = stored_ || waits_ ? from_end(1) : L::last_code;
    }
    // Only codes that wait are left.
    VIBES_SORT_APART void refill_from_waiting() {
        // The unused places are at the end of the node. Zeros there sort to its beginning.
        auto x = run::load(*waiting_);
        x.fill_from(waits_, L::fill(C{}));
        x.sort();
        x.store(waiting_[-1]);
        if constexpr (std::same_as<C, keyed>)
            if (run::get(waiting_[-1], W - waits_).high == 0) [[unlikely]] unused_first(waiting_ - 1, W);
        front_ = waits_;
        waits_ = 0;
        limit_ = L::last_code;
    }

    // Every place takes the earlier one of c and the next code, and c becomes the later one.
    // So the branches depend only on the number of codes.
    VIBES_SORT_INLINE bool insert_few(C c) {
        auto& last = front_end()[-1];
        for (std::size_t i = w - 1 - front_; i < w - 1; ++i) {
            const auto next = L::get(last, i + 1);
            const auto [earlier, later] = in_order(c, next);
            L::set(last, i, earlier);
            c = later;
        }
        L::set(last, w - 1, c);
        ++front_;
        return true;
    }
    // Put c into the front. It may not belong there any more after the front made room.
    VIBES_SORT_APART bool insert(C c) {
        if (front_ == front_room_) {
            // Codes that come in order wait, so that the front doesn't grow for them.
            if (front_ && front_ < front_size && !(c < from_end(1))) {
                if (!room_) resize(std::max<std::size_t>(front_, W), 1);
                limit_ = from_end(1);
                return false;
            }
            make_room();
            if (!(c <= limit_)) return false;
        }
        if (front_ < few) return insert_few(c);
        // The unused lanes at the front compare equal to a zero key. Vector
        // insertion would keep their padding in place of the new payload.
        if (Tuning::prepends ? c <= first() : std::same_as<C, keyed> && c <= C{}) {
            ++front_;
            L::set(front_end()[-1 - static_cast<std::ptrdiff_t>((front_ - 1) / w)], (0 - std::size_t(front_)) % w, c);
            return true;
        }
        const auto x = L::fill(c);
        auto at = -1 - static_cast<std::ptrdiff_t>(front_ / w);
        const auto front = front_end();
        auto here = L::load_from(front[at], w - front_ % w); // Unused places read as zero, which comes before everything.
        for (; at < -1; ++at) {
            const auto next = L::load(front[at + 1]);
            L::store(front[at], L::insert(here, L::shift(here, next), x));
            here = next;
        }
        L::store(front[-1], L::insert(here, L::shift(here, L::fill(L::last_code)), x));
        ++front_;
        return true;
    }

public:
    run_heap() noexcept = default;
    run_heap(const run_heap& o) : stored_(o.stored_), limit_(o.limit_), front_(o.front_), waits_(o.waits_), gap_(o.gap_) {
        if (o.empty()) return;
        room_ = o.room_ ? nodes() + 2 : 0;
        front_room_ = static_cast<std::uint8_t>(room_ ? front_size : std::bit_ceil((front_ + w - 1) / w) * w);
        waiting_ = allocate(front_room_, room_);
        o.copy_to(waiting_);
    }
    run_heap(run_heap&& o) noexcept { swap(o); }
    run_heap& operator=(const run_heap& o) { // Not noexcept, unlike one that takes a copy.
        run_heap copy(o);
        swap(copy);
        return *this;
    }
    run_heap& operator=(run_heap&& o) noexcept {
        run_heap taken(std::move(o));
        swap(taken);
        return *this;
    }
    ~run_heap() { release(waiting_, front_room_, room_); }
    void swap(run_heap& o) noexcept {
        std::swap(waiting_, o.waiting_);
        std::swap(stored_, o.stored_);
        std::swap(room_, o.room_);
        std::swap(front_, o.front_);
        std::swap(front_room_, o.front_room_);
        std::swap(waits_, o.waits_);
        std::swap(limit_, o.limit_);
        std::swap(gap_, o.gap_);
    }

    bool empty() const noexcept { return front_ == 0; }
    std::size_t size() const noexcept { return stored_ + front_ + waits_; }
    C first() const { return from_end(front_); }
    // The code that leaves n pops after the first one, or the last one of the front.
    C ahead(std::size_t n) const { return from_end(front_ > n ? front_ - n : 1); }
    // Calls f with every code, always in the same order.
    template<class F>
    void each(F f) const {
        for (std::size_t i = 1; i <= front_; ++i) f(from_end(i));
        for (std::size_t i = 0; i < waits_; ++i) f(run::get(*waiting_, i));
        for (std::size_t n = 1 + gap_; n <= nodes(); ++n)
            for (std::size_t i = 0; i < W; ++i) f(run::get(waiting_[n], i));
    }

    // Returns whether the first code may have changed.
    VIBES_SORT_INLINE bool push(C c) {
        if (c <= limit_ && (front_ < few && front_room_ && Tuning::inlines ? insert_few(c) : insert(c))) return true;
        if (waits_ + 1 == W) reserve_node();
        L::set(waiting_->p[waits_ / w], waits_ % w, c);
        if (++waits_ == W) add_waiting();
        return false;
    }
    void pop() {
        if (--front_ == 0) [[unlikely]] {
            if (stored_) refill();
            else if (waits_) refill_from_waiting();
            else limit_ = L::last_code;
        }
    }

    // Fill an empty queue with the n codes that next() returns one by one, in O(n) steps.
    // It stays empty if next() throws.
    template<class Next>
    void assign(std::size_t n, Next next) {
        run_heap built;
        if (n <= front_size) {
            for (; n; --n) built.push(next());
            return swap(built);
        }
        built.resize(front_size, n / W + 2);
        const auto heap = built.waiting_;
        for (std::size_t i = 1; i <= n / W; ++i) {
            for (std::size_t k = 0; k < W; ++k) L::set(heap[i].p[k / w], k % w, next());
            auto x = run::load(heap[i]);
            x.sort();
            x.store(heap[i]);
        }
        built.stored_ = n / W * W;
        for (; built.waits_ < n % W; ++built.waits_) L::set(heap->p[built.waits_ / w], built.waits_ % w, next());
        for (auto i = built.nodes() / 2; i > 0; --i) built.place(i, run::load(heap[i]));
        built.refill();
        swap(built);
    }
};

} // namespace vibes::detail::queue
#endif // VIBES_VECTOR_QUEUE
