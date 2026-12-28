// Times one map with one kind of element and prints CSV rows. sizes.py runs the
// matrix. One process times one container:
//   sizes std|boost|fast|fastfast int4|int8|int64|int256|pair16|key64|key256|text|long_text elements
// The number is the size of the value for int8 and later ints, and of the key
// for the structs. All other values have 8 bytes, and those of int4 have 4.
#include <vibes/fast_unordered.hpp>

#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if __has_include(<boost/unordered/unordered_flat_map.hpp>)
#include <boost/unordered/unordered_flat_map.hpp>
#define HAS_BOOST 1
#endif

namespace {

using word = std::uint64_t;

template<std::size_t Bytes>
struct blob {
    word part[Bytes / 8];
    friend bool operator==(const blob& a, const blob& b) { return std::memcmp(&a, &b, Bytes) == 0; }
};
struct blob_hash {
    template<std::size_t B>
    std::size_t operator()(const blob<B>& k) const noexcept {
        word h = 0;
        for (const word w : k.part) h = (h ^ w) * 0x9e3779b97f4a7c15u, h ^= h >> 32;
        return h;
    }
};

// Different numbers give different keys.
word scramble(word i) {
    i *= 0xd6e8feb86659fd93u;
    return i ^ i >> 32;
}
template<class K, std::size_t Length>
K make(word i) {
    if constexpr (std::is_same_v<K, word>) return scramble(i);
    else if constexpr (std::is_same_v<K, std::uint32_t>) {
        const std::uint32_t x = static_cast<std::uint32_t>(i) * 0x9e3779b9u;
        return x ^ x >> 16;
    } else if constexpr (std::is_same_v<K, std::string>) {
        std::string s(Length, 'a');
        word x = scramble(i);
        for (std::size_t c = Length - 12; c < Length; ++c, x >>= 5) s[c] = static_cast<char>('A' + x % 32);
        return s;
    } else {
        K k;
        word x = scramble(i);
        for (word& w : k.part) w = x, x += 0x9e3779b97f4a7c15u;
        return k;
    }
}

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double heap() {
    const auto i = mallinfo2();
    return static_cast<double>(i.uordblks + i.hblkhd);
}

// Every operation is compiled on its own. In one big function, the compiler
// made some lookups up to 50% slower because of what stood next to them.
template<class F>
[[gnu::noinline]] double nanoseconds(F f) {
    const double start = now();
    f();
    return now() - start;
}

enum operation { fill, hit, miss, chain, half, reinsert, churn, hit_after, miss_after, iterate, copy, bytes, bytes_after, longest, operations };
constexpr const char* names[] = {"fill", "hit", "miss", "chain", "half", "reinsert", "churn", "hit_after", "miss_after", "iterate", "copy", "bytes", "bytes_after", "longest"};

template<class M, std::size_t Length = 0>
void run(std::size_t n) {
    using key = typename M::key_type;
    using value = typename M::mapped_type;
    constexpr bool iterators = requires(M m) { m.end(); };
    // Many small maps, so that they take about as much memory as one larger one.
    const std::size_t count = std::max<std::size_t>(1, 32768 / n), total = n * count;
    std::mt19937_64 rng(1);
    std::vector<std::uint32_t> order(total);
    for (std::size_t i = 0; i < total; ++i) order[i] = static_cast<std::uint32_t>(i);
    for (std::size_t c = 0; c < count; ++c) std::shuffle(order.begin() + static_cast<long>(c * n), order.begin() + static_cast<long>((c + 1) * n), rng);
    // Three kinds of keys: the first ones, others that are never there, and new ones that take the place of the first.
    std::vector<key> in, present, absent, mixed, fresh, last;
    for (std::size_t i = 0; i < total; ++i) {
        in.push_back(make<key, Length>(3 * i));
        present.push_back(make<key, Length>(3 * word{order[i]}));
        absent.push_back(make<key, Length>(3 * word{order[i]} + 1));
        mixed.push_back(rng() % 2 ? present.back() : absent.back());
        fresh.push_back(make<key, Length>(3 * i + 2));
    }
    last = fresh;
    for (std::size_t c = 0; c < count; ++c) std::shuffle(last.begin() + static_cast<long>(c * n), last.begin() + static_cast<long>((c + 1) * n), rng);

    const auto first_byte = [](const value& v) { return reinterpret_cast<const unsigned char&>(v); };
    const auto look = [&](const M& m, const key& k) -> const value* {
        if constexpr (iterators && !requires { m.get(k); }) {
            const auto it = m.find(k);
            return it == m.end() ? nullptr : std::addressof(it->second);
        } else if (const auto p = m.get(k)) return std::addressof(*p);
        else return nullptr;
    };

    double best[operations];
    std::fill(best, best + operations, 1e300);
    std::uint64_t sum = 0;
    std::vector<M> maps;
    // f(map, number of the first element, number after the last)
    const auto timed = [&](operation op, auto f) {
        const double ns = nanoseconds([&] { for (std::size_t c = 0; c < count; ++c) f(maps[c], c * n, (c + 1) * n); });
        best[op] = std::min(best[op], ns / static_cast<double>(total));
    };
    const auto find_all = [&](const std::vector<key>& keys) {
        return [&](const M& m, std::size_t i, std::size_t end) {
            for (; i < end; ++i) if (const value* v = look(m, keys[i])) sum += first_byte(*v);
        };
    };
    const auto swap_all = [&](const std::vector<key>& old, const std::vector<key>& now_in) {
        return [&](M& m, std::size_t i, std::size_t end) {
            for (; i < end; ++i) {
                m.erase(old[i]);
                m.try_emplace(now_in[i], value{});
            }
        };
    };
    const std::size_t rounds = std::max<std::size_t>(2, 1000000 / total);
    for (std::size_t round = 0; round < rounds; ++round) {
        maps.clear();
        const double empty = heap();
        maps.resize(count);
        timed(fill, [&](M& m, std::size_t i, std::size_t end) { for (; i < end; ++i) m.try_emplace(in[i], value{}); });
        best[bytes] = (heap() - empty) / static_cast<double>(total);
        for (int again = 0; again < 3; ++again) {
            timed(hit, find_all(present));
            timed(miss, find_all(absent));
            // Whether a key is there, for keys of which half are.
            timed(half, [&](const M& m, std::size_t i, std::size_t end) { for (; i < end; ++i) sum += m.contains(mixed[i]); });
            // Which key is next depends on the value of the one before.
            timed(chain, [&](const M& m, std::size_t begin, std::size_t) {
                for (std::size_t s = 0, j = 0; s < n; ++s) {
                    const unsigned char v = first_byte(*look(m, present[begin + j]));
                    j = (s + 1 + v) % n;
                    sum += v;
                }
            });
            timed(iterate, [&](M& m, std::size_t, std::size_t) {
                if constexpr (requires { m.for_each([](const key&, value&) {}); }) m.for_each([&](const key&, value& v) { sum += first_byte(v); });
                else for (auto&& [k, v] : m) sum += first_byte(v);
            });
        }
        {
            std::vector<M> copies(count);
            timed(copy, [&](M& m, std::size_t i, std::size_t) { copies[i / n] = m; });
        }
        timed(reinsert, swap_all(present, present));
        // Replaces every element by a new one, in an unrelated order, eight times.
        for (int again = 0; again < 4; ++again) {
            timed(churn, swap_all(again ? in : present, last));
            timed(churn, swap_all(fresh, in));
        }
        timed(hit_after, find_all(present));
        timed(miss_after, find_all(absent));
        best[bytes_after] = (heap() - empty) / static_cast<double>(total);
        maps.clear();
        // The longest single insertion, in microseconds.
        if (n >= 100000) {
            M m;
            double worst = 0, t = now();
            for (const key& k : in) {
                m.try_emplace(k, value{});
                const double u = now();
                worst = std::max(worst, u - t);
                t = u;
            }
            best[longest] = std::min(best[longest], worst / 1000);
        }
    }
    asm volatile("" : : "r"(sum));
    for (int op = 0; op < operations; ++op) if (best[op] < 1e299) std::printf("%s,%.4g\n", names[op], best[op]);
}

template<class K, class V, class H, std::size_t Length = 0>
bool pick(std::string_view impl, std::size_t n) {
    if (impl == "std") return run<std::unordered_map<K, V, H>, Length>(n), true;
#if HAS_BOOST
    if (impl == "boost") return run<boost::unordered_flat_map<K, V, H>, Length>(n), true;
#endif
    if (impl == "fast") return run<vibes::fast_unordered_map<K, V, H>, Length>(n), true;
    if (impl == "fastfast") return run<vibes::fastfast_unordered_map<K, V, H>, Length>(n), true;
    return false;
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view impl = argc > 1 ? argv[1] : "", shape = argc > 2 ? argv[2] : "";
    const std::size_t n = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 0;
    const auto chosen = [&] {
        if (!n) return false;
        if (shape == "int4") return pick<std::uint32_t, std::uint32_t, std::hash<std::uint32_t>>(impl, n);
        if (shape == "int8") return pick<word, word, std::hash<word>>(impl, n);
        if (shape == "int64") return pick<word, blob<64>, std::hash<word>>(impl, n);
        if (shape == "int256") return pick<word, blob<256>, std::hash<word>>(impl, n);
        if (shape == "pair16") return pick<blob<16>, word, blob_hash>(impl, n);
        if (shape == "key64") return pick<blob<64>, word, blob_hash>(impl, n);
        if (shape == "key256") return pick<blob<256>, word, blob_hash>(impl, n);
        if (shape == "text") return pick<std::string, word, std::hash<std::string>, 12>(impl, n);
        if (shape == "long_text") return pick<std::string, word, std::hash<std::string>, 29>(impl, n);
        return false;
    }();
    if (!chosen) return std::fprintf(stderr, "usage: %s std|boost|fast|fastfast shape elements\n", argv[0]), 2;
}
