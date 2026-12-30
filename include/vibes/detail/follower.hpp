#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <type_traits>
#if defined(__unix__) || defined(__APPLE__)
#include <sched.h> // <thread> would take every program with a hash table longer to compile.
#else
#include <thread>
#endif

namespace vibes::detail {

class follower;
struct alignas(64) follower_list {
    std::atomic<bool> taken{false};
    std::atomic<follower*> first{nullptr};
};

// A local iterator looks into the memory of a hash table, not at the container, so it goes on with its elements when
// that memory moves to another container. But an insertion may replace the memory before the standard lets it end
// iterators. So those iterators are on lists, and a table with new memory tells them. There are several lists,
// because loops over buckets often run on many threads. Without local iterators a program only pays for a look at an
// empty pointer when a table is rebuilt, and has none of this code.
class follower {
    using list = follower_list;
    static void yield() noexcept {
#if defined(__unix__) || defined(__APPLE__)
        ::sched_yield();
#else
        std::this_thread::yield();
#endif
    }
    struct turn {
        list& in;
        explicit turn(list& l) noexcept : in(l) { while (in.taken.exchange(true, std::memory_order_acquire)) yield(); }
        turn(const turn&) = delete;
        ~turn() { in.taken.store(false, std::memory_order_release); }
    };
    static constexpr unsigned count = 8;
    static inline constinit list lists[count]{};
    static inline constinit std::atomic<unsigned> threads{0};

    static unsigned mine() noexcept {
        static thread_local const unsigned n = threads.fetch_add(1, std::memory_order_relaxed) % count;
        return n;
    }

    // What the table knows about its memory. As bytes, because an iterator that is no longer valid can see an
    // address again that now belongs to a table of another type.
    struct note {
        const void* memory = nullptr;
        alignas(std::uint64_t) std::byte table[6 * sizeof(std::uint64_t)];
    };
    static inline constinit std::atomic<void (*)(const void*, const note&) noexcept> listener{nullptr}; // Once there was a local iterator.
    note note_;
    follower *next_ = nullptr, *prev_ = nullptr;
    unsigned list_ = 0;

    void join(const note& n) noexcept {
        if (!listener.load(std::memory_order_relaxed)) listener.store(&tell, std::memory_order_relaxed);
        list_ = mine();
        const turn now(lists[list_]);
        note_ = n;
        prev_ = nullptr;
        next_ = now.in.first.load(std::memory_order_relaxed);
        now.in.first.store(this, std::memory_order_relaxed);
        if (next_) next_->prev_ = this;
    }
    static void tell(const void* before, const note& n) noexcept {
        for (list& l : lists) {
            if (!l.first.load(std::memory_order_relaxed)) continue; // Followers on other threads are of other tables.
            const turn now(l);
            for (follower* f = l.first.load(std::memory_order_relaxed); f; f = f->next_)
                if (f->note_.memory == before) f->note_ = n;
        }
    }
    template<class Table>
    static note note_of(const Table& t) noexcept {
        static_assert(std::is_trivially_copyable_v<Table> && sizeof(Table) <= sizeof(note::table));
        note n;
        n.memory = t.memory();
        std::memcpy(n.table, std::addressof(t), sizeof(Table));
        return n;
    }

protected:
    follower() = default;
    follower(const follower& o) noexcept { if (o.following()) join(o.note_); }
    follower& operator=(const follower& o) noexcept {
        if (this == &o) return *this;
        leave();
        if (o.following()) join(o.note_);
        return *this;
    }
    ~follower() { leave(); }

    template<class Table>
    void follow(const Table& t) noexcept { join(note_of(t)); } // Only one that follows nothing yet.
    bool following() const noexcept { return note_.memory; }
    template<class Table>
    Table table() const noexcept {
        Table t;
        std::memcpy(static_cast<void*>(std::addressof(t)), note_.table, sizeof(Table));
        return t;
    }
    void leave() noexcept {
        if (!note_.memory) return;
        const turn now(lists[list_]);
        if (prev_) prev_->next_ = next_;
        else now.in.first.store(next_, std::memory_order_relaxed);
        if (next_) next_->prev_ = prev_;
        note_.memory = nullptr;
    }

public:
    // The elements of a table are now in other memory.
    template<class Table>
    static void rebuilt(const Table& before, const Table& now) noexcept {
        // First the question that release() asks as well, so a new table pays nothing.
        if (before.allocated()) if (auto* const tells = listener.load(std::memory_order_relaxed)) [[unlikely]] tells(before.memory(), note_of(now));
    }
};

// The hash function of a container, for iterators that can outlive it. Unlike some functions it can always be
// assigned, and it takes no space if it has no state.
template<class Hash, bool = std::is_empty_v<Hash> && std::is_nothrow_default_constructible_v<Hash>>
struct hash_copy {
    hash_copy() = default;
    explicit hash_copy(const Hash&) noexcept {}
    Hash hash() const { return Hash(); }
};
template<class Hash>
class hash_copy<Hash, false> {
    std::optional<Hash> h_;

public:
    hash_copy() = default;
    explicit hash_copy(const Hash& h) : h_(h) {}
    hash_copy(const hash_copy&) = default;
    hash_copy& operator=(const hash_copy& o) {
        if (this == &o) return *this;
        h_.reset();
        if (o.h_) h_.emplace(*o.h_);
        return *this;
    }
    const Hash& hash() const { return *h_; }
};
struct no_hash {
    no_hash() = default;
    explicit no_hash(const auto&) noexcept {}
    no_hash hash() const noexcept { return {}; }
};

} // namespace vibes::detail
