#pragma once

#include "detail/quiet.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <new>
#include <type_traits>
#include <utility>
#if defined(__linux__)
#include <sys/mman.h>
#endif

// Two allocators for containers whose use is known, for instance from a recording
// (tools/profile). Both work with std's containers too.
//
//   pool_allocator   many containers with a few elements each
//   huge_allocator   a few containers with many megabytes
//
// Neither has any state, so containers can be swapped, moved and merged as with
// std::allocator, and another thread may free what this one allocated.
// vibes/pooled.hpp and vibes/huge.hpp have all our containers with them.
//
// Built with the address or memory sanitizer, both only call operator new, so that
// the sanitizer sees every block.
#if defined(__SANITIZE_ADDRESS__)
#define VIBES_PLAIN_ALLOCATORS 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(memory_sanitizer)
#define VIBES_PLAIN_ALLOCATORS 1
#endif
#endif
#ifndef VIBES_PLAIN_ALLOCATORS
#define VIBES_PLAIN_ALLOCATORS 0
#endif

namespace vibes {
namespace detail::memory {

[[noreturn, gnu::cold, gnu::noinline]] inline void none_left() {
#if defined(__cpp_exceptions)
    throw std::bad_alloc();
#else
    std::abort();
#endif
}

// ------------------------------------------------------------- huge pages

inline constexpr std::size_t huge_page = std::size_t{2} << 20;

// Whole huge pages, unless that would leave more than a quarter of the last one unused.
// 64 KB is a multiple of the small pages of every system.
constexpr std::size_t mapped_size(std::size_t bytes) noexcept {
    const std::size_t whole = (bytes + huge_page - 1) / huge_page * huge_page;
    return whole - bytes <= huge_page / 4 ? whole : (bytes + 65535) / 65536 * 65536;
}

// Memory that starts at a huge page. Linux is asked to use huge pages for it, which
// is only advice: without them everything works the same.
inline void* map(std::size_t bytes) {
#if defined(__linux__)
    if (bytes > std::numeric_limits<std::ptrdiff_t>::max() - 2 * huge_page) none_left();
    const std::size_t size = mapped_size(bytes);
    void* const all = ::mmap(nullptr, size + huge_page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (all == MAP_FAILED) none_left();
    auto* const from = static_cast<std::byte*>(all);
    const std::size_t before = (huge_page - reinterpret_cast<std::uintptr_t>(from) % huge_page) % huge_page;
    if (before) ::munmap(from, before);
    ::munmap(from + before + size, huge_page - before);
    ::madvise(from + before, size / huge_page * huge_page, MADV_HUGEPAGE);
    return from + before;
#else
    return ::operator new(bytes, std::align_val_t(huge_page));
#endif
}
inline void unmap(void* p, std::size_t bytes) noexcept {
#if defined(__linux__)
    ::munmap(p, mapped_size(bytes));
#else
    ::operator delete(p, std::align_val_t(huge_page));
#endif
}

// ------------------------------------------------------------------- pool

#ifndef VIBES_POOL_MOST_BYTES
#define VIBES_POOL_MOST_BYTES 1024
#endif

// 16 to 64 bytes in steps of 16, and then four sizes for each doubling.
constexpr unsigned kind_of(std::size_t bytes) noexcept {
    if (bytes <= 64) return static_cast<unsigned>((bytes + 15) / 16);
    const int e = std::bit_width(bytes - 1) - 1;
    return static_cast<unsigned>(4 * (e - 6) + 1) + static_cast<unsigned>((bytes - 1) >> (e - 2));
}
constexpr std::size_t size_of(unsigned kind) noexcept {
    if (kind <= 4) return kind * std::size_t{16};
    return std::size_t{5 + (kind - 5) % 4} << ((kind - 5) / 4 + 4);
}

// Free blocks of a few sizes, for each thread. They are cut from larger pieces, so
// they need no header and lie close together. A thread that has many free blocks of
// one size passes them on through the central lists, where the others look first when
// they have none. It has two lists of each size, so that a full or an empty one doesn't
// send it to the lock each time when it takes and frees blocks in turns. Memory is kept for the next container and not given back.
struct pool {
    static constexpr std::size_t most = VIBES_POOL_MOST_BYTES;
    static constexpr unsigned kinds = kind_of(most) + 1;
    static_assert(most >= 64 && most <= 64 * 1024 && size_of(kinds - 1) == most);

    static constexpr std::size_t chunk = 64 * 1024; // What a thread cuts blocks from.
    // How many free blocks a list has before a thread starts another one.
    static constexpr std::uint32_t enough(unsigned kind) noexcept { return static_cast<std::uint32_t>(chunk / size_of(kind)); }

    struct block {
        block* next;
        block* next_batch; // Only in the first of a batch.
    };
    struct list {
        block* first;
        std::uint32_t room; // For so many more. 0 at first, so that the first block to come takes the slow path.
    };
    // Plain data, so that it can be used until the thread ends, also by the destructors of
    // other thread_local and static objects.
    struct local {
        list lists[kinds];
        block* spare[kinds]; // Full lists.
        std::byte* at;
        std::size_t left;
        bool ended; // Everything has been handed over, and new blocks go straight to the others.
    };
    struct center {
        std::mutex lock;
        block* batches[kinds] = {};
        std::byte* piece = nullptr;
        std::size_t left = 0, total = 0;
        std::byte* new_chunk() {
            if (!left) {
                // Small programs should not pay for a huge page.
                const std::size_t size = total < huge_page ? chunk : huge_page;
                piece = static_cast<std::byte*>(size == chunk ? ::operator new(chunk) : map(huge_page));
                left = size;
                total += size;
            }
            left -= chunk;
            return std::exchange(piece, piece + chunk);
        }
    };
    // Never destroyed, because static containers may still use it at the end.
    static center& central() {
        static center& c = *new center;
        return c;
    }
    static inline thread_local constinit local mine{};

    // Hands over what a thread has when it ends.
    struct farewell {
        ~farewell() {
            center& c = central();
            const std::lock_guard hold(c.lock);
            for (unsigned k = 1; k < kinds; ++k) {
                for (block* const b : {mine.lists[k].first, mine.spare[k]}) if (b) b->next_batch = std::exchange(c.batches[k], b);
                mine.lists[k] = {};
                mine.spare[k] = nullptr;
            }
            cut_up(c);
            mine.ended = true;
        }
        void here() const noexcept {}
    };
    static void wait_for_end() {
        static thread_local farewell at_end;
        at_end.here();
    }

    static std::byte* cut(std::size_t size) noexcept {
        mine.left -= size;
        return std::exchange(mine.at, mine.at + size);
    }
    // Makes blocks of what is left, as large as possible, and hands them over.
    static void cut_up(center& c) noexcept {
        while (mine.left) {
            const unsigned k = mine.left >= most ? kinds - 1 : kind_of(mine.left + 1) - 1;
            c.batches[k] = ::new (static_cast<void*>(cut(size_of(k)))) block{nullptr, c.batches[k]};
        }
    }
    [[gnu::noinline]] static void* get_slowly(unsigned kind) {
        const std::size_t size = size_of(kind);
        if (block* const b = std::exchange(mine.spare[kind], nullptr)) {
            mine.lists[kind] = {b->next, 1};
            return b;
        }
        if (mine.left >= size) return cut(size);
        if (!mine.ended) wait_for_end();
        center& c = central();
        const std::lock_guard hold(c.lock);
        if (block* const b = c.batches[kind]) {
            c.batches[kind] = b->next_batch;
            if (!mine.ended) mine.lists[kind] = {b->next, 1};
            else if (b->next) c.batches[kind] = ::new (static_cast<void*>(b->next)) block{b->next->next, c.batches[kind]}; // One block, and the others stay.
            return b;
        }
        std::byte* const fresh = c.new_chunk();
        cut_up(c); // Too small for this kind.
        mine.at = fresh;
        mine.left = chunk;
        void* const b = cut(size);
        if (mine.ended) cut_up(c);
        return b;
    }
    // The list is full, or this is the first block of this kind that the thread frees.
    [[gnu::noinline]] static void put_slowly(void* p, unsigned kind) noexcept {
        block* pass_on = ::new (p) block{nullptr, nullptr};
        if (!mine.ended) {
            wait_for_end(); // It may never have asked for a block.
            list& l = mine.lists[kind];
            const list full = std::exchange(l, {pass_on, enough(kind) - 1});
            if (!full.first) return;
            pass_on = std::exchange(mine.spare[kind], full.first);
            if (!pass_on) return;
        }
        center& c = central();
        const std::lock_guard hold(c.lock);
        pass_on->next_batch = std::exchange(c.batches[kind], pass_on);
    }

    static void* get(std::size_t bytes) {
        const unsigned kind = kind_of(bytes);
        list& l = mine.lists[kind];
        block* const b = l.first;
        if (!b) [[unlikely]] return get_slowly(kind);
        l.first = b->next;
        ++l.room;
        return b;
    }
    static void put(void* p, std::size_t bytes) noexcept {
        const unsigned kind = kind_of(bytes);
        list& l = mine.lists[kind];
        if (!l.room) [[unlikely]] return put_slowly(p, kind);
        --l.room;
        l.first = ::new (p) block{l.first, nullptr};
    }
};

template<class T, class Source>
struct stateless_allocator {
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using propagate_on_container_move_assignment = std::true_type;
    using is_always_equal = std::true_type;

    [[nodiscard]] T* allocate(std::size_t n) {
        static_assert(sizeof(T) != 0);
        if (n > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(T)) none_left();
        const std::size_t bytes = n * sizeof(T);
        if (Source::takes(bytes, alignof(T))) return static_cast<T*>(Source::get(bytes));
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) return static_cast<T*>(::operator new(bytes, std::align_val_t(alignof(T))));
        else return static_cast<T*>(::operator new(bytes));
    }
    void deallocate(T* p, std::size_t n) noexcept {
        const std::size_t bytes = n * sizeof(T);
        if (Source::takes(bytes, alignof(T))) return Source::put(p, bytes);
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) ::operator delete(p, std::align_val_t(alignof(T)));
        else ::operator delete(p);
    }
};

struct from_pool : pool {
    static constexpr bool takes(std::size_t bytes, std::size_t align) noexcept { return !VIBES_PLAIN_ALLOCATORS && bytes - 1 < most && align <= 16; }
};
struct from_system {
    static constexpr bool takes(std::size_t bytes, std::size_t align) noexcept { return !VIBES_PLAIN_ALLOCATORS && bytes >= huge_page && align <= huge_page; }
    static void* get(std::size_t bytes) { return map(bytes); }
    static void put(void* p, std::size_t bytes) noexcept { unmap(p, bytes); }
};

} // namespace detail::memory

// Blocks of up to 1 KB come from a pool of the thread, and larger ones from operator
// new. Many small containers are destroyed faster, and often filled faster too. It
// keeps freed blocks for containers that need the same size, and never gives memory
// back to the system. So if many containers grow in step, they can need twice as much.
template<class T>
struct pool_allocator : detail::memory::stateless_allocator<T, detail::memory::from_pool> {
    pool_allocator() = default;
    template<class U> constexpr pool_allocator(const pool_allocator<U>&) noexcept {}
    template<class U> friend constexpr bool operator==(const pool_allocator&, const pool_allocator<U>&) noexcept { return true; }
};

// Blocks of 2 MB and more come from the system, on huge pages where Linux allows it
// ("always" or "madvise" in /sys/kernel/mm/transparent_hugepage/enabled), and go back to
// it at once. Smaller ones come from operator new. Our containers take larger blocks
// with this allocator. If the whole program is yours to run, the environment variable
// GLIBC_TUNABLES=glibc.malloc.hugetlb=1 does as much for everything it allocates.
template<class T>
struct huge_allocator : detail::memory::stateless_allocator<T, detail::memory::from_system> {
    huge_allocator() = default;
    template<class U> constexpr huge_allocator(const huge_allocator<U>&) noexcept {}
    template<class U> friend constexpr bool operator==(const huge_allocator&, const huge_allocator<U>&) noexcept { return true; }
};

namespace detail {
template<class T> inline constexpr bool std_allocator<pool_allocator<T>> = true;
template<class T> inline constexpr bool std_allocator<huge_allocator<T>> = true;
template<class T> inline constexpr std::size_t largest_block<huge_allocator<T>> = std::size_t{64} << 20;
} // namespace detail

} // namespace vibes
