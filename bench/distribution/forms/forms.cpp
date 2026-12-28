// Three ways to find a uniform 32-bit key by its first bits, on random sets of N keys:
//   inline   distset: the bits name a cache line that holds the keys themselves
//   leaves F a table on the first bits, with 4-byte numbers of packed leaves of up to 30 keys.
//            There are at most F keys for each entry of the table
//   array F  the same over one sorted array, which can't change
// and fastfastset, the tree, to compare with.
//   forms N [form...]  prints CSV: n, form, operation, value. Nanoseconds or bytes.
// These are prototypes. The leaves do not accept the key 2^32 - 1, and need AVX-512.
#include <vibes/distset.hpp>
#include <vibes/fastset.hpp>

#include <immintrin.h>
#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace { long heap = 0; }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    heap += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void* operator new(std::size_t n, std::align_val_t a) {
    void* p = std::aligned_alloc(static_cast<std::size_t>(a), (n + static_cast<std::size_t>(a) - 1) / static_cast<std::size_t>(a) * static_cast<std::size_t>(a));
    if (!p) throw std::bad_alloc();
    heap += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void operator delete(void* p) noexcept {
    if (p) heap -= static_cast<long>(malloc_usable_size(p) + 8);
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete(void* p, std::align_val_t) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { ::operator delete(p); }

namespace {
using u32 = std::uint32_t;
using u64 = std::uint64_t;

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
template<class T> void keep(T v) { asm volatile("" : : "r"(v)); }

template<int PerEntry>
class leaves {
    static constexpr int room = 30;
    static constexpr u32 none = ~u32{0};
    struct alignas(64) leaf {
        u32 keys[room];
        u32 next = none;
        u32 count = 0;
        std::uint32_t used() const { return (u32{1} << count) - 1; }
        template<class Compare> std::uint32_t compare(Compare f) const {
            const __m512i a = _mm512_load_si512(keys), b = _mm512_load_si512(keys + 16);
            return (f(a) | static_cast<u32>(f(b)) << 16) & used();
        }
        u32 rank(u32 k) const { // Keys before k.
            const __m512i x = _mm512_set1_epi32(static_cast<int>(k));
            return static_cast<u32>(std::popcount(compare([&](__m512i v) { return u32{_mm512_cmplt_epu32_mask(v, x)}; })));
        }
        std::uint32_t match(u32 k) const {
            const __m512i x = _mm512_set1_epi32(static_cast<int>(k));
            return compare([&](__m512i v) { return u32{_mm512_cmpeq_epu32_mask(v, x)}; });
        }
    };
    std::vector<leaf> leaves_ = std::vector<leaf>(1);
    std::vector<u32> table_ = std::vector<u32>(17, 0); // The last leaf that starts at or before the first key of the entry, and one entry more.
    std::vector<u32> free_;
    int shift_ = 28;
    std::size_t size_ = 0;

    // The leaf k belongs to: the last one that starts at or before it.
    std::pair<u32, u32> locate(u32 k) const {
        u32 l = table_[k >> shift_], r = leaves_[l].rank(k);
        while (r == leaves_[l].count && leaves_[l].next != none) {
            const leaf& next = leaves_[leaves_[l].next];
            const u32 there = next.rank(k);
            if (there == 0 && (next.count == 0 || next.keys[0] != k)) break;
            l = leaves_[l].next;
            r = there;
        }
        return {l, r};
    }
    void redo(int bits) {
        shift_ = 32 - bits;
        table_.assign((std::size_t{1} << bits) + 1, 0);
        u32 at = 0;
        for (u32 l = leaves_[0].next; l != none; l = leaves_[l].next) {
            const std::size_t from = ((static_cast<u64>(leaves_[l].keys[0]) - 1) >> shift_) + 1;
            while (at < from) table_[at++] = last_;
            last_ = l;
        }
        while (at < table_.size()) table_[at++] = last_;
        last_ = 0;
    }
    u32 last_ = 0;
    void retarget(u32 from, u32 to, std::size_t i) {
        for (; i < table_.size() && table_[i] == from; ++i) table_[i] = to;
    }
    void split(u32 l) {
        u32 n;
        if (free_.empty()) { n = static_cast<u32>(leaves_.size()); leaves_.emplace_back(); }
        else { n = free_.back(); free_.pop_back(); }
        leaf &a = leaves_[l], &b = leaves_[n];
        std::memcpy(b.keys, a.keys + room / 2, sizeof(u32) * (room - room / 2));
        a.count = room / 2;
        b.count = room - room / 2;
        b.next = a.next;
        a.next = n;
        retarget(l, n, ((static_cast<u64>(b.keys[0]) - 1) >> shift_) + 1);
    }

public:
    std::size_t size() const { return size_; }
    double fill() const { return static_cast<double>(size_) / static_cast<double>(table_.size() - 1); }
    bool contains(u32 k) const {
        const std::size_t i = k >> shift_;
        u32 l = table_[i];
        const u32 end = table_[i + 1];
        for (;;) {
            const u32 m = leaves_[l].match(k);
            if (l == end) [[likely]] return m != 0; // No jump on m, which would let the CPU guess the answer.
            if (m) return true;
            l = leaves_[l].next;
        }
    }
    const u32* lower_bound(u32 k) const {
        for (u32 l = table_[k >> shift_]; l != none; l = leaves_[l].next)
            if (const u32 r = leaves_[l].rank(k); r < leaves_[l].count) return &leaves_[l].keys[r];
        return nullptr;
    }
    void insert(u32 k) {
        auto [l, r] = locate(k);
        if (r < leaves_[l].count && leaves_[l].keys[r] == k) return;
        if (leaves_[l].count == room) {
            split(l);
            std::tie(l, r) = locate(k);
        }
        leaf& a = leaves_[l];
        std::memmove(a.keys + r + 1, a.keys + r, sizeof(u32) * (a.count - r));
        a.keys[r] = k;
        ++a.count;
        if (++size_ > (table_.size() - 1) * PerEntry) redo(33 - shift_);
    }
    void erase(u32 k) {
        const auto [l, r] = locate(k);
        leaf& a = leaves_[l];
        if (r == a.count || a.keys[r] != k) return;
        std::memmove(a.keys + r, a.keys + r + 1, sizeof(u32) * (a.count - r - 1));
        --a.count;
        --size_;
        if (a.count > room / 3 || a.next == none) return;
        const u32 n = a.next;
        leaf& b = leaves_[n];
        if (a.count && a.count + b.count > room * 4 / 5) return; // An empty leaf only at the end.
        // The entries that name b are next to each other, and reach the first one after its first key or end just before.
        std::size_t i = ((static_cast<u64>(b.keys[0]) - 1) >> shift_) + 1;
        while (i && table_[i - 1] == n) --i;
        retarget(n, l, i);
        std::memcpy(a.keys + a.count, b.keys, sizeof(u32) * b.count);
        a.count += b.count;
        a.next = b.next;
        b.count = 0;
        free_.push_back(n);
    }
    template<class F> void for_each(F f) const {
        for (u32 l = 0; l != none; l = leaves_[l].next) for (u32 i = 0; i < leaves_[l].count; ++i) f(leaves_[l].keys[i]);
    }
};

template<int PerEntry>
class array {
    std::vector<u32> keys_, table_;
    int shift_ = 0;

public:
    void build(const std::vector<u32>& in) {
        keys_.reserve(in.size() + 16);
        keys_ = in;
        std::sort(keys_.begin(), keys_.end());
        keys_.erase(std::unique(keys_.begin(), keys_.end()), keys_.end());
        const std::size_t n = keys_.size();
        const int bits = std::max(1, static_cast<int>(std::bit_width((n - 1) / PerEntry)));
        shift_ = 32 - bits;
        keys_.resize(n + 16, ~u32{0});
        keys_.resize(n); // The padding stays readable in the reserved memory.
        table_.resize((std::size_t{1} << bits) + 1);
        std::size_t at = 0;
        for (std::size_t i = 0; i < table_.size(); ++i) {
            while (at < n && keys_[at] < static_cast<u64>(i) << shift_) ++at;
            table_[i] = static_cast<u32>(at);
        }
    }
    std::size_t size() const { return keys_.size(); }
    double fill() const { return static_cast<double>(size()) / static_cast<double>(table_.size() - 1); }
    bool contains(u32 k) const {
        const std::size_t i = k >> shift_;
        const u32 *p = keys_.data() + table_[i], *end = keys_.data() + table_[i + 1];
        const __m512i x = _mm512_set1_epi32(static_cast<int>(k));
        for (;; p += 16) {
            if (const u32 m = _mm512_cmpeq_epu32_mask(_mm512_loadu_si512(p), x)) return p + std::countr_zero(m) < keys_.data() + keys_.size();
            if (p + 16 >= end) [[likely]] return false;
        }
    }
    const u32* lower_bound(u32 k) const {
        const u32 *p = keys_.data() + table_[k >> shift_], *end = keys_.data() + keys_.size();
        const __m512i x = _mm512_set1_epi32(static_cast<int>(k));
        for (;; p += 16) {
            const int r = std::popcount(u32{_mm512_cmplt_epu32_mask(_mm512_loadu_si512(p), x)});
            if (r < 16) [[likely]] return p + r < end ? p + r : nullptr;
        }
    }
    template<class F> void for_each(F f) const { for (const u32 k : keys_) f(k); }
};

template<class S>
u32 bound(const S& s, u32 k) {
    const auto at = s.lower_bound(k);
    if constexpr (requires { s.end(); }) return at != s.end() ? *at : 0;
    else return at ? *at : 0;
}

template<class S>
void run(const std::string& name, std::size_t n) {
    const auto row = [&](const char* op, double v) { std::printf("%zu,%s,%s,%.4g\n", n, name.c_str(), op, v); };
    const std::size_t probes = 1 << 18, sets = std::max<std::size_t>(1, 65536 / n);
    std::mt19937_64 rng(3);
    std::vector<std::vector<u32>> in(sets, std::vector<u32>(n)), out = in;
    for (std::size_t j = 0; j < sets; ++j) { // Even, so odd keys are never there, and all different.
        std::vector<u32> v;
        while (v.size() < 2 * n) {
            while (v.size() < 2 * n + 8) v.push_back(static_cast<u32>(rng()) & ~u32{1});
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
        std::shuffle(v.begin(), v.end(), rng);
        std::copy_n(v.begin(), n, in[j].begin());
        std::copy_n(v.begin() + static_cast<long>(n), n, out[j].begin());
    }
    std::vector<u32> which(probes), hit(probes), miss(probes);
    for (std::size_t i = 0; i < probes; ++i) {
        which[i] = static_cast<u32>(rng() % sets);
        hit[i] = in[which[i]][rng() % n];
        miss[i] = static_cast<u32>(rng()) | 1;
    }
    miss.back() = 1;
    const long before = heap;
    std::vector<S> s(sets);
    constexpr bool fixed = requires(S t) { t.build(in[0]); };
    double t = now();
    for (std::size_t j = 0; j < sets; ++j)
        if constexpr (fixed) s[j].build(in[j]);
        else for (const u32 k : in[j]) s[j].insert(k);
    row("insert", (now() - t) / static_cast<double>(n * sets));
    std::size_t live = 0;
    for (const S& x : s) live += x.size();
    row("bytes", static_cast<double>(heap - before) / static_cast<double>(live));
    if constexpr (requires { s[0].fill(); }) row("keys_per_entry", s[0].fill());
    if constexpr (requires { s[0].inspect().buckets(); }) row("keys_per_entry", static_cast<double>(s[0].size()) / static_cast<double>(s[0].inspect().buckets()));
    const auto probe = [&](const char* op, const std::vector<u32>& k, auto f) {
        double best = 1e30;
        for (int r = 0; r < 4; ++r) {
            u64 sum = 0;
            t = now();
            for (std::size_t i = 0; i < probes; ++i) sum += f(s[which[i]], k[i]);
            keep(sum);
            if (r) best = std::min(best, now() - t); // The first only warms up.
        }
        row(op, best / static_cast<double>(probes));
    };
    probe("find_hit", hit, [](const S& x, u32 k) { return x.contains(k); });
    probe("find_miss", miss, [](const S& x, u32 k) { return x.contains(k); });
    probe("lower_bound", miss, [](const S& x, u32 k) { return bound(x, k); });
    { // Each search needs the answer of the one before.
        u32 last = 1;
        t = now();
        for (std::size_t i = 0; i < probes; ++i) {
            const std::size_t j = i ^ (last ^ 1);
            last = s[which[j]].contains(hit[j]);
            asm volatile("" : "+r"(last));
        }
        row("find_waiting", (now() - t) / static_cast<double>(probes));
        last = 0;
        t = now();
        for (std::size_t i = 0; i < probes; ++i) { // The key itself comes back, so the xor is always 0.
            const std::size_t j = i ^ last;
            last = bound(s[which[j]], hit[j]) ^ hit[j];
            asm volatile("" : "+r"(last));
        }
        row("lower_bound_waiting", (now() - t) / static_cast<double>(probes));
    }
    for (int r = 0; r < 2; ++r) {
        u64 sum = 0;
        t = now();
        for (const S& x : s) x.for_each([&](u32 k) { sum += k; });
        keep(sum);
    }
    row("walk_all", (now() - t) / static_cast<double>(live));
    if constexpr (!fixed) {
        t = now();
        for (std::size_t i = 0; i < n; ++i) for (std::size_t j = 0; j < sets; ++j) {
            s[j].erase(in[j][i]);
            s[j].insert(out[j][i]);
        }
        row("replace", (now() - t) / static_cast<double>(2 * n * sets));
        for (std::size_t j = 0; j < sets; ++j) { // Everything is where it should be.
            std::sort(out[j].begin(), out[j].end());
            out[j].erase(std::unique(out[j].begin(), out[j].end()), out[j].end());
            std::size_t at = 0;
            bool same = true;
            s[j].for_each([&](u32 k) { same &= at < out[j].size() && out[j][at++] == k; });
            for (const u32 k : out[j]) same &= s[j].contains(k) && bound(s[j], k) == k && !s[j].contains(k + 1);
            if (!same || at != out[j].size()) { std::fprintf(stderr, "%s is wrong\n", name.c_str()); std::exit(1); }
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::size_t n = argc > 1 ? static_cast<std::size_t>(std::atoll(argv[1])) : 65536;
    const auto wanted = [&](const char* name) {
        for (int i = 2; i < argc; ++i) if (std::string(argv[i]) == name) return true;
        return argc <= 2;
    };
    if (wanted("tree")) run<vibes::fastfastset<u32>>("tree", n);
    if (wanted("inline")) run<vibes::distset<u32>>("inline", n);
    if (wanted("leaves1")) run<leaves<1>>("leaves1", n);
    if (wanted("leaves2")) run<leaves<2>>("leaves2", n);
    if (wanted("leaves4")) run<leaves<4>>("leaves4", n);
    if (wanted("leaves8")) run<leaves<8>>("leaves8", n);
    if (wanted("leaves16")) run<leaves<16>>("leaves16", n);
    if (wanted("array2")) run<array<2>>("array2", n);
    if (wanted("array8")) run<array<8>>("array8", n);
}
