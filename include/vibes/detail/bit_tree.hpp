#pragma once

#include "bminus_nodes.hpp"

// One bit for each of n places. Every further level has one bit for each word of the
// level below that is not zero, so the next set bit is at most 2 words per level away.
namespace vibes::detail {

class bit_tree {
    using word = std::uint64_t;
    static constexpr int most = 7;
    using block = bminus::raw_block<64>;

    word* level_[most] = {};
    int levels_ = 0;
    std::size_t places_ = 0;
    block block_;

    static std::size_t words(std::size_t bits) noexcept { return (bits + 63) / 64; }

public:
    std::size_t places() const noexcept { return places_; }

    // The memory that a tree of so many places takes.
    static std::size_t bytes_for(std::size_t places) noexcept {
        std::size_t total = 0;
        for (std::size_t n = words(places); ; n = words(n)) { total += n; if (n <= 1) break; }
        return total * sizeof(word);
    }
    // All bits are 0 afterwards. The tree held no memory before.
    template<class A>
    void allocate(const A& alloc, std::size_t places) {
        const block b = block::allocate(alloc, bytes_for(places));
        use(b.aligned(), places);
        block_ = b;
    }
    // The same in memory that the caller gives back, after release().
    [[gnu::always_inline]] void use(std::byte* memory, std::size_t places) noexcept {
        word* at = reinterpret_cast<word*>(memory);
        std::uninitialized_fill_n(at, bytes_for(places) / sizeof(word), word{0});
        places_ = places;
        levels_ = 0;
        for (std::size_t n = words(places); ; n = words(n)) {
            level_[levels_++] = at;
            at += n;
            if (n <= 1) break;
        }
    }
    // The same bits as a tree of the same size.
    void set_as(const bit_tree& o) noexcept { std::memcpy(level_[0], o.level_[0], bytes_for(places_)); }
    // The same for trees of up to 64 places.
    void set_first(const bit_tree& o) noexcept { *level_[0] = *o.level_[0]; }
    template<class A>
    void release(const A& alloc) noexcept {
        block_.deallocate(alloc);
        *this = bit_tree();
    }
    std::size_t bytes() const noexcept { return block_.units * sizeof(block::unit); }

    bool test(std::size_t i) const noexcept { return level_[0][i / 64] >> (i % 64) & 1; }
    word low_word(std::size_t w) const noexcept { return level_[0][w]; }
    // Both return whether the bit changed.
    bool set(std::size_t i) noexcept {
        for (int l = 0; l < levels_; ++l) {
            word& w = level_[l][i / 64];
            const word before = w, bit = word{1} << (i % 64);
            w |= bit;
            if (before) return l > 0 || !(before & bit);
            i /= 64;
        }
        return true;
    }
    bool reset(std::size_t i) noexcept {
        word& w = level_[0][i / 64];
        const word bit = word{1} << (i % 64);
        if (!(w & bit)) return false;
        w &= ~bit;
        for (int l = 1; l < levels_ && !level_[l - 1][i / 64]; ++l) {
            i /= 64;
            level_[l][i / 64] &= ~(word{1} << (i % 64));
        }
        return true;
    }

    static constexpr std::size_t none = ~std::size_t{0};
    // The first set place that is i or later. i may be places().
    std::size_t next(std::size_t i) const noexcept {
        if (i >= places_) return none;
        for (int l = 0; l < levels_; ++l) {
            if (const word w = level_[l][i / 64] >> (i % 64)) {
                i += static_cast<std::size_t>(std::countr_zero(w));
                while (l--) i = i * 64 + static_cast<std::size_t>(std::countr_zero(level_[l][i]));
                return i;
            }
            i = i / 64 + 1;
            if (l + 1 == levels_ || i >= words_at(l)) return none;
        }
        return none;
    }
    // The last set place before i.
    std::size_t previous(std::size_t i) const noexcept {
        for (int l = 0; l < levels_; ++l) {
            if (i == 0) return none;
            --i;
            if (const word w = level_[l][i / 64] << (63 - i % 64)) {
                i -= static_cast<std::size_t>(std::countl_zero(w));
                while (l--) i = i * 64 + 63 - static_cast<std::size_t>(std::countl_zero(level_[l][i]));
                return i;
            }
            i /= 64;
        }
        return none;
    }

private:
    std::size_t words_at(int l) const noexcept {
        std::size_t n = words(places_);
        while (l--) n = words(n);
        return n;
    }
};

} // namespace vibes::detail
