// Split log lines with find, total the bytes per status, histogram the path lengths.
#include "swap.hpp"
#include <cstdint>
int main(int, char** argv) {
    auto text = read_all<char>(argv[1]);
    std::int64_t bytes[600]{}, hits[600]{}, depth[128]{};
    const auto num = [](auto a, auto b) { std::int64_t v = 0; for (; a != b; ++a) v = v * 10 + (*a - '0'); return v; };
    const auto lines = alg::count(text.begin(), text.end(), '\n');
    for (auto p = text.begin(), end = text.end(); p != end;) {
        const auto eol = alg::find(p, end, '\n');
        const auto client = alg::find(p, eol, ' '), method = alg::find(client + 1, eol, ' ');
        const auto path = alg::find(method + 1, eol, ' '), status = alg::find(path + 1, eol, ' ');
        const auto code = num(path + 1, status);
        ++hits[code]; bytes[code] += num(status + 1, eol); ++depth[(path - method) & 127];
        p = eol + 1;
    }
    std::printf("%lld", (long long)lines);
    for (int c : {200, 304, 404, 500}) std::printf(" %lld:%lld", (long long)hits[c], (long long)bytes[c]);
    std::printf(" %lld\n", (long long)depth[40]);
}
