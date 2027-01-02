// bounds u32|u64|mixed warm|cold|serial|follow random|repeat|one|rising ROUNDS SIZE...
// See README.md for the difference between returning an index and using it.
#include <vibes/algorithm.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <immintrin.h>
#include <limits>
#include <numeric>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using std::size_t;
using word = std::uint64_t;

enum class finish { index, pointer, fence };

bool flushed(std::string_view mode) {
    return mode == "cold" || mode == "serial";
}

template<class T, class K>
struct inputs {
    struct query { size_t start; K key; };
    std::vector<query> queries;
    std::vector<T> values;
    std::vector<const word*> pointers;
    std::vector<word> payload;
};

template<class T, class K>
inputs<T, K> make(size_t n, std::string_view mode, std::string_view order) {
    std::mt19937_64 random(n);
    std::vector<T> sorted(n);
    T x = 0;
    for (auto& v : sorted) v = x += 1 + random() % (std::numeric_limits<T>::max() / n);

    // Keep the search ranks the same across arrays. Vary the spacing
    // without letting two cold searches share a cache line.
    size_t calls = mode == "follow" ? 1 << 20 : 100000;
    if (flushed(mode)) calls = std::clamp<size_t>((128 << 20) / (n * sizeof(T) + 128), 1, calls);
    const size_t per_copy = flushed(mode) ? 1 : mode == "follow" ? n : calls;
    const size_t copies = (calls + per_copy - 1) / per_copy;
    inputs<T, K> in;
    std::vector<size_t> starts;
    constexpr size_t line = 64 / sizeof(T);
    in.values.reserve(copies * (n + 2 * line));
    for (size_t i = 0; i < copies; ++i) {
        in.values.resize(in.values.size() + line + random() % line);
        starts.push_back(in.values.size());
        in.values.insert(in.values.end(), sorted.begin(), sorted.end());
    }
    if (mode == "follow") {
        in.payload.resize(1 << 23);
        std::iota(in.payload.begin(), in.payload.end(), word{1});
        in.pointers.resize(in.values.size() + 1);
        for (auto& p : in.pointers) p = &in.payload[random() % in.payload.size()];
    }
    std::shuffle(starts.begin(), starts.end(), random);
    in.queries.resize(calls);
    const auto first = random() % n;
    for (size_t i = 0; i < in.queries.size(); ++i) {
        auto& q = in.queries[i];
        q.start = starts[i / per_copy];
        if (order == "repeat" && i >= 512) q.key = in.queries[i % 512].key;
        else q.key = sorted[order == "rising" ? (first + i) % n : order == "one" ? first : random() % n];
    }
    return in;
}

template<finish End, class T, class K, class Search>
[[gnu::noinline]] word run(const inputs<T, K>& in, size_t n, Search& search) {
    word sum = 0;
    for (auto [start, key] : in.queries) {
        const T* a = in.values.data() + start;
        const auto pos = search(a, a + n, key) - a;
        if constexpr (End == finish::pointer) sum += *in.pointers[start + pos];
        else sum += pos;
        if constexpr (End == finish::fence) _mm_lfence();
    }
    return sum;
}

template<class T, class K = T>
void measure(size_t n, int rounds, const char* type, std::string_view mode, const char* order) {
    auto in = make<T, K>(n, mode, order);
    std::mt19937_64 random(n + 1);
    auto time = [&](auto& search) {
        if (flushed(mode)) {
            for (size_t i = 0; i < in.values.size(); i += 64 / sizeof(T)) _mm_clflush(&in.values[i]);
            _mm_clflush(&in.values.back());
            _mm_mfence();
        }
        using clock = std::chrono::steady_clock;
        const auto begin = clock::now();
        const auto sum = mode == "follow" ? run<finish::pointer>(in, n, search)
                       : mode == "serial" ? run<finish::fence>(in, n, search)
                                          : run<finish::index>(in, n, search);
        const auto elapsed = std::chrono::duration<double, std::nano>(clock::now() - begin);
        return std::pair{sum, elapsed.count() / in.queries.size()};
    };
    auto row = [&](const char* op, auto& host, auto& ours) {
        for (int r = 0; r <= rounds; ++r) {
            // A few hundred cold copies fit at large sizes. A branch
            // predictor can learn that many random keys across rounds.
            if (flushed(mode) && std::string_view(order) == "random")
                std::shuffle(in.queries.begin(), in.queries.end(), random);
            auto a = r % 2 ? time(host) : time(ours);
            auto b = r % 2 ? time(ours) : time(host);
            if (a.first != b.first) std::abort();
            if (!r) continue;
            if (r % 2 == 0) std::swap(a, b);
            std::printf("%s,%s,%s,%s,%zu,%zu,%d,%.3f,%.3f\n", type, mode.data(), order, op, n,
                        in.queries.size(), r, a.second, b.second);
        }
    };
    row("lower", std::ranges::lower_bound, vibes::ranges::lower_bound);
    row("upper", std::ranges::upper_bound, vibes::ranges::upper_bound);
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 6) return 1;
    const std::string_view type = argv[1], mode = argv[2], order = argv[3];
    const int rounds = std::atoi(argv[4]);
    if (rounds < 1 || (mode != "warm" && !flushed(mode) && mode != "follow") ||
        (order != "random" && order != "repeat" && order != "one" && order != "rising")) return 1;
    std::puts("type,mode,order,op,size,calls,round,std,ours");
    for (int i = 5; i < argc; ++i) {
        const auto n = std::strtoull(argv[i], nullptr, 10);
        if (!n || n > (1u << 27)) return 1;
        if (type == "u32") measure<std::uint32_t>(n, rounds, argv[1], mode, argv[3]);
        else if (type == "u64") measure<std::uint64_t>(n, rounds, argv[1], mode, argv[3]);
        else if (type == "mixed") measure<std::uint32_t, std::int64_t>(n, rounds, argv[1], mode, argv[3]);
        else return 1;
    }
}
