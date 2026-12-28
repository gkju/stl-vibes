#pragma once
// Three thin layers over an ordered set or map with stable iterators. Each uses a habit of
// the calls and not the shape of the keys. Only what a replay needs is here.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include <bit>
#include <cstdint>
#include <vector>

namespace fronts {
template<class S> constexpr bool is_map = !std::is_same_v<typename S::key_type, typename S::value_type>;
template<class S>
decltype(auto) key(const typename S::iterator& at) {
    if constexpr (is_map<S>) return (at->first); else return *at;
}
template<class K>
std::uint64_t mix(K k) { return static_cast<std::uint64_t>(k) * 0x9E3779B97F4A7C15u; }

// Tries the place of the last call and the one after it before searching.
template<class S>
class remembered {
    S set_;
    typename S::iterator at_ = set_.end(); // The last place, or end().

public:
    using key_type = typename S::key_type;
    using value_type = typename S::value_type;
    using iterator = typename S::iterator;

    // Whether at_ is now k's place. Moves one step at most.
    bool near(key_type k) {
        if (at_ == set_.end()) return false;
        if (key<S>(at_) == k) return true;
        if (!(key<S>(at_) < k)) return false;
        auto next = at_;
        if (++next == set_.end() || key<S>(next) != k) return false;
        at_ = next;
        return true;
    }
    iterator find(key_type k) {
        if (near(k)) return at_;
        const auto to = set_.find(k);
        if (to != set_.end()) at_ = to;
        return to;
    }
    std::pair<iterator, bool> insert(value_type v) {
        const key_type k = [&] { if constexpr (is_map<S>) return v.first; else return v; }();
        if (near(k)) return {at_, false};
        const auto r = set_.insert(std::move(v));
        at_ = r.first;
        return r;
    }
    std::size_t erase(key_type k) {
        if (near(k)) { at_ = set_.erase(at_); return 1; }
        return set_.erase(k); // at_ has another key, so it stays valid.
    }
    iterator lower_bound(key_type k) { return near(k) ? at_ : at_ = set_.lower_bound(k); }
    iterator begin() { return set_.begin(); }
    iterator end() { return set_.end(); }
    void clear() { set_.clear(); at_ = set_.end(); }
    std::size_t size() const { return set_.size(); }
    bool empty() const { return set_.empty(); }
};

// The places of up to Cells keys that were just used, by a hash of the key.
template<class S, int Bits = 8>
class recent {
    struct cell { typename S::key_type key{}; bool used = false; typename S::iterator at{}; };
    S set_;
    std::vector<cell> cells_ = std::vector<cell>(std::size_t{1} << Bits);

public:
    using key_type = typename S::key_type;
    using value_type = typename S::value_type;
    using iterator = typename S::iterator;

    cell& of(key_type k) { return cells_[mix(k) >> (64 - Bits)]; }
    iterator find(key_type k) {
        cell& c = of(k);
        if (c.used && c.key == k) return c.at;
        const auto to = set_.find(k);
        if (to != set_.end()) c = {k, true, to};
        return to;
    }
    std::pair<iterator, bool> insert(value_type v) {
        const key_type k = [&] { if constexpr (is_map<S>) return v.first; else return v; }();
        cell& c = of(k);
        if (c.used && c.key == k) return {c.at, false};
        const auto r = set_.insert(std::move(v));
        c = {k, true, r.first};
        return r;
    }
    std::size_t erase(key_type k) {
        cell& c = of(k);
        if (c.used && c.key == k) { c.used = false; set_.erase(c.at); return 1; }
        return set_.erase(k);
    }
    iterator lower_bound(key_type k) { return set_.lower_bound(k); }
    iterator begin() { return set_.begin(); }
    iterator end() { return set_.end(); }
    void clear() { set_.clear(); for (cell& c : cells_) c.used = false; }
    std::size_t size() const { return set_.size(); }
    bool empty() const { return set_.empty(); }
};

// One bit for each hash. A clear bit proves that the key is missing. At least 8 bits a key.
template<class S>
class filtered {
    S set_;
    int bits_ = 9;
    std::size_t marked_ = 0; // Insertions since the bits were last made.
    std::vector<std::uint64_t> seen_ = std::vector<std::uint64_t>(8);

    bool test(std::uint64_t h) const { h >>= 64 - bits_; return seen_[h / 64] >> h % 64 & 1; }
    void mark(std::uint64_t h) { h >>= 64 - bits_; seen_[h / 64] |= std::uint64_t{1} << h % 64; }
    void remake() {
        bits_ = std::max(9, static_cast<int>(std::bit_width(set_.size() * 16 - 1)));
        seen_.assign(std::size_t{1} << (bits_ - 6), 0);
        for (auto i = set_.begin(); i != set_.end(); ++i) mark(mix(key<S>(i)));
        marked_ = set_.size();
    }

public:
    using key_type = typename S::key_type;
    using value_type = typename S::value_type;
    using iterator = typename S::iterator;

    iterator find(key_type k) { return test(mix(k)) ? set_.find(k) : set_.end(); }
    std::pair<iterator, bool> insert(value_type v) {
        const key_type k = [&] { if constexpr (is_map<S>) return v.first; else return v; }();
        const auto r = set_.insert(std::move(v));
        if (r.second) {
            mark(mix(k));
            if (++marked_ * 8 > std::size_t{1} << bits_) remake();
        }
        return r;
    }
    std::size_t erase(key_type k) { return test(mix(k)) ? set_.erase(k) : 0; }
    iterator lower_bound(key_type k) { return set_.lower_bound(k); }
    iterator begin() { return set_.begin(); }
    iterator end() { return set_.end(); }
    void clear() { set_.clear(); seen_.assign(seen_.size(), 0); marked_ = 0; }
    std::size_t size() const { return set_.size(); }
    bool empty() const { return set_.empty(); }
};
} // namespace fronts
