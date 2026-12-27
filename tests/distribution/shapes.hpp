#pragma once

#include <cmath>
#include <cstdint>
#include <random>
#include <type_traits>
#include <utility>

// Keys of every shape that the tests feed to every distribution.
enum class shape { uniform, narrow, dense, ascending, descending, clustered, skewed, extremes, drifting, one_pile };
inline constexpr int shapes = 10;

template<class K>
class source {
    shape shape_;
    std::mt19937_64 rng_;
    std::uint64_t turn_ = 0;

    static K as(std::uint64_t v) {
        if constexpr (requires { typename K::second_type; })
            return K(static_cast<typename K::first_type>(v >> 3), static_cast<typename K::second_type>(v & 7));
        else return static_cast<K>(v);
    }

public:
    source(shape s, std::uint64_t seed) : shape_(s), rng_(seed) {}
    K operator()() {
        const std::uint64_t r = rng_();
        ++turn_;
        switch (shape_) {
        case shape::uniform:
            if constexpr (std::is_floating_point_v<K>) return static_cast<K>(static_cast<double>(r >> 11) * 0x1p-53);
            else return as(r);
        case shape::narrow: return as(1000000 + r % 20000);
        case shape::dense: return as(r % 3000);
        case shape::ascending: return as(turn_ * 5);
        case shape::descending: return as(10000000 - turn_ * 3);
        case shape::clustered: return as((r % 40) * 0x01234567u + (r >> 32) % 50);
        case shape::skewed: return as(static_cast<std::uint64_t>(std::exp(static_cast<double>(r % 40000) / 1000)));
        case shape::extremes:
            if constexpr (std::is_arithmetic_v<K>) {
                using l = std::numeric_limits<K>;
                if (r % 8 == 0) return l::max();
                if (r % 8 == 1) return l::lowest();
                if constexpr (std::is_floating_point_v<K>) {
                    if (r % 8 == 2) return l::infinity();
                    if (r % 8 == 3) return -l::infinity();
                    if (r % 8 == 4) return K(-0.0);
                    if (r % 8 == 5) return -static_cast<K>(r >> 40);
                }
            }
            return as(r >> 8);
        case shape::drifting: return as(turn_ * 1000 + r % 300000);
        default: return as(r % 2 ? 77 + r % 1000 : r);
        }
    }
};
