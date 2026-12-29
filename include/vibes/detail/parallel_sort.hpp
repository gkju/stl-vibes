#pragma once

#include "failure.hpp"
#include "samplesort.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

// The parallel half of IPS4o, see samplesort.hpp. All threads split large ranges
// together. Ranges that are small against the share of one thread are collected
// and then sorted by one thread each, largest first.

namespace vibes::detail::sorting {

#if VIBES_SORT_AVX512

// Starting t threads takes time proportional to t and saves less with each one,
// so the best number grows with the square root of the input size. This rule gave
// 4 threads for 4 MiB, 8 for 16 MiB and 16 for 64 MiB, the fastest of the powers
// of two on a 9950X3D under WSL2, where a thread takes about 65 microseconds.
inline std::size_t useful_threads(std::size_t bytes) {
    return static_cast<std::size_t>(std::sqrt(static_cast<double>(bytes >> 18)));
}
// All threads together only split ranges with this many bytes for each.
inline constexpr std::size_t bytes_per_thread = std::size_t{1} << 18;

// Let threads pass once all of them have arrived. The phases of a split are short,
// so spin for some tens of microseconds before sleeping. With std::barrier in
// libstdc++ each round of 16 threads took about 250 microseconds under WSL2.
class spin_gate {
    alignas(64) std::atomic<std::uint32_t> arrived{0};
    alignas(64) std::atomic<std::uint32_t> round{0};
public:
    void wait(std::size_t threads) {
        const auto r = round.load(std::memory_order_acquire);
        if (arrived.fetch_add(1, std::memory_order_acq_rel) + 1 == threads) {
            arrived.store(0, std::memory_order_relaxed);
            round.store(r + 1, std::memory_order_release);
            round.notify_all();
            return;
        }
        for (int i = 0; i < 4000; ++i) {
            if (round.load(std::memory_order_acquire) != r) return;
            _mm_pause();
        }
        round.wait(r, std::memory_order_acquire);
    }
};

template<class O, std::size_t MinBytes = bytes_per_thread>
class team_sort {
    using T = typename O::key;
    static constexpr auto size = block<T>;

    struct range { std::size_t begin, count; int depth; };
    // Pointers of one bucket, in blocks. The high half is the first block not yet
    // written, the low half one past the last block not yet read. Both carry an
    // offset, because threads may count a drained bucket below its first block.
    struct alignas(64) pointers {
        std::atomic<std::uint64_t> both;
        std::atomic<std::uint32_t> readers;
    };
    static constexpr std::uint64_t offset = 1 << 16, one_write = std::uint64_t{1} << 32;
    static std::size_t write_of(std::uint64_t p) { return static_cast<std::size_t>((p >> 32) - offset); }
    static std::size_t read_of(std::uint64_t p) { return static_cast<std::size_t>((p & 0xffffffff) - offset); }

    T* const all;
    const std::size_t total;
    std::vector<std::unique_ptr<workspace<T>>> work;
    std::vector<range> large, small;
    std::vector<std::size_t> filled;
    std::unique_ptr<pointers[]> bucket_state;
    std::atomic<std::size_t> next_bucket, next_small;
    spin_gate gate;
    std::size_t threads = 0;
    classifier<O> tree;
    layout at;
    // The split in progress, read by every thread.
    T* keys = nullptr;
    range now{};
    bool more = false;

    void wait() { gate.wait(threads); }

    void add(range r) {
        if (r.count < 2) return;
        const bool together = r.depth > 0 && r.count > total / threads && r.count / threads >= MinBytes / sizeof(T);
        (together ? large : small).push_back(r);
    }

    std::size_t stripe(std::size_t i) const { return std::min(now.count, round_up(now.count, size) / size * i / threads * size); }

    // Full blocks sit at the front of each stripe. Close the gaps in one bucket
    // by moving its last full blocks into its first empty ones.
    void close_gaps(std::size_t bucket) {
        const auto first = round_up(at.begin[bucket], size), last = round_up(at.begin[bucket + 1], size);
        std::size_t full = 0;
        for (std::size_t i = 0; i < threads; ++i) {
            const auto a = std::max(first, stripe(i)), b = std::min(last, stripe(i) + filled[i]);
            if (a < b) full += b - a;
        }
        auto to_stripe = std::size_t{0}, from_stripe = threads;
        std::size_t to = 0, to_end = 0, from = 0, from_begin = 0;
        for (;;) {
            // The next empty block among the first 'full' ones.
            while (to == to_end) {
                if (to_stripe == threads) goto done;
                to = std::max(first, stripe(to_stripe) + filled[to_stripe]);
                to_end = std::max(to, std::min(round_up(stripe(to_stripe + 1), size), first + full));
                ++to_stripe;
            }
            // The last full block behind them.
            while (from == from_begin) {
                --from_stripe;
                from_begin = std::max(first + full, stripe(from_stripe));
                from = std::max(from_begin, std::min(last, stripe(from_stripe) + filled[from_stripe]));
            }
            from -= size;
            copy_block(keys + to, keys + from);
            to += size;
        }
    done:
        const auto pack = [](std::size_t p) { return static_cast<std::uint64_t>(p / size) + offset; };
        bucket_state[bucket].both.store(pack(first) << 32 | pack(first + full), std::memory_order_relaxed);
        bucket_state[bucket].readers.store(0, std::memory_order_relaxed);
    }

    void permute_together(std::size_t me) {
        const auto buckets = tree.buckets();
        auto& mine = *work[me];
        tree.dispatch([&](auto log, auto equal) {
            const auto bucket_of = [&](const T* p) {
                const auto b = _mm512_castsi512_si128(tree.template classify<decltype(log)::value, decltype(equal)::value>(_mm512_loadu_si512(p)));
                return static_cast<std::size_t>(static_cast<unsigned>(_mm_cvtsi128_si32(b)));
            };
            T *held = mine.swap[0], *spare = mine.swap[1];
            // Threads start at different buckets and visit each one once.
            for (std::size_t step = 0; step < buckets; ++step) {
                const auto i = (buckets * me / threads + step) % buckets;
                auto& from = bucket_state[i];
                for (;;) {
                    from.readers.fetch_add(1);
                    const auto p = from.both.fetch_sub(1);
                    if (static_cast<std::int64_t>(read_of(p) - write_of(p)) <= 0) {
                        from.readers.fetch_sub(1);
                        break;
                    }
                    copy_block(held, keys + (read_of(p) - 1) * size);
                    from.readers.fetch_sub(1);
                    for (bool placed = false; !placed;) {
                        const auto to = bucket_of(held);
                        auto& target = bucket_state[to];
                        for (;;) {
                            const auto q = target.both.fetch_add(one_write);
                            const auto place = write_of(q) * size;
                            if (static_cast<std::int64_t>(read_of(q) - write_of(q)) > 0) {
                                // An unprocessed block, now ours. It may be right already.
                                if (bucket_of(keys + place) == to) continue;
                                copy_block(spare, keys + place);
                                copy_block(keys + place, held);
                                std::swap(held, spare);
                            } else {
                                // Empty, but its reader may not have finished.
                                for (int i = 0; target.readers.load(); ++i) i < 1000 ? _mm_pause() : std::this_thread::yield();
                                copy_block(place + size > now.count ? work[0]->overflow : keys + place, held);
                                placed = true;
                            }
                            break;
                        }
                    }
                }
            }
            return 0;
        });
    }

    void partition_together(std::size_t me) {
        auto& mine = *work[me];
        if (me == 0) choose_splitters<O>(keys, now.count, parallel_log(now.count), tree, mine);
        wait();
        filled[me] = distribute<O>(tree, keys + stripe(me), stripe(me + 1) - stripe(me), mine);
        wait();
        const auto buckets = tree.buckets();
        if (me == 0) {
            at.begin[0] = 0;
            for (std::size_t i = 0; i < buckets; ++i) {
                at.begin[i + 1] = at.begin[i];
                for (const auto& w : work) at.begin[i + 1] += w->written[i] + w->buffered(i);
            }
            next_bucket = 0;
        }
        wait();
        for (std::size_t i; (i = next_bucket.fetch_add(1)) < buckets;) close_gaps(i);
        wait();
        permute_together(me);
        wait();
        // Each thread completes a run of buckets. If a block reaches into the run of
        // the next thread, its spill lies where that thread is about to write, so
        // save it first. Usually it is from the last bucket, but not if that is tiny.
        const auto first = buckets * me / threads, last = buckets * (me + 1) / threads;
        auto saved = last;
        std::pair<const T*, std::size_t> copy{mine.swap[0], 0};
        for (auto i = first; i < last; ++i) {
            at.end_of_blocks[i] = write_of(bucket_state[i].both.load(std::memory_order_relaxed)) * size;
            const auto s = spill<T>(keys, now.count, at, i, work[0]->overflow);
            if (!s.second || at.end_of_blocks[i] <= at.begin[last]) continue;
            saved = i;
            copy.second = s.second;
            std::memcpy(mine.swap[0], s.first, s.second * sizeof(T));
        }
        wait();
        for (auto i = first; i < last; ++i)
            complete<T>(keys, now.count, at, i, i == saved ? copy : spill<T>(keys, now.count, at, i, work[0]->overflow),
                        work[0]->overflow, work.data(), threads);
        wait();
    }

    void run(std::size_t me) {
        for (;;) {
            if (me == 0) {
                more = !large.empty();
                if (more) {
                    now = large.back();
                    large.pop_back();
                    keys = all + now.begin;
                } else {
                    std::sort(small.begin(), small.end(), [](const range& a, const range& b) { return a.count > b.count; });
                    next_small = 0;
                }
            }
            wait();
            if (!more) break;
            partition_together(me);
            if (me == 0)
                for (std::size_t i = 0; i < tree.buckets(); ++i)
                    if (!tree.finished(i)) add({now.begin + at.begin[i], at.begin[i + 1] - at.begin[i], now.depth - 1});
        }
        for (std::size_t i; (i = next_small.fetch_add(1)) < small.size();)
            samplesort<O>(all + small[i].begin, small[i].count, small[i].depth, work[me]);
    }

    // More, smaller buckets than in the sequential version, to balance the load.
    static int parallel_log(std::size_t n) {
        return std::clamp(static_cast<int>(std::bit_width(n * sizeof(T) >> 17)), 5, max_log_buckets);
    }

public:
    team_sort(T* p, std::size_t n) : all(p), total(n) {}

    // Returns false, with the input untouched, if there is not enough memory.
    bool sort(std::size_t wanted) {
        std::vector<std::thread> helpers;
        std::atomic<int> start{0};
        VIBES_TRY {
            for (std::size_t i = 0; i < wanted; ++i) {
                work.push_back(std::make_unique<workspace<T>>());
                if (!work.back()->memory) return false;
                work.back()->random.a += i;
            }
            filled.resize(wanted);
            bucket_state = std::make_unique<pointers[]>(max_buckets);
            // Every split adds at most one range per bucket, and each large range
            // holds more than one thread's share of the keys.
            const auto splits = wanted * static_cast<std::size_t>(depth_limit(total) + 1) + 1;
            small.reserve(splits * max_buckets);
            large.reserve(splits);
            helpers.reserve(wanted - 1);
        } VIBES_CATCH(const std::bad_alloc&) {
            return false;
        }
        for (std::size_t i = 1; i < wanted; ++i) {
            VIBES_TRY {
                helpers.emplace_back([this, i, &start] {
                    start.wait(0);
                    run(i);
                });
            } VIBES_CATCH(const std::system_error&) {
                break;
            }
        }
        threads = helpers.size() + 1;
        work.resize(threads);
        add({0, total, depth_limit(total)});
        start = 1;
        start.notify_all();
        run(0);
        for (auto& h : helpers) h.join();
        return true;
    }
};

template<class O>
void parallel_sort(typename O::key* keys, std::size_t n, std::size_t threads) {
    using T = typename O::key;
    if (!threads) threads = std::max(1u, std::thread::hardware_concurrency());
    threads = std::min({threads, useful_threads(n * sizeof(T)), std::size_t{1024}});
    // Block numbers have 32 bits, less the offset.
    if (threads > 1 && n / block<T> < 0xfffe0000) {
        const std::unique_ptr<team_sort<O>> team(new (std::nothrow) team_sort<O>(keys, n));
        if (team && team->sort(threads)) return;
    }
    sample_sort<O>(keys, n);
}

#endif // VIBES_SORT_AVX512
} // namespace vibes::detail::sorting
