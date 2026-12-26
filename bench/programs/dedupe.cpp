// Coordinate compression: sort, unique, then rank every value by binary search.
#include "swap.hpp"
#include <cstdint>
int main(int, char** argv) {
    auto ids = read_all<std::int32_t>(argv[1]);
    auto keys = ids;
    std::sort(keys.begin(), keys.end());
    keys.erase(alg::unique(keys.begin(), keys.end()), keys.end());
    std::uint64_t digest = keys.size();
    for (auto x : ids) digest = digest * 31 + (std::lower_bound(keys.begin(), keys.end(), x) - keys.begin());
    std::printf("%llu\n", (unsigned long long)digest);
}
