#include <vibes/algorithm.hpp>
#include "check.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <numeric>
#include <random>
#include <vector>

template<class T, class C>
void exercise(C comp) {
    std::mt19937 rng(98);
    for (int n : {0, 1, 2, 8, 15, 16, 17, 63, 64, 65, 127, 128, 129, 255, 256, 257, 513, 1057, 8195}) {
        for (int cardinality : {1, 2, 7, 256, 100000}) {
            std::vector<T> input(n);
            for (auto& x : input) x = static_cast<T>(rng() % cardinality);
            auto sorted = input;
            std::sort(sorted.begin(), sorted.end(), comp);
            CHECK(vibes::min_element(input.begin(), input.end(), comp) == std::min_element(input.begin(), input.end(), comp));
            CHECK(vibes::max_element(input.begin(), input.end(), comp) == std::max_element(input.begin(), input.end(), comp));
            CHECK(vibes::minmax_element(input.begin(), input.end(), comp) ==
                  std::minmax_element(input.begin(), input.end(), comp));
            for (int k : {0, n / 2, n / 3, n ? n - 1 : 0, n}) {
                auto a = input;
                auto mid = a.begin() + k;
                vibes::nth_element(a.begin(), mid, a.end(), comp);
                if (k < n) {
                    CHECK(a[k] == sorted[k]);
                    CHECK(std::none_of(a.begin(), mid, [&](T x) { return comp(a[k], x); }));
                    CHECK(std::none_of(mid, a.end(), [&](T x) { return comp(x, a[k]); }));
                }
                std::sort(a.begin(), a.end(), comp);
                CHECK(a == sorted);
                a = input;
                vibes::partial_sort(a.begin(), a.begin() + k, a.end(), comp);
                CHECK(std::equal(a.begin(), a.begin() + k, sorted.begin()));
                std::vector<T> copy(k + 1, T{42});
                CHECK(vibes::partial_sort_copy(input.cbegin(), input.cend(), copy.begin(), copy.begin() + k, comp)
                      == copy.begin() + k);
                CHECK(copy.back() == T{42} && std::equal(copy.begin(), copy.begin() + k, sorted.begin()));
                auto b = input;
                a = input;
                const auto p = vibes::rotate(a.begin(), a.begin() + k, a.end());
                const auto q = std::rotate(b.begin(), b.begin() + k, b.end());
                CHECK(a == b && p - a.begin() == q - b.begin());
                CHECK(vibes::rotate_copy(input.begin(), input.begin() + k, input.end(), a.begin()) == a.end());
                CHECK(a == b);
            }
            auto check_split = [&](auto pred) {
                auto a = input, b = input;
                const auto expected = std::stable_partition(b.begin(), b.end(), pred);
                auto count = expected - b.begin();
                auto split = vibes::partition(a.begin(), a.end(), pred);
                CHECK(split - a.begin() == count);
                CHECK(std::is_partitioned(a.begin(), a.end(), pred));
                std::sort(a.begin(), a.end(), comp);
                CHECK(a == sorted);
                a = input;
                CHECK(vibes::stable_partition(a.begin(), a.end(), pred) - a.begin() == count);
                CHECK(a == b);
                CHECK(vibes::partition_point(a.begin(), a.end(), pred) == a.begin() + count);
            };
            check_split(vibes::less_than{T{3}});
            check_split(vibes::equal_to{T{0}});
            auto a = input;
            std::make_heap(a.begin(), a.end(), comp);
            CHECK(vibes::is_heap(a.begin(), a.end(), comp));
            for (int i = 0; i < 10 && n; ++i) {
                a[rng() % n] = static_cast<T>(rng() % 254);
                CHECK(vibes::is_heap_until(a.begin(), a.end(), comp) == std::is_heap_until(a.begin(), a.end(), comp));
            }
            vibes::stable_sort(input.begin(), input.end(), comp);
            CHECK(input == sorted);
        }
    }
}

void stable_records() {
    struct record {
        int key;
        std::unique_ptr<int> position;
        std::array<unsigned, 64> payload;
    };
    std::mt19937 rng(217);
    for (int n : {0, 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 255, 257, 4097}) {
        std::vector<record> a;
        std::vector<std::pair<int, int>> expected;
        for (int i = 0; i < n; ++i) {
            const int k = static_cast<int>(rng() % 17);
            a.push_back({k, std::make_unique<int>(i), {}});
            expected.emplace_back(k, i);
        }
        std::sort(expected.begin(), expected.end());
        vibes::stable_sort(a.begin(), a.end(), [](const record& x, const record& y) { return x.key < y.key; });
        for (int i = 0; i < n; ++i)
            CHECK(a[i].key == expected[i].first && a[i].position && *a[i].position == expected[i].second);
    }
}

int main() {
    stable_records();
    exercise<unsigned>(std::less<>{});
    exercise<std::int64_t>(std::greater<>{});
    exercise<std::uint16_t>(std::less<>{});
    std::vector<std::pair<int, int>> records{{2,1},{1,4},{1,3},{2,2}};
    vibes::stable_sort(records.begin(), records.end(), [](auto a, auto b) { return a.first < b.first; });
    CHECK(records[0].second == 4 && records[1].second == 3 && records[2].second == 1);
}
