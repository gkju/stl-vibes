#include <algorithm>
#include <numeric>
#include <vector>

long total(std::vector<int> v) {
    std::sort(v.rbegin(), v.rend());
    return std::accumulate(v.begin(), v.end(), 0L);
}
