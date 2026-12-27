// Least recently used cache: a list in order of use and a map from page to list node.
// Uses unordered_map. From TheAlgorithms/C-Plus-Plus others/lru_cache.cpp (MIT). The original looks
// a page up three times and reallocates its node on a hit. This looks it up once and
// splices, and reserves the table.
#include "classic.hpp"
struct Trace { std::vector<std::uint64_t> pages; std::size_t capacity; };

Trace make(classic::Rng& rng, int n) {
    Trace t{std::vector<std::uint64_t>(n), std::size_t(n / 20 + 1)};
    std::vector<std::uint64_t> pages(n / 2 + 1);
    for (auto& p : pages) p = rng() >> 20;
    for (auto& p : t.pages) p = pages[classic::zipf(rng, int(pages.size()))];
    return t;
}

class LruCache {
    std::size_t capacity;
    std::list<std::uint64_t> cache;
    dsa::unordered_map<std::uint64_t, std::list<std::uint64_t>::iterator> where;

public:
    int hits = 0;
    explicit LruCache(std::size_t n) : capacity(n) { where.reserve(n); }
    void refer(std::uint64_t page) {
        const auto it = where.find(page);
        if (it != where.end()) {
            ++hits;
            cache.splice(cache.begin(), cache, (*it).second);
            return;
        }
        if (cache.size() == capacity) {
            where.erase(cache.back());
            cache.pop_back();
        }
        cache.push_front(page);
        where[page] = cache.begin();
    }
};

int solve(const Trace& in) {
    LruCache cache(in.capacity);
    for (auto page : in.pages) cache.refer(page);
    return cache.hits;
}
CLASSIC_MAIN
