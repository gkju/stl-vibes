// Adds up 1 GB again and again: about as many bytes a second as one processor can get from memory.
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <vector>

int main() {
    std::vector<std::uint64_t> numbers(1u << 27, 1);
    std::uint64_t sum = 0;
    for (int pass = 0; pass < 60; ++pass) sum += std::accumulate(numbers.begin(), numbers.end(), std::uint64_t{0});
    std::printf("%llu\n", static_cast<unsigned long long>(sum));
}
