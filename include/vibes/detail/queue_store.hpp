#pragma once

#include "failure.hpp"
#include "run_heap.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace vibes {

// Orders elements by one part of them, such as a member: vibes::by<&event::time>. It works
// like any other comparison, also in std::priority_queue. vibes::priority_queue can look
// into it, though, and then keep the keys in its vector heap. The projection has to return
// the same key for the same element every time.
template<auto Projection, class Compare = std::less<>>
struct by {
    template<class T>
    constexpr bool operator()(const T& a, const T& b) const {
        return Compare()(std::invoke(Projection, a), std::invoke(Projection, b));
    }
};

} // namespace vibes

#if VIBES_VECTOR_QUEUE
namespace vibes::detail::queue {

// A store turns elements into the codes of the heap and shows the first one of them.
//
//   whole   The code holds the element.
//   split   The code holds a key and the other half of a small element.
//   slab    The code holds a key and the number of a slot that has the element.

template<class T, class Compare>
struct whole {
    using coder = queue::coder<T, Compare>;
    using code = typename coder::code;
    static constexpr bool owns = false;
    T top{}; // A copy, because priority_queue::top returns a reference.
    void show(const code& c) {
        if constexpr (sizeof(T) == 8 && !std::is_scalar_v<T> && std::is_trivially_copy_constructible_v<T>) {
            // In one piece. A pair that is written in halves and copied whole right after
            // that makes the copy wait until both halves have reached the cache.
            const T x = coder::from(c);
            std::uint64_t all;
            std::memcpy(&all, &x, 8);
            __asm__("" : "+r"(all));
            std::memcpy(static_cast<void*>(&top), &all, 8);
        } else top = coder::from(c);
    }
    const T& first() const noexcept { return top; }
    template<class Heap> code put(const T& x, const Heap&) { return coder::to(x); }
};

template<class T, class Compare> struct key_of { static constexpr bool known = false; };
template<class T, auto Projection, class Compare>
    requires std::invocable<decltype(Projection), const T&>
struct key_of<T, by<Projection, Compare>> {
    using key = std::remove_cvref_t<std::invoke_result_t<decltype(Projection), const T&>>;
    using compare = Compare;
    static constexpr bool known = [] {
        if constexpr (has_code<key, Compare>) return field<key>::bits <= 64;
        else return false;
    }();
    static constexpr bool is_member = std::is_member_object_pointer_v<decltype(Projection)>;
    // Its type is left open because a function can't return some keys, such as an array.
    static auto get(const T& x) { return key(std::invoke(Projection, x)); }
    // Where a member is in x. The compiler knows the answer.
    static std::size_t place(const T& x) {
        if constexpr (is_member) return static_cast<std::size_t>(reinterpret_cast<const volatile char*>(std::addressof(x.*Projection)) - reinterpret_cast<const volatile char*>(std::addressof(x)));
        else return 0;
    }
};

// The key in the high half and something else in the low half.
template<class T, class Compare>
struct key_code {
    using key = typename key_of<T, Compare>::key;
    using coder = queue::coder<key, typename key_of<T, Compare>::compare>;
    static constexpr bool narrow = field<key>::bits <= 32;
    using half = std::conditional_t<narrow, std::uint32_t, std::uint64_t>;
    using code = std::conditional_t<narrow, std::uint64_t, keyed>;
    static code make(half high, half low) {
        if constexpr (narrow) return static_cast<code>(high) << 32 | low;
        else return {{high, low}};
    }
    static half high(const code& c) { if constexpr (narrow) return static_cast<half>(c >> 32); else return c.high; }
    static half low(const code& c) { if constexpr (narrow) return static_cast<half>(c); else return c.low; }
};

template<class T, class Compare>
struct split : key_code<T, Compare> {
    using base = key_code<T, Compare>;
    using typename base::half, typename base::code, typename base::coder;
    static constexpr bool owns = false;
    static constexpr bool eager = std::is_trivially_default_constructible_v<T>;
    union { T top; };

    split() noexcept {
        if constexpr (eager) std::construct_at(std::addressof(top));
    }
    void show(const code& c) {
        half parts[2];
        const auto at = key_of<T, Compare>::place(top) / sizeof(half);
        const auto key = coder::from(static_cast<typename coder::code>(base::high(c)));
        std::memcpy(&parts[at], &key, sizeof(half));
        parts[1 - at] = base::low(c);
        std::memcpy(static_cast<void*>(std::addressof(top)), parts, sizeof(T));
    }
    const T& first() const noexcept { return top; }
    template<class Heap> code put(const T& x, const Heap& heap) {
        // show() needs a live object to locate the key. Avoid calling a user
        // constructor when creating or moving an empty queue.
        if constexpr (!eager) if (heap.empty()) std::construct_at(std::addressof(top), x);
        half parts[2];
        std::memcpy(parts, std::addressof(x), sizeof(T));
        return base::make(coder::to(key_of<T, Compare>::get(x)), parts[1 - key_of<T, Compare>::place(x) / sizeof(half)]);
    }
};
// The key has to be a member that fills one half. Its alignment shows that it doesn't lie
// across the middle, as a pair of short between two others would.
template<class T, class Compare, class Key = typename key_of<T, Compare>::key, class Half = typename key_code<T, Compare>::half>
inline constexpr bool can_split = std::is_trivially_copyable_v<T> && key_of<T, Compare>::is_member &&
                                  (std::is_trivially_default_constructible_v<T> || std::is_trivially_copy_constructible_v<T>) &&
                                  sizeof(T) == 2 * sizeof(Half) && sizeof(Key) == sizeof(Half) && alignof(Key) == sizeof(Half) && alignof(T) >= sizeof(Half);

template<class T, class Compare>
class slab : key_code<T, Compare> {
    using base = key_code<T, Compare>;
    using index = std::uint32_t;
    union slot {
        T value;
        index next; // of the free ones
        slot() {}
        ~slot() {}
    };
    static constexpr index none = std::numeric_limits<index>::max();
    slot* slots_ = nullptr;
    index room_ = 0, used_ = 0; // Slots from used_ on have never been taken.
    index free_ = none, first_ = 0;

    static index slot_of(const typename base::code& c) { return static_cast<index>(base::low(c)); }
    static slot* allocate(index n) { return std::allocator<slot>().allocate(n); }
    void release() noexcept { if (slots_) std::allocator<slot>().deallocate(slots_, room_); }
    // Puts copies made by 'make' into the slots 'to' of all elements in the heap.
    template<class Heap, class Make>
    static void fill(slot* to, const Heap& heap, Make make) {
        std::size_t made = 0;
        VIBES_TRY {
            heap.each([&](const auto& c) { make(to[slot_of(c)], slot_of(c)); ++made; });
        } VIBES_CATCH(...) {
            heap.each([&](const auto& c) { if (made) { --made; std::destroy_at(std::addressof(to[slot_of(c)].value)); } });
            VIBES_THROW_AGAIN;
        }
    }
    template<class Heap, class U>
    VIBES_SORT_APART index grow(U&& x, const Heap& heap) {
        if (room_ == none) detail::fail<std::length_error>("vibes::priority_queue has too many elements");
        const index room = room_ == 0 ? 4 : room_ > none / 2 ? none : 2 * room_;
        const auto to = allocate(room);
        VIBES_TRY {
            // x may be one of the elements, so it goes first.
            std::construct_at(std::addressof(to[used_].value), std::forward<U>(x));
            if constexpr (std::is_trivially_copyable_v<T>) {
                if (used_) std::memcpy(static_cast<void*>(to), slots_, used_ * sizeof(slot));
            } else {
                VIBES_TRY {
                    fill(to, heap, [&](slot& s, index i) { std::construct_at(std::addressof(s.value), std::move_if_noexcept(slots_[i].value)); });
                } VIBES_CATCH(...) {
                    std::destroy_at(std::addressof(to[used_].value));
                    VIBES_THROW_AGAIN;
                }
                heap.each([&](const auto& c) { std::destroy_at(std::addressof(slots_[slot_of(c)].value)); });
            }
        } VIBES_CATCH(...) {
            std::allocator<slot>().deallocate(to, room);
            VIBES_THROW_AGAIN;
        }
        release();
        slots_ = to;
        room_ = room;
        return used_++;
    }

public:
    using typename base::code;
    static constexpr bool owns = true;

    slab() noexcept = default;
    slab(const slab&) = delete;
    slab& operator=(const slab&) = delete;
    ~slab() { release(); }
    void swap(slab& o) noexcept {
        std::swap(slots_, o.slots_);
        std::swap(room_, o.room_);
        std::swap(used_, o.used_);
        std::swap(free_, o.free_);
        std::swap(first_, o.first_);
    }

    void show(const code& c) noexcept { first_ = slot_of(c); }
    // Elements that leave soon may not be in the cache.
    void expect(const code& c) const noexcept { _mm_prefetch(reinterpret_cast<const char*>(slots_ + slot_of(c)), _MM_HINT_T0); }
    const T& first() const noexcept { return slots_[first_].value; }

    void reserve(std::size_t n) { // of an empty one
        if (n <= room_) return;
        if (n >= none) detail::fail<std::length_error>("vibes::priority_queue has too many elements");
        const auto to = allocate(static_cast<index>(n));
        release();
        slots_ = to;
        room_ = static_cast<index>(n);
    }
    // 'heap' holds the codes of all elements that are here, except when all have been
    // reserved.
    template<class U, class Heap>
    VIBES_SORT_INLINE code put(U&& x, const Heap& heap) {
        const auto key = base::coder::to(key_of<T, Compare>::get(x));
        index i = free_;
        if (i != none) {
            const auto next = slots_[i].next;
            VIBES_TRY {
                std::construct_at(std::addressof(slots_[i].value), std::forward<U>(x));
            } VIBES_CATCH(...) {
                slots_[i].next = next;
                VIBES_THROW_AGAIN;
            }
            free_ = next;
        } else if (used_ < room_) {
            std::construct_at(std::addressof(slots_[used_].value), std::forward<U>(x));
            i = used_++;
        } else i = grow(std::forward<U>(x), heap);
        return base::make(key, i);
    }
    void drop(index i) noexcept {
        std::destroy_at(std::addressof(slots_[i].value));
        slots_[i].next = free_;
        free_ = i;
    }
    void drop(const code& c) noexcept { drop(slot_of(c)); }
    T& at(const code& c) noexcept { return slots_[slot_of(c)].value; }
    void drop_first() noexcept { drop(first_); }
    // All slots that were taken have been dropped, or 'left' says how many of the first ones
    // have not.
    void clear(bool left = false) noexcept {
        if (left) for (index i = 0; i < used_; ++i) std::destroy_at(std::addressof(slots_[i].value));
        used_ = 0;
        free_ = none;
    }
    template<class Heap>
    void destroy(const Heap& heap) noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) heap.each([&](const auto& c) { std::destroy_at(std::addressof(slots_[slot_of(c)].value)); });
    }
    // Copy the elements of an equal heap into the same slots.
    template<class Heap>
    void copy(const slab& o, const Heap& heap) {
        if (heap.empty()) return;
        slab made;
        made.reserve(o.used_);
        if constexpr (std::is_trivially_copyable_v<T>) std::memcpy(static_cast<void*>(made.slots_), o.slots_, o.used_ * sizeof(slot));
        else {
            fill(made.slots_, heap, [&](slot& s, index i) { std::construct_at(std::addressof(s.value), std::as_const(o.slots_[i].value)); });
            for (index i = o.free_; i != none; i = o.slots_[i].next) made.slots_[i].next = o.slots_[i].next;
        }
        made.used_ = o.used_;
        made.free_ = o.free_;
        made.first_ = o.first_;
        swap(made);
    }
};

template<class T, class Compare, bool Whole = has_code<T, Compare>>
struct pick_store { using type = void; };
template<class T, class Compare>
struct pick_store<T, Compare, true> { using type = whole<T, Compare>; };
template<class T, class Compare> requires key_of<T, Compare>::known
struct pick_store<T, Compare, false> { using type = std::conditional_t<can_split<T, Compare>, split<T, Compare>, slab<T, Compare>>; };
template<class T, class Compare>
using store = typename pick_store<T, Compare>::type;

} // namespace vibes::detail::queue
#endif // VIBES_VECTOR_QUEUE
