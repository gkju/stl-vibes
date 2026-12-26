// Greedy LZ77 tokeniser with hash chains. Match lengths come from mismatch.
#include "swap.hpp"
#include <cstdint>
#include <cstring>
int main(int, char** argv) {
    auto s = read_all<char>(argv[1]);
    const int n = int(s.size());
    alg::vector<int> head(1 << 16, -1), prev(n, -1);
    const auto hash = [&](int i) { std::uint32_t v; std::memcpy(&v, &s[i], 4); return (v * 2654435761u) >> 16; };
    std::int64_t tokens = 0, copied = 0, digest = 0;
    for (int i = 0; i < n;) {
        int best = 0, from = 0;
        if (i + 4 <= n) {
            const int cap = std::min(n - i, 1024);
            for (int c = head[hash(i)], tries = 16; c >= 0 && tries; c = prev[c], --tries) {
                const int len = int(alg::mismatch(s.begin() + i, s.begin() + i + cap, s.begin() + c).first - (s.begin() + i));
                if (len > best) best = len, from = i - c;
            }
        }
        const int step = best >= 4 ? best : 1;
        if (best >= 4) copied += best;
        ++tokens; digest = digest * 31 + best * 7 + from;
        for (int k = i; k < i + step && k + 4 <= n; ++k) { auto h = hash(k); prev[k] = head[h]; head[h] = k; }
        i += step;
    }
    std::printf("%lld %lld %lld\n", (long long)tokens, (long long)copied, (long long)digest);
}
