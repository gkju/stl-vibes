// The blocks that the allocators hand out: sizes, alignment, that no two overlap, and
// what happens to them when threads free each other's blocks, or end.
#include "check.hpp"

#include <vibes/allocators.hpp>

#include <atomic>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace memory = vibes::detail::memory;
using memory::pool;
using bytes = vibes::pool_allocator<char>;

constexpr bool sizes() {
    for (std::size_t n = 1; n <= pool::most; ++n) {
        const unsigned k = memory::kind_of(n);
        if (k == 0 || k >= pool::kinds) return false;
        if (memory::size_of(k) < n || (k > 1 && memory::size_of(k - 1) >= n)) return false; // The smallest that fits.
        if (memory::size_of(k) % 16) return false;
    }
    for (std::size_t n = memory::huge_page; n < 9 * memory::huge_page; n += 12345) {
        const std::size_t m = memory::mapped_size(n);
        if (m < n || m - n >= memory::huge_page / 4 + 65536 || m % 65536) return false;
    }
    return true;
}
static_assert(sizes());

struct piece { char* at; std::size_t size; char fill; };
void write(const piece& p) { std::memset(p.at, p.fill, p.size); }
void check(const piece& p) { for (std::size_t i = 0; i < p.size; ++i) CHECK(p.at[i] == p.fill); }

// A block that overlaps another one would change its content.
template<class A>
void random_blocks(unsigned seed, std::size_t largest, int steps) {
    A a;
    std::mt19937 rng(seed);
    std::vector<piece> live;
    for (int i = 0; i < steps; ++i) {
        if (live.size() < 2 || (rng() % 5 < 3 && live.size() < 500)) {
            const std::size_t n = rng() % (rng() % 4 ? std::min<std::size_t>(largest, 1100) : largest) + 1;
            live.push_back({a.allocate(n), n, static_cast<char>(rng())});
            CHECK(reinterpret_cast<std::uintptr_t>(live.back().at) % 16 == 0);
            write(live.back());
        } else {
            std::swap(live[rng() % live.size()], live.back());
            check(live.back());
            a.deallocate(live.back().at, live.back().size);
            live.pop_back();
        }
    }
    for (const auto& p : live) check(p), a.deallocate(p.at, p.size);
}

std::size_t total() {
    const std::lock_guard hold(pool::central().lock);
    return pool::central().total;
}

// One thread only allocates and another one only frees. The blocks have to come back.
void hand_over() {
    const std::size_t before = total();
    std::mutex lock;
    std::deque<piece> queue;
    std::atomic<bool> done = false;
    std::atomic<std::size_t> waiting = 0;
    std::thread consumer([&] {
        while (true) {
            const bool last = done;
            std::deque<piece> mine;
            { const std::lock_guard hold(lock); mine.swap(queue); }
            waiting -= mine.size();
            for (const auto& p : mine) check(p), bytes().deallocate(p.at, p.size);
            if (last && mine.empty()) return;
        }
    });
    std::mt19937 rng(5);
    for (int i = 0; i < 400000; ++i) {
        while (waiting > 2000) std::this_thread::yield();
        const std::size_t n = 200 + rng() % 57; // All of one kind.
        const piece p{bytes().allocate(n), n, static_cast<char>(i)};
        write(p);
        const std::lock_guard hold(lock);
        queue.push_back(p);
        ++waiting;
    }
    done = true;
    consumer.join();
    if (!VIBES_PLAIN_ALLOCATORS) CHECK(total() - before <= 4 << 20); // Of the 100 MB that went through.
}

// Threads that come and go use the memory of those before them, also what is freed
// by thread_local objects, some of them after the pool has said goodbye.
void short_threads() {
    using text_set = std::set<std::string, std::less<>, vibes::pool_allocator<std::string>>;
    std::size_t after_first = 0;
    for (int i = 0; i < 300; ++i) {
        std::thread([&] {
            static thread_local text_set at_end;                        // Made before the first block, so destroyed last.
            static thread_local std::vector<int, vibes::pool_allocator<int>> also(10);
            at_end.clear();
            for (int j = 0; j < 2000; ++j) at_end.insert(std::to_string(j));
            struct late { ~late() { text_set s; for (int j = 0; j < 50; ++j) s.insert(std::to_string(j)); CHECK(s.size() == 50); } };
            static thread_local late l;
            static_cast<void>(&l);
        }).join();
        if (i == 10) after_first = total();
    }
    if (!VIBES_PLAIN_ALLOCATORS) CHECK(total() - after_first <= 256 * 1024);
}

// Threads that only free. They have few blocks when they end, and hand them over too.
void threads_that_only_free() {
    std::size_t after_first = 0;
    for (int i = 0; i < 300; ++i) {
        std::vector<char*> all;
        for (int j = 0; j < 100; ++j) all.push_back(bytes().allocate(300));
        std::thread([&] { for (char* p : all) bytes().deallocate(p, 300); }).join();
        if (i == 10) after_first = total();
    }
    if (!VIBES_PLAIN_ALLOCATORS) CHECK(total() - after_first <= 256 * 1024);
}

// A thread that takes and frees blocks in turns goes to the central lists once, not each
// time, whatever others have left there and however many blocks it has itself.
void in_turns() {
    if (VIBES_PLAIN_ALLOCATORS) return;
    constexpr std::size_t n = 700;
    constexpr unsigned kind = memory::kind_of(n);
    const auto next_batch = [] {
        const std::lock_guard hold(pool::central().lock);
        return pool::central().batches[kind];
    };
    const auto changes = [&] {
        int c = 0;
        for (int i = 0; i < 20; ++i) {
            const auto before = next_batch();
            char* const p = bytes().allocate(n);
            c += next_batch() != before;
            bytes().deallocate(p, n);
        }
        return c;
    };
    std::vector<char*> all;
    for (unsigned i = 0; i < 6 * pool::enough(kind); ++i) all.push_back(bytes().allocate(n));
    std::thread([&] { for (char* p : all) bytes().deallocate(p, n); }).join();
    std::thread([&] {
        std::vector<char*> mine;
        for (unsigned have = 0; have < 3 * pool::enough(kind); ++have) {
            CHECK(changes() <= 1);
            mine.push_back(bytes().allocate(n));
        }
        while (!mine.empty()) {
            bytes().deallocate(mine.back(), n);
            mine.pop_back();
            CHECK(changes() <= 1);
        }
    }).join();
}

struct alignas(64) line { char c[64]; };
void aligned() {
    std::vector<line*> all;
    for (int i = 0; i < 100; ++i) {
        all.push_back(vibes::pool_allocator<line>().allocate(1));
        CHECK(reinterpret_cast<std::uintptr_t>(all.back()) % 64 == 0);
    }
    for (line* p : all) vibes::pool_allocator<line>().deallocate(p, 1);
    line* const large = vibes::huge_allocator<line>().allocate(100000);
    CHECK(reinterpret_cast<std::uintptr_t>(large) % (VIBES_PLAIN_ALLOCATORS ? 64 : memory::huge_page) == 0);
    large[0].c[0] = large[99999].c[63] = 1;
    vibes::huge_allocator<line>().deallocate(large, 100000);
}

template<class A>
void too_large() {
    for (const std::size_t n : {~std::size_t{0} / 8, ~std::size_t{0} / 16 - 1, std::size_t{1} << 58}) {
        bool thrown = false;
        try { static_cast<void>(A().allocate(n)); } catch (const std::bad_alloc&) { thrown = true; }
        CHECK(thrown);
    }
}

// Destroyed after main, when the pool of the main thread is gone.
std::map<int, int, std::less<int>, vibes::pool_allocator<std::pair<const int, int>>> until_the_end;

int main() {
    for (int i = 0; i < 1000; ++i) until_the_end[i] = i;
    random_blocks<bytes>(1, 3000, 200000);
    random_blocks<vibes::huge_allocator<char>>(2, 7 << 20, 3000);
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < 4; ++t) threads.emplace_back([t] { random_blocks<bytes>(10 + t, 2000, 100000); });
    for (auto& t : threads) t.join();
    hand_over();
    short_threads();
    threads_that_only_free();
    in_turns();
    aligned();
#if !VIBES_PLAIN_ALLOCATORS && !defined(WITHOUT_TOO_LARGE) // The sanitizers end the program there.
    too_large<vibes::pool_allocator<long>>();
    too_large<vibes::huge_allocator<long>>();
#endif
}
