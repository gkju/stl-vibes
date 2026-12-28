#pragma once
// An ordered set of pairs whose first halves all lie in a window that moves upwards, as in
// the queue of a shortest-path search. One slot for each first half, in a ring that grows
// to the width of the window, and a bitmap of the slots in use. After Dial's algorithm.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <utility>
#include <vector>
namespace fronts {
class window_set {
public:
    using key_type = std::pair<int, int>;
    using value_type = key_type;
    struct iterator {
        const window_set* s;
        key_type operator*() const { return s->front(); }
    };
    window_set() { make(64); }
    bool empty() const { return !size_; }
    std::size_t size() const { return size_; }
    iterator begin() const { return {this}; }
    bool insert(key_type k) {
        if (!size_) low_ = high_ = k.first;
        else if (k.first < low_) { while (static_cast<std::int64_t>(high_) - k.first >= width()) grow(); low_ = k.first; }
        else if (k.first > high_) {
            if (static_cast<std::int64_t>(k.first) - low_ >= width()) low_ = first();
            while (static_cast<std::int64_t>(k.first) - low_ >= width()) grow();
            high_ = k.first;
        }
        auto& s = slots_[at(k.first)];
        if (s.has(k.second)) return false;
        s.add(k.second);
        mark(at(k.first));
        ++size_;
        return true;
    }
    std::size_t erase(key_type k) {
        if (!size_ || k.first < low_ || k.first > high_) return 0;
        auto& s = slots_[at(k.first)];
        if (!s.drop(k.second)) return 0;
        if (s.empty()) clear(at(k.first));
        --size_;
        return 1;
    }
    void erase(iterator) { erase(front()); }
    key_type front() const { low_ = first(); return {low_, slots_[at(low_)].least()}; }

private:
    struct slot {
        std::uint32_t n = 0;
        int near[5];
        std::vector<int>* far = nullptr;
        ~slot() { delete far; }
        slot() = default;
        slot(slot&& o) noexcept : n(std::exchange(o.n, 0)), far(std::exchange(o.far, nullptr)) { std::copy(o.near, o.near + 5, near); }
        slot& operator=(slot&& o) noexcept { std::swap(n, o.n); std::swap(far, o.far); std::copy(o.near, o.near + 5, near); return *this; }
        bool empty() const { return !n; }
        int& v(std::uint32_t i) { return i < 5 ? near[i] : (*far)[i - 5]; }
        int v(std::uint32_t i) const { return i < 5 ? near[i] : (*far)[i - 5]; }
        bool has(int x) const { for (std::uint32_t i = 0; i < n; ++i) if (v(i) == x) return true; return false; }
        void add(int x) { if (n < 5) near[n] = x; else { if (!far) far = new std::vector<int>; far->push_back(x); } ++n; }
        bool drop(int x) {
            for (std::uint32_t i = 0; i < n; ++i) if (v(i) == x) { v(i) = v(n - 1); if (n > 5) far->pop_back(); --n; return true; }
            return false;
        }
        int least() const { int m = v(0); for (std::uint32_t i = 1; i < n; ++i) m = std::min(m, v(i)); return m; }
    };
    std::vector<slot> slots_;
    std::vector<std::uint64_t> used_;
    std::size_t size_ = 0;
    mutable int low_ = 0; // Not above the smallest first half.
    int high_ = 0;

    std::int64_t width() const { return static_cast<std::int64_t>(slots_.size()); }
    std::size_t at(int f) const { return static_cast<std::uint32_t>(f) & (slots_.size() - 1); }
    void mark(std::size_t i) { used_[i / 64] |= std::uint64_t{1} << i % 64; }
    void clear(std::size_t i) { used_[i / 64] &= ~(std::uint64_t{1} << i % 64); }
    void make(std::size_t n) { slots_ = std::vector<slot>(n); used_.assign(n / 64, 0); }
    int first() const {
        const std::size_t from = at(low_), words = used_.size();
        std::size_t w = from / 64;
        std::uint64_t bits = used_[w] & ~std::uint64_t{0} << from % 64;
        while (!bits) bits = used_[w = (w + 1) & (words - 1)];
        const std::size_t i = w * 64 + static_cast<std::size_t>(std::countr_zero(bits));
        return low_ + static_cast<int>((i - from) & (slots_.size() - 1));
    }
    void grow() {
        std::vector<slot> old = std::move(slots_);
        make(old.size() * 2);
        const std::size_t mask = old.size() - 1;
        for (std::size_t i = 0; i < old.size(); ++i) {
            slot& s = old[(static_cast<std::uint32_t>(low_) + i) & mask];
            if (s.empty()) continue;
            const std::size_t to = at(low_ + static_cast<int>(i));
            slots_[to] = std::move(s);
            mark(to);
        }
    }
};
} // namespace fronts
