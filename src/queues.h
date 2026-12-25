#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <limits>
#include <queue>
#include <stdexcept>
#include <vector>

namespace vibes {
using Key = std::uint64_t;
using Id = std::uint32_t;
constexpr Key infinity = std::numeric_limits<Key>::max();
struct Entry {
    Key key;
    Id id;
    bool operator>(const Entry& b) const { return key > b.key; }
};

struct Heap {
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> q;
    bool push(Entry e) { q.push(e); return false; }
    bool empty() const { return q.empty(); }
    Key min_key() const { return q.empty() ? infinity : q.top().key; }
    Entry pop() { auto e = q.top(); q.pop(); return e; }
};

struct FourHeap {
    std::vector<Entry> q;
    bool empty() const { return q.empty(); }
    bool push(Entry e) {
        size_t i = q.size();
        q.push_back(e);
        while (i && q[(i - 1) / 4].key > e.key) {
            q[i] = q[(i - 1) / 4];
            i = (i - 1) / 4;
        }
        q[i] = e;
        return false;
    }
    Entry pop() {
        Entry best = q[0], e = q.back();
        q.pop_back();
        if (q.empty()) return best;
        size_t i = 0;
        while (4*i + 1 < q.size()) {
            size_t child = 4*i + 1;
            const size_t end = std::min(q.size(), child + 4);
            for (size_t j = child + 1; j < end; j++)
                if (q[j].key < q[child].key) child = j;
            if (q[child].key >= e.key) break;
            q[i] = q[child];
            i = child;
        }
        q[i] = e;
        return best;
    }
};

// A monotone radix heap. Re-bucketing reduces the most significant
// differing bit, and at least one entry goes to bucket zero.
struct Radix {
    std::array<std::vector<Entry>, 65> bins;
    Key last = 0;
    size_t count = 0;
    bool empty() const { return count == 0; }
    bool push(Entry e) {
        assert(e.key >= last);
        bins[std::bit_width(e.key ^ last)].push_back(e);
        ++count;
        return false;
    }
    Entry pop() {
        if (bins[0].empty()) {
            size_t b = 1;
            while (bins[b].empty()) ++b;
            last = infinity;
            for (auto e : bins[b]) last = std::min(last, e.key);
            for (auto e : bins[b]) bins[std::bit_width(e.key ^ last)].push_back(e);
            bins[b].clear();
        }
        auto e = bins[0].back();
        bins[0].pop_back();
        --count;
        return e;
    }
};

// Indices [last, last+W) are injective modulo W. Overflow is never
// migrated. Even if its minimum comes back inside this interval, it
// competes with the ring's true minimum at EVERY extraction.
class Window {
    static constexpr Id nil = UINT32_MAX;
    struct Link { Id id, next; };
    std::vector<Id> heads;
    std::vector<Link> pool;
    std::vector<Key> bits;
    Id free_head = nil;
    Id mask;
    Key last = 0, cached = infinity;
    Heap overflow;
    size_t live = 0;

    static Id checked(Id n) {
        if (n < 64 || n > (1u << 18) || !std::has_single_bit(n))
            throw std::invalid_argument("window must be a power of two in [64,262144]");
        return n;
    }
    Key find_min() const {
        const Id start = static_cast<Id>(last) & mask;
        Id word = start >> 6;
        Key occupied = bits[word] & (~Key(0) << (start & 63));
        // live > 0. A full wrap also checks the low part of the first word.
        while (!occupied) {
            word = (word + 1) & (mask >> 6);
            occupied = bits[word];
        }
        Id slot = (word << 6) + std::countr_zero(occupied);
        return last + ((slot - start) & mask);
    }
public:
    explicit Window(Id width, Key base=0)
        : heads(checked(width), nil), bits(width >> 6), mask(width - 1), last(base) {}
    bool empty() const { return !live && overflow.empty(); }
    bool push(Entry e) {
        assert(e.key >= last);
        if (e.key - last > mask) {
            overflow.push(e);
            return true;
        }
        Id slot = static_cast<Id>(e.key) & mask;
        Id node = free_head;
        if (node == nil) {
            if (pool.size() >= nil) throw std::length_error("ring full");
            node = static_cast<Id>(pool.size());
            pool.push_back({e.id, heads[slot]});
        } else {
            free_head = pool[node].next;
            pool[node] = {e.id, heads[slot]};
        }
        if (heads[slot] == nil) bits[slot >> 6] |= Key(1) << (slot & 63);
        heads[slot] = node;
        // An invalidated minimum among OLD entries stays unknown until scan.
        if (live == 0 || (cached != infinity && e.key < cached)) cached = e.key;
        ++live;
        return false;
    }
    Entry pop() {
        if (live && cached == infinity) cached = find_min();
        if (!live || overflow.min_key() < cached) {
            auto e = overflow.pop();
            last = e.key;
            return e;
        }
        last = cached;
        const Id slot = static_cast<Id>(last) & mask, node = heads[slot];
        const Link link = pool[node];
        pool[node].next = free_head;
        free_head = node;
        heads[slot] = link.next;
        if (link.next == nil) {
            bits[slot >> 6] &= ~(Key(1) << (slot & 63));
            cached = infinity;
        }
        --live;
        return {last, link.id};
    }
};

// One online refit. The prefix contains successful relaxations, not the
// source. Moving all live entries also preserves duplicate and stale entries.
class Adaptive {
    static constexpr unsigned sample = 1024;
    std::array<Id, sample> deltas;
    unsigned seen = 0;
    bool started = false;
    Key last = 0;
    Window current{64};
public:
    bool empty() const { return current.empty(); }
    bool push(Entry e) {
        if (started && seen < sample) {
            deltas[seen++] = static_cast<Id>(e.key - last);
            if (seen == sample) {
                constexpr unsigned rank = (99*(sample-1) + 99)/100;
                std::nth_element(deltas.begin(), deltas.begin()+rank, deltas.end());
                const Id width = 1u << std::clamp<int>(std::bit_width(deltas[rank]), 6, 18);
                if (width > 64) {
                    Window next(width, last);
                    while (!current.empty()) next.push(current.pop());
                    current = std::move(next);
                }
            }
        }
        started = true;
        return current.push(e);
    }
    Entry pop() {
        auto e = current.pop();
        last = e.key;
        return e;
    }
};
} // namespace vibes
