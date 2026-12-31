#pragma once

#include <vibes/detail/quiet.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <thread>
#include <utility>
#if defined(__linux__)
#include <sys/mman.h>
#if defined(__GLIBC__) && __has_include(<sys/single_threaded.h>)
#include <sys/single_threaded.h>
#define VIBES_LOCAL_GLIBC 1
#endif
#include <unistd.h>
#endif
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define VIBES_LOCAL_ASAN 1
#endif
#endif
#if defined(VIBES_LOCAL_ASAN) || defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
#endif

#if defined(__linux__) && defined(MREMAP_MAYMOVE) && UINTPTR_MAX > 0xffffffffu
#define VIBES_LOCAL_REGIONS 1
#else
#define VIBES_LOCAL_REGIONS 0
#endif

namespace vibes {
namespace detail {
inline constexpr std::size_t large_page = 2 * 1024 * 1024;
inline constexpr std::size_t large_array = 8 * large_page;
}
#if VIBES_LOCAL_REGIONS
namespace detail::local {
// Each 2 MiB region serves one size class. Its aligned base recovers
// the metadata without a per-object header. Only the producer thread
// touches the list of available regions and the list of recycled slots.
// The size supplied to deallocate selects the same class as allocate.

inline void unpoison([[maybe_unused]] void* p, [[maybe_unused]] std::size_t n) noexcept {
#if defined(VIBES_LOCAL_ASAN) || defined(__SANITIZE_ADDRESS__)
    __asan_unpoison_memory_region(p, n);
#endif
}
inline void poison([[maybe_unused]] void* p, [[maybe_unused]] std::size_t n) noexcept {
#if defined(VIBES_LOCAL_ASAN) || defined(__SANITIZE_ADDRESS__)
    __asan_poison_memory_region(p, n);
#endif
}
[[noreturn]] inline void failed() {
#if defined(__cpp_exceptions)
    throw std::bad_alloc();
#else
    std::terminate();
#endif
}

inline constexpr std::size_t extent = large_page;
inline constexpr std::uintptr_t mask = extent - 1;
inline constexpr std::size_t page_request = extent - 4095;
static_assert(std::has_single_bit(extent));

inline void* raw_map(std::size_t bytes) {
    void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) failed();
    return p;
}
inline void* aligned(std::size_t bytes) {
    // A final partial page also rounds up to a full extent.
    if (((bytes - 1) & mask) >= page_request - 1) {
        auto* p = raw_map(bytes);
        if (!(reinterpret_cast<std::uintptr_t>(p) & mask)) return p;
        (void)::munmap(p, bytes);
    }
    // Padding costs address space only. Release it before touching any
    // of the mapping. The caller has limited bytes to PTRDIFF_MAX.
    const long page_size = ::sysconf(_SC_PAGESIZE);
    if (page_size <= 0 || !std::has_single_bit(static_cast<unsigned long>(page_size))
        || static_cast<unsigned long>(page_size) > extent) failed();
    const auto m = static_cast<std::size_t>(page_size) - 1;
    const auto size = (bytes + m) & ~m;
    auto* all = static_cast<std::byte*>(raw_map(size + extent));
    const auto pad = -reinterpret_cast<std::uintptr_t>(all) & mask;
    if (pad) (void)::munmap(all, pad);
    (void)::munmap(all + pad + size, extent - pad);
    return all + pad;
}
inline void* advise(void* p, std::size_t bytes) noexcept {
#ifdef MADV_HUGEPAGE
    if (bytes >= page_request) (void)::madvise(p, bytes, MADV_HUGEPAGE);
#endif
    return ::new (p) std::byte[bytes];
}
inline void* map(std::size_t bytes) {
    return advise(bytes >= page_request ? aligned(bytes) : raw_map(bytes), bytes);
}

// Read on every operation. A program may create its first thread
// while an existing container still has blocks.
inline bool alone() noexcept {
#if defined(VIBES_LOCAL_GLIBC)
    return __libc_single_threaded;
#else
    return false;
#endif
}

// Exact multiples of 16 through 1 KiB, then 16 steps per doubling.
inline constexpr std::size_t maximum = 64 * 1024;
inline constexpr unsigned kinds = 64 + 6 * 16;
inline constexpr unsigned spare_count = 64;

inline unsigned kind(std::size_t bytes) noexcept {
    const auto n = static_cast<unsigned>(bytes - 1);
    if (n < 1024) return n >> 4;
    const auto power = std::bit_width(n) - 1;
    return 64 + 16 * (power - 10) + ((n >> (power - 4)) - 16);
}
inline unsigned stride(unsigned k) noexcept {
    if (k < 64) return (k + 1) * 16;
    return (17 + (k & 15)) << ((k - 64) / 16 + 6);
}

struct page;
struct bin {
    page* active;
    bool repeated;     // This bin has released a nontrivial region before.
    bool shared;       // Enough remote frees to use transfer packets.
    unsigned promoted; // Full regions seen for this size class.
    void push(page* p) noexcept;
    void remove(page* p, std::size_t& kept) noexcept;
};
// Exact-size array reuse between the bin limit and the huge-page threshold.
// One candidate per doubling. A first occurrence records only the size.
struct saved_array {
    void* data;
    std::size_t bytes;
};
struct state {
    std::size_t kept;
    static constexpr int first = std::bit_width(maximum);
    saved_array arrays[std::bit_width(page_request - 1) - first + 1];

    saved_array& array_for(std::size_t bytes) noexcept {
        return arrays[std::bit_width(bytes - 1) - first];
    }
    // Count the high-water mark of retained regions even while they
    // are in use again. Once threads exist, admit less per thread.
    bool fits(std::size_t bytes, unsigned credit = 0) const noexcept {
        const std::size_t limit = alone() ? 4096 * 1024 : 512 * 1024;
        return kept + bytes <= limit + credit;
    }

    std::uint64_t id; // Unlike a thread address, this is never reassigned on thread exit.
    bin bins[kinds];
    std::byte* next;
    unsigned rooms;
};
inline constinit thread_local state* mine;
// Later thread-local or static destructors can still allocate after
// retire has run. Such blocks start detached and have no owner.
inline constinit thread_local bool ended;
inline constinit thread_local void* spare[spare_count];
inline constinit std::atomic<std::uint64_t> ticket{1};

// A page is local until full. The allocating thread owns its links. Other
// threads need only count their frees. When detached, no bin points to it.
struct alignas(64) page {
    page *prev, *next;
    void* free;
    unsigned top, poll, width, live;
    unsigned charged; // Read and written only by the owner of the bin.
    bool sealed, huge, transfer, cacheable;
    std::uint64_t owner;
    // Hidden inline symbols in two shared libraries can each issue
    // ticket 1. Only the issuer may edit its thread's local bin links.
    const void* issuer = &ticket;
    // live excludes local returns. The low bits of refs exclude both
    // local and remote returns and include any in-progress claim.
    // The last remote return can discard cold memory even when the
    // producer is idle. Clearing excludes a concurrent claim from the
    // reset. Detached means no list points here, so the last return
    // owns the mapping. Keep this line separate from the bump cursor.
    alignas(64) std::atomic<unsigned> refs;

    static page* of(const void* p) noexcept {
        return reinterpret_cast<page*>(reinterpret_cast<std::uintptr_t>(p) & ~mask);
    }
    void* at(unsigned offset) noexcept { return reinterpret_cast<std::byte*>(this) + offset; }
    void release() noexcept {
        unpoison(this, extent);
        (void)::munmap(this, extent);
    }

    static constexpr unsigned detached = 1u << 31, clearing = 1u << 30;
    // A transfer packet has one owner until the bump limit. During
    // this interval only the consumers update refs. The owner settles
    // all claims at once before relinquishing its last reference.
    static constexpr unsigned credit = 1u << 20;
    void complete() noexcept;

    // Retain a place before accessing any field that a final return may
    // reset. The thread owning the bin alone touches its links.
    void claim() noexcept {
        if (transfer) return;
        if (alone()) refs.store(refs.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        else if (refs.fetch_add(1, std::memory_order_acquire) & clearing) {
            while (refs.load(std::memory_order_acquire) & clearing) std::this_thread::yield();
        }
    }
    bool drop() noexcept {
        if (transfer) return !live;
        if (!alone()) return refs.fetch_sub(1, std::memory_order_acq_rel) == 1;
        const auto rest = refs.load(std::memory_order_relaxed) - 1;
        refs.store(rest, std::memory_order_relaxed);
        return rest == 0;
    }
    void reset() noexcept {
        free = nullptr;
        live = 0;
        top = sizeof(page);
    }
    void remote() noexcept {
        if (transfer) {
            if (refs.fetch_sub(1, std::memory_order_acq_rel) == detached + 1) complete();
            return;
        }
        auto n = refs.load(std::memory_order_relaxed);
        for (;;) {
            if (n == 1) {
                if (!refs.compare_exchange_weak(n, clearing, std::memory_order_acq_rel)) continue;
                // An entire huge page may be resident even after only
                // the first few bytes have been written.
                if (huge || top > 65536)
                    (void)::madvise(at(4096), (huge ? extent : top) - 4096, MADV_DONTNEED);
                reset();
                refs.fetch_sub(clearing, std::memory_order_release);
            } else {
                if (!refs.compare_exchange_weak(n, n - 1, std::memory_order_acq_rel)) continue;
                if (n == detached + 1) complete();
            }
            return;
        }
    }
    void seal() noexcept {
        sealed = true;
        const unsigned bias = transfer ? credit - live : 1;
        if (refs.fetch_add(detached - bias, std::memory_order_acq_rel) == bias) complete();
    }
    // A block freed locally can reopen a full region, provided no
    // remote return has left a hole that is absent from the free list.
    bool resume() noexcept {
        if (transfer) return false;
        unsigned expected = detached + live;
        if (!refs.compare_exchange_strong(expected, live, std::memory_order_acquire)) return false;
        sealed = false;
        return true;
    }
    void recycle(void* ptr) noexcept {
        unpoison(ptr, sizeof(void*));
        std::memcpy(ptr, &free, sizeof(void*));
        free = ptr;
        poison(ptr, width);
    }
};
static_assert(sizeof(page) == 128);
inline void bin::push(page* p) noexcept {
    if (active) active->prev = p;
    p->prev = nullptr;
    p->next = active;
    active = p;
}
inline void bin::remove(page* p, std::size_t& kept) noexcept {
    kept -= std::exchange(p->charged, 0u);
    (p->prev ? p->prev->next : active) = p->next;
    if (p->next) p->next->prev = p->prev;
}

inline constexpr unsigned packet = 32768;
inline constexpr unsigned slots = 16;
struct alignas(64) slot { std::atomic<page*> free; };
// Bounded process-wide exchange of empty transfer packets. A page
// in the exchange has no links and may be reused for a different size.
inline constinit slot exchange[slots]{};
struct retire { ~retire(); };
inline void attach() noexcept {
    static thread_local retire cleanup;
    (void)cleanup;
}
inline void page::complete() noexcept {
    if (transfer && !ended) {
        if (!mine) attach();
        for (unsigned i = 0; i < slots; ++i) {
            page* empty = nullptr;
            auto& free_slot = exchange[i].free;
            if (!free_slot.load(std::memory_order_relaxed) &&
                free_slot.compare_exchange_strong(empty, this, std::memory_order_release)) return;
        }
    }
    release();
}
inline page* receive() noexcept {
    for (unsigned i = 0; i < slots; ++i) {
        auto& free_slot = exchange[i].free;
        if (free_slot.load(std::memory_order_relaxed)) {
            if (page* p = free_slot.exchange(nullptr, std::memory_order_acquire)) {
                unpoison(p, packet);
                return p;
            }
        }
    }
    return nullptr;
}

inline retire::~retire() {
    ended = true;
    if (auto* s = std::exchange(mine, nullptr)) {
        // A spare still counts as a live slot. The next allocation of
        // this class must use it before it can seal the region.
        for (auto& slot : spare)
            if (void* q = std::exchange(slot, nullptr))
                page::of(q)->refs.fetch_sub(1, std::memory_order_release);
        for (auto& b : s->bins) {
            auto* p = b.active;
            while (p) {
                p->claim();
                std::exchange(p, p->next)->seal();
            }
        }
        if (s->rooms) (void)::munmap(s->next, s->rooms * extent);
        for (auto block : s->arrays) if (block.data) {
            unpoison(block.data, block.bytes);
            (void)::munmap(block.data, block.bytes);
        }
        delete s;
    }
    // A bounded pass cannot be kept alive by other producers.
    for (auto& slot : exchange) {
        if (auto* p = slot.free.exchange(nullptr, std::memory_order_acquire)) p->release();
    }
}
[[gnu::noinline]] inline state* start() {
    auto* s = new state{};
    s->id = ticket.fetch_add(1, std::memory_order_relaxed);
    attach();
    return mine = s;
}

inline constexpr unsigned interval = 16 * 1024;
inline page* make_page(unsigned k, std::uint64_t owner, bool huge, bool transfer) {
    void* p = transfer ? receive() : nullptr;
    // Reserve several adjacent regions with one syscall. No page is
    // faulted in for the unused tail of this virtual reservation.
    if (!p && !huge && mine) {
        if (!mine->rooms) {
            // Kernels often align large mappings. A small or misaligned
            // address space can still provide the next region on its own.
            constexpr unsigned reserve = 8;
            constexpr auto bytes = reserve * extent;
            void* q = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (q != MAP_FAILED) {
                if (reinterpret_cast<std::uintptr_t>(q) & mask) (void)::munmap(q, bytes);
                else {
                    mine->next = static_cast<std::byte*>(q);
                    mine->rooms = reserve;
#ifdef MADV_HUGEPAGE
                    (void)::madvise(q, bytes, MADV_NOHUGEPAGE);
#endif
                }
            }
        }
        if (mine->rooms) {
            p = mine->next;
            mine->next += extent;
            --mine->rooms;
        }
    }
    if (!p) {
        p = aligned(extent);
#ifdef MADV_HUGEPAGE
        (void)::madvise(p, extent, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
#endif
    }
    auto* s = ::new (p) page{};
    s->refs.store(transfer ? page::credit : 1, std::memory_order_relaxed);
    s->top = sizeof(page);
    s->width = stride(k);
    s->poll = transfer ? packet : std::max<unsigned>(interval, sizeof(page) + s->width);
    s->huge = huge;
    s->transfer = transfer;
    s->cacheable = !transfer && !huge && k < spare_count;
    s->owner = owner;
    return s;
}
[[gnu::noinline]] inline page* refill(unsigned k, state* cache) {
    if (!cache) {
        if (ended) {
            auto* p = make_page(k, 0, false, false);
            p->refs.store(page::detached + 1, std::memory_order_relaxed);
            return p;
        }
        cache = start();
    }
    auto& b = cache->bins[k];
    bool huge = false;
    while (auto* p = b.active) {
        if (p->free || p->top + p->width <= p->poll) return p;
        if (!p->transfer) {
            // The producer has claimed one place for this operation.
            // Compare counts at intervals instead of polling each time.
            const auto pending = p->live + 1 - p->refs.load(std::memory_order_relaxed);
            if (pending >= 2 && pending * 4 >= p->live) b.shared = p->width <= packet / 4;
            else if (p->top + p->width <= extent) {
                p->poll = std::min<unsigned>(extent, p->poll + std::max(interval, p->width));
                return p;
            } else huge = ++b.promoted >= (p->width > 1024 ? 2 : 6);
        }
        b.remove(p, cache->kept);
        p->seal();
        if (b.active) b.active->claim();
    }
    auto* p = make_page(k, cache->id, huge && !b.shared, b.shared);
    b.push(p);
    return p;
}

[[gnu::noinline]] inline void* take(std::size_t bytes) {
    if (bytes - 1 >= maximum) [[unlikely]] {
        if (!bytes) return ::operator new(0);
        if (bytes < page_request && mine) {
            auto& block = mine->array_for(bytes);
            if (block.data && block.bytes == bytes) {
                mine->kept -= bytes;
                auto* p = std::exchange(block.data, nullptr);
                unpoison(p, bytes);
                return ::new (p) std::byte[bytes];
            }
        }
        return map(bytes);
    }
    const auto k = kind(bytes);
    state* s = mine;
    page* p = s ? s->bins[k].active : nullptr;
    if (p) p->claim();
    if (!p || (!p->free && p->top + p->width > p->poll)) [[unlikely]] p = refill(k, s);
    ++p->live;
    void* result = p->free;
    if (result) {
        unpoison(result, sizeof(void*));
        std::memcpy(&p->free, result, sizeof(void*));
    } else {
        result = p->at(p->top);
        p->top += p->width;
    }
    unpoison(result, bytes);
    return ::new (result) std::byte[bytes];
}

[[gnu::noinline]] inline void give(void* ptr, std::size_t bytes) noexcept {
    if (bytes - 1 >= maximum) [[unlikely]] {
        if (!bytes) return ::operator delete(ptr);
        if (bytes < page_request && mine) {
            auto& block = mine->array_for(bytes);
            if (!block.data) {
                if (std::exchange(block.bytes, bytes) == bytes && mine->fits(bytes)) {
                    mine->kept += bytes;
                    block.data = ptr;
                    poison(ptr, bytes);
                    return;
                }
            }
        }
        (void)::munmap(ptr, bytes);
        return;
    }
    page* p = page::of(ptr);
    state* s = mine;
    if (!s || p->issuer != &ticket || p->owner != s->id) [[unlikely]] {
        poison(ptr, bytes);
        return p->remote();
    }
    if (p->sealed) {
        if (!p->resume()) {
            poison(ptr, bytes);
            return p->remote();
        }
        s->bins[kind(bytes)].push(p);
    }
    if (p->cacheable) {
        auto& slot = spare[(bytes - 1) >> 4];
        if (!slot && p->top <= 4096) {
            slot = ptr;
            poison(ptr, p->width);
            return;
        }
    }
    --p->live;
    p->recycle(ptr);
    if (p->drop()) {
        if (p->top > 16384 || p->huge || p->prev || p->next) {
            auto& b = s->bins[kind(bytes)];
            // Keep at most one ordinary region per bin. Repeated
            // lifetimes can then reuse its pages without new faults.
            if (!p->transfer && !p->huge && !p->prev && !p->next
                && std::exchange(b.repeated, true) && s->fits(p->top, p->charged)) {
                const auto high = std::max(p->charged, p->top);
                s->kept += high - std::exchange(p->charged, high);
                return p->reset();
            }
            b.remove(p, s->kept);
            if (p->transfer) b.shared = false;
            return p->release();
        }
        p->reset();
    }
}
} // namespace detail::local
#endif

// Stateless, explicit opt-in. Equal instances can release one another's
// storage on any thread. Keep std::allocator for over-aligned objects and
// for platforms without the Linux mapping facilities used by this policy.
template<class T>
struct local_allocator {
    using value_type = T;
    local_allocator() noexcept = default;
    template<class U> local_allocator(const local_allocator<U>&) noexcept {}

    [[nodiscard]] T* allocate(std::size_t n) {
#if VIBES_LOCAL_REGIONS
        if constexpr (alignof(T) <= 16) {
            if (n > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(T))
                detail::local::failed();
            const auto bytes = n * sizeof(T);
            if (bytes - 1 < detail::local::spare_count * 16) {
                auto& slot = detail::local::spare[(bytes - 1) >> 4];
                if (void* p = std::exchange(slot, nullptr)) {
                    detail::local::unpoison(p, bytes);
                    return static_cast<T*>(static_cast<void*>(::new (p) std::byte[bytes]));
                }
            }
            return static_cast<T*>(detail::local::take(bytes));
        }
#endif
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
#if VIBES_LOCAL_REGIONS
        if constexpr (alignof(T) <= 16) {
            const auto bytes = n * sizeof(T);
            return detail::local::give(p, bytes);
        }
#endif
        std::allocator<T>().deallocate(p, n);
    }

#if VIBES_LOCAL_REGIONS
    static T* grow(T* p, std::size_t from, std::size_t to) noexcept requires std::is_trivially_copyable_v<T> {
        if (alignof(T) > 16 || to <= from ||
            to > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(T)) return nullptr;
        const auto old_bytes = from * sizeof(T);
        const auto bytes = to * sizeof(T);
        if (old_bytes < detail::large_array) return nullptr;
        // Only independently mapped, movable arrays reach here. On
        // failure the original mapping and all its elements are intact.
        void* q = ::mremap(p, old_bytes, bytes, MREMAP_MAYMOVE);
        if (q == MAP_FAILED) return nullptr;
        return static_cast<T*>(detail::local::advise(q, bytes));
    }
#endif
    template<class U> bool operator==(const local_allocator<U>&) const noexcept { return true; }
};

namespace detail {
template<class T> inline constexpr bool std_allocator<local_allocator<T>> = true;
}
} // namespace vibes

#undef VIBES_LOCAL_ASAN
#undef VIBES_LOCAL_REGIONS
#undef VIBES_LOCAL_GLIBC
