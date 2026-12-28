#pragma once

#include <cstddef>
#include <vector>

// Every length up to a few vectors, then lengths around later block edges.
template<class T>
std::vector<int> test_sizes() {
    constexpr int w = 64 / sizeof(T);
    std::vector<int> sizes;
    for (int n = 0; n <= 5 * w + 2; n += n < 70 || n % w == 0 || n % w == w - 1 ? 1 : 5) sizes.push_back(n);
    for (int n : {777, 1023, 1024, 1025}) sizes.push_back(n);
    return sizes;
}
