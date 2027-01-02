#pragma once

#include "../distribution.hpp"
#include "bit_tree.hpp"
#include "failure.hpp"
#include "rest_tree.hpp"

// Buckets in key order. The distribution says which bucket a key belongs to, so a
// lookup reads one bucket and searches nothing. Invariants, checked by
// tests/distribution:
//
// - place() never decreases as keys grow, so every key of a bucket comes before
//   every key of the next one.
// - A bucket holds up to 15 keys in order. If more belong to it, it holds the
//   smallest, spilled is set, and the others are in rest_. A spilled bucket is
//   never empty.
// - extra::occupied has a bit for each bucket that is not empty.
//
// Growing makes new buckets in one pass over all keys. The same happens, with the
// distribution fitted again to the present keys, when too many keys have spilled.
// If that does not help, there are no buckets and rest_ is an ordinary tree with all keys.
namespace vibes::detail {

// Up to 15 keys and their count, in one cache line for 32-bit keys and two for 64-bit.
template<class Bits>
struct alignas(64) key_bucket {
    static constexpr int room = 15;
    Bits keys[room];
    std::uint8_t count;
    std::uint8_t spilled;
    std::uint8_t unused[sizeof(Bits) - 2];

    std::uint32_t used() const noexcept { return (std::uint32_t{1} << count) - 1; }
    // How many keys are before k, or with Inclusive not after it.
    template<bool Inclusive>
    int rank(Bits k) const noexcept {
#if VIBES_BMINUS_AVX512
        static_assert(sizeof(key_bucket) == 16 * sizeof(Bits));
        std::uint32_t before;
        if constexpr (sizeof(Bits) == 4) before = _mm512_cmp_epu32_mask(low(), _mm512_set1_epi32(static_cast<int>(k)), Inclusive ? _MM_CMPINT_LE : _MM_CMPINT_LT);
        else {
            const __m512i x = _mm512_set1_epi64(static_cast<long long>(k));
            constexpr auto op = Inclusive ? _MM_CMPINT_LE : _MM_CMPINT_LT;
            before = _mm512_cmp_epu64_mask(low(), x, op) | static_cast<std::uint32_t>(_mm512_cmp_epu64_mask(high(), x, op)) << 8;
        }
        return std::popcount(before & used());
#else
        int n = 0;
        for (int i = 0; i < count; ++i) n += Inclusive ? keys[i] <= k : keys[i] < k;
        return n;
#endif
    }
    // The one bit of the cell with k, or 0.
    std::uint32_t match(Bits k) const noexcept {
#if VIBES_BMINUS_AVX512
        if constexpr (sizeof(Bits) == 4) return _mm512_cmpeq_epi32_mask(low(), _mm512_set1_epi32(static_cast<int>(k))) & used();
        else {
            const __m512i x = _mm512_set1_epi64(static_cast<long long>(k));
            return (_mm512_cmpeq_epi64_mask(low(), x) | static_cast<std::uint32_t>(_mm512_cmpeq_epi64_mask(high(), x)) << 8) & used();
        }
#else
        std::uint32_t found = 0;
        for (int i = 0; i < count; ++i) found |= static_cast<std::uint32_t>(keys[i] == k) << i;
        return found;
#endif
    }
    // Neither checks the count, which is less than room for insert(). With AVX-512 the
    // count is written together with the keys, so a search right after it need not wait.
    void insert(int p, Bits k) noexcept {
#if VIBES_BMINUS_AVX512
        const std::uint32_t here = std::uint32_t{1} << p, after = 0xffffu & (0xfffeu << p);
        if constexpr (sizeof(Bits) == 4) {
            const __m512i v = low();
            __m512i t = _mm512_mask_expand_epi32(_mm512_set1_epi32(static_cast<int>(k)), static_cast<__mmask16>(~here), v);
            t = _mm512_mask_add_epi32(t, 0x8000, v, _mm512_set1_epi32(1));
            _mm512_store_si512(keys, t);
        } else {
            const __m512i a = low(), b = high(), x = _mm512_set1_epi64(static_cast<long long>(k));
            __m512i c = _mm512_mask_alignr_epi64(a, static_cast<__mmask8>(after), a, a, 7);
            __m512i d = _mm512_mask_alignr_epi64(b, static_cast<__mmask8>(after >> 8), b, a, 7);
            c = _mm512_mask_mov_epi64(c, static_cast<__mmask8>(here), x);
            d = _mm512_mask_mov_epi64(d, static_cast<__mmask8>(here >> 8), x);
            d = _mm512_mask_add_epi64(d, 0x80, b, _mm512_set1_epi64(1));
            _mm512_store_si512(keys, c);
            _mm512_store_si512(keys + 8, d);
        }
#else
        for (int i = count++; i > p; --i) keys[i] = keys[i - 1];
        keys[p] = k;
#endif
    }
    void erase(int p) noexcept {
#if VIBES_BMINUS_AVX512
        const std::uint32_t from = 0xffffu & (0xffffu << p);
        if constexpr (sizeof(Bits) == 4) {
            const __m512i v = low();
            __m512i t = _mm512_mask_alignr_epi32(v, static_cast<__mmask16>(from), v, v, 1);
            t = _mm512_mask_sub_epi32(t, 0x8000, v, _mm512_set1_epi32(1));
            _mm512_store_si512(keys, t);
        } else {
            const __m512i a = low(), b = high();
            const __m512i c = _mm512_mask_alignr_epi64(a, static_cast<__mmask8>(from), b, a, 1);
            __m512i d = _mm512_mask_alignr_epi64(b, static_cast<__mmask8>(from >> 8), b, b, 1);
            d = _mm512_mask_sub_epi64(d, 0x80, b, _mm512_set1_epi64(1));
            _mm512_store_si512(keys, c);
            _mm512_store_si512(keys + 8, d);
        }
#else
        --count;
        for (int i = p; i < count && i + 1 < room; ++i) keys[i] = keys[i + 1]; // The second test is for GCC's warnings.
#endif
    }

#if VIBES_BMINUS_AVX512
private:
    __m512i low() const noexcept { return _mm512_load_si512(keys); }
    __m512i high() const noexcept { return _mm512_load_si512(keys + 8); }
#endif
};

template<class Key, class Bits, class Code, class Dist> struct places_for;
template<class Key, class Bits, class Code, auto... V>
struct places_for<Key, Bits, Code, dist::uniform<V...>> {
    using type = uniform_places<Key, Bits, Code>;
    using given = dist::uniform<V...>;
    static constexpr bool known = given::known;
    static constexpr std::size_t expected = given::expected;
    static void knots(Bits* to) noexcept {
        if constexpr (known) {
            to[0] = Code::to(key_from<Key>(given::lo, false));
            to[1] = Code::to(key_from<Key>(given::hi, true));
            if (to[1] < to[0]) std::swap(to[0], to[1]); // With std::greater.
        }
    }
};
template<class Key, class Bits, class Code, class Table>
struct places_for<Key, Bits, Code, dist::quantiles<Table>> {
    using type = quantile_places<Bits>;
    static constexpr bool known = !std::is_void_v<Table>;
    static constexpr std::size_t expected = [] { if constexpr (known) return static_cast<std::size_t>(Table::expected); else return std::size_t{0}; }();
    static void knots(Bits* to) noexcept {
        if constexpr (known) {
            for (std::size_t i = 0; i < type::samples; ++i) to[i] = Code::to(static_cast<Key>(Table::knots[i]));
            if (to[type::samples - 1] < to[0]) std::reverse(to, to + type::samples);
        }
    }
};

template<class Key, class Mapped, class Dist, class Compare, class Allocator>
class bucket_core {
public:
    using code = order_bits<Key, Compare>;
    using bits = typename code::bits;
    static constexpr bool is_map = !std::is_same_v<Mapped, bminus::none>;
    static constexpr bool all_plain = bminus::plain<Mapped>;

private:
    using places = places_for<Key, bits, code, Dist>;
    using mapper = typename places::type;
    using rest = rest_tree<bits, Mapped, Allocator>;
    static constexpr int room = key_bucket<bits>::room;
    using values = bminus::cells<std::conditional_t<is_map, Mapped, bminus::absent<2>>, room>;
    struct bucket : key_bucket<bits> { [[no_unique_address]] values mapped; };
    using block = bminus::raw_block<64>;

    // What only slow paths need, in the same block right before the buckets. A single
    // bucket goes without it: it has no neighbours, and is made again before it spills.
    struct alignas(64) extra {
        bit_tree occupied;
        std::size_t spills = 0;   // Insertions into rest_ since the buckets were made.
        std::size_t patience = 0; // Make them again after so many.
        std::size_t above = 0, below = 0; // How many of the spills went to the last and the first bucket.
    };

    // What a lookup or an insertion reads comes first.
    bucket* buckets_ = nullptr;   // Null if every key is in rest_.
    std::uint32_t count_ = 0;     // Of the buckets.
    std::uint8_t failures_ = 0;   // How often in a row making buckets again did not help.
    bool fitted_ = false;         // To the keys, and no longer the given distribution.
    std::uint8_t lead_ = 0;       // Where the buckets or their extra begin in the block, in units.
    std::size_t inside_ = 0;      // Keys in buckets.
    std::ptrdiff_t limit_ = 0;    // Grow before inside_ gets past this. If buckets did not help, minus
                                  // the insertions until they are tried again.
    [[no_unique_address]] mapper places_;
    rest rest_;
    [[no_unique_address]] Allocator alloc_;

    // Only with more than one bucket.
    extra& more() const noexcept { return reinterpret_cast<extra*>(buckets_)[-1]; }

public:
    bucket_core() = default;
    explicit bucket_core(const Allocator& alloc) : rest_(alloc), alloc_(alloc) {}
    bucket_core(const bucket_core&) = delete;
    ~bucket_core() { clear(); }

    const Allocator& allocator() const noexcept { return alloc_; }
    std::size_t size() const noexcept { return inside_ + rest_.size(); }
    // For tests, benchmarks and tuning.
    std::size_t outside() const noexcept { return rest_.size(); }
    std::size_t buckets() const noexcept { return count_; }

    // -------------------------------------------------------- searching

    bool contains(bits k) const {
        if (!buckets_) [[unlikely]] return rest_.contains(k);
        const bucket& b = buckets_[places_.place(k)];
        const bool here = b.match(k) != 0;
        if (b.spilled) [[unlikely]] return here || (k > b.keys[b.count - 1] && rest_.contains(k));
        return here;
    }
    spot find(bits k) const {
        if (!buckets_) [[unlikely]] return anywhere(rest_.find(k));
        const std::size_t i = places_.place(k);
        const bucket& b = buckets_[i];
        if (const std::uint32_t m = b.match(k)) return {i, std::countr_zero(m)};
        if (b.spilled) [[unlikely]] return in_rest(i, rest_.find(k));
        return {};
    }
    template<bool Inclusive>
    spot bound(bits k) const {
        if (!buckets_) [[unlikely]] return anywhere(rest_.template bound<Inclusive>(k));
        const std::size_t i = places_.place(k);
        const bucket& b = buckets_[i];
        const int r = b.template rank<Inclusive>(k);
        if (r < b.count) [[likely]] return {i, r};
        if (b.spilled) [[unlikely]] if (const spot s = in_rest(i, rest_.template bound<Inclusive>(k)); !s.at_end()) return s;
        return first_from(i + 1);
    }
    spot first() const { return count_ ? first_from(0) : anywhere(rest_.first()); }
    spot next(spot s) const {
        if (!buckets_) [[unlikely]] return anywhere(rest_.next({s.leaf, s.pos}));
        const bucket& b = buckets_[s.where];
        if (s.leaf == bminus::nowhere) {
            if (s.pos + 1 < b.count) [[likely]] return {s.where, s.pos + 1};
            if (b.spilled) [[unlikely]] if (const spot t = in_rest(s.where, rest_.template bound<false>(b.keys[b.count - 1])); !t.at_end()) return t;
        } else if (const spot t = in_rest(s.where, rest_.next({s.leaf, s.pos})); !t.at_end()) return t;
        return first_from(s.where + 1);
    }
    // The last key before k, and the last of all.
    spot before(bits k) const {
        if (!buckets_) [[unlikely]] return anywhere(rest_.before(k));
        const std::size_t i = places_.place(k);
        const bucket& b = buckets_[i];
        if (b.spilled) if (const spot s = in_rest(i, rest_.before(k)); !s.at_end()) return s;
        if (const int r = b.template rank<false>(k)) return {i, r - 1};
        return last_before(i);
    }
    spot last() const { return count_ ? last_before(count_) : anywhere(rest_.last()); }

    bits key(const spot& s) const noexcept { return s.leaf == bminus::nowhere ? buckets_[s.where].keys[s.pos] : rest_.key({s.leaf, s.pos}); }
    Mapped& value(const spot& s) const noexcept requires is_map {
        return s.leaf == bminus::nowhere ? const_cast<Mapped&>(buckets_[s.where].mapped[s.pos]) : *rest_.value({s.leaf, s.pos});
    }

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized" // c is only read once started is true.
#endif
    // Call f(bits), or f(bits, value), in order from s on, up to but not including hi.
    // Stops when f returns false.
    template<class F>
    void walk(const spot& s, const bits* hi, F f) const {
        if (s.at_end()) return;
        if (!count_) return rest_.walk({s.leaf, s.pos}, hi, f);
        const std::size_t last = hi ? places_.place(*hi) : count_ - 1;
        typename rest::cursor c;
        bool started = s.leaf != bminus::nowhere;
        if (started) c = rest_.start(rest_.key({s.leaf, s.pos}));
        int p = started ? room : s.pos;
        // Buckets differ in size, so a loop over each would mispredict its end every
        // time. Sets copy keys from several buckets first, more as the walk gets longer.
        static constexpr int most = is_map ? 1 : 256;
        bits batch[most + 16];
        int have = 0, enough = 1;
        const auto hand_over = [&] {
            if constexpr (!is_map) for (int i = 0; i < have; ++i) if (!call(f, batch[i], [] { return bminus::none{}; })) return false;
            have = 0;
            enough = std::min(enough * 4, most);
            return true;
        };
        for (std::size_t i = s.where; i <= last; ) { // bit_tree::none is larger than last.
            const bucket& b = buckets_[i];
            const int n = hi && i == last ? b.template rank<false>(*hi) : b.count;
            if constexpr (is_map) {
                for (; p < n; ++p) if (!call(f, b.keys[p], [&]() -> decltype(auto) { return b.mapped[p]; })) return;
            } else if (p == 0) {
                std::memcpy(batch + have, b.keys, sizeof b.keys);
                have += n;
            } else for (; p < n; ++p) batch[have++] = b.keys[p];
            if (have >= enough && !hand_over()) return;
            if (b.spilled) [[unlikely]] {
                if (!hand_over()) return;
                if (!started) c = rest_.start(b.keys[b.count - 1]);
                started = true;
                for (; c.leaf != bminus::nowhere; rest_.step(c)) {
                    const bits k = rest_.key({c.leaf, c.pos});
                    if ((hi && k >= *hi) || places_.place(k) != i) break;
                    if (!call_rest(f, k, c)) return;
                }
            }
            p = 0;
            ++i;
            if (i > last) break;
            if (!buckets_[i].count) [[unlikely]] i = next_used(i);
        }
        hand_over();
    }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

    // --------------------------------------------------------- changing

    // Insert k unless it is there.
    template<class... Args>
    std::pair<spot, bool> add(bits k, Args&&... args) {
        if (static_cast<std::ptrdiff_t>(inside_) < limit_) [[likely]] { // So there are buckets.
#if defined(__GNUC__) && !defined(__clang__)
            if (!buckets_) __builtin_unreachable(); // Or GCC 15 warns about writing to a null pointer.
#endif
            const std::size_t i = places_.place(k);
            bucket& b = buckets_[i];
            const int r = b.template rank<false>(k);
            if (r < b.count && b.keys[r] == k) return {spot{i, r}, false};
            if (b.count < room && !b.spilled) [[likely]] {
                Mapped m(std::forward<Args>(args)...);
                put(i, r, k, std::move(m));
                return {spot{i, r}, true};
            }
        }
        return add_slowly(k, std::forward<Args>(args)...);
    }
    bool remove(bits k) {
        if (!buckets_) [[unlikely]] return rest_.erase(k);
        const std::size_t i = places_.place(k);
        bucket& b = buckets_[i];
        const std::uint32_t m = b.match(k);
        if (!m) [[unlikely]] return b.spilled && rest_.erase(k);
        drop(i, std::countr_zero(m));
        if (!b.count) [[unlikely]] refill(i, k);
        return true;
    }

    // Get ready for n keys, spread as the distribution says or as the present ones are.
    void reserve(std::size_t n) { if (n > size()) rebuild(n, false); }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<Mapped>)
            for (std::size_t i = next_used(0); i != bit_tree::none; i = next_used(i + 1))
                for (int p = 0; p < buckets_[i].count; ++p) buckets_[i].mapped.destroy(p);
        rest_.clear();
        drop_buckets();
    }
    // This container is empty. If this throws, clear() has to follow.
    void copy(const bucket_core& o) {
        if (!o.rest_.empty()) rest_ = o.rest_;
        if (o.count_) copy_buckets(o);
        copy_counts(o);
    }
    // Become a copy in the memory that is there, if both have one bucket. Returns whether it did.
    // The allocators are equal. If this throws, clear() has to follow.
    bool refill(const bucket_core& o) {
        if (count_ != 1 || o.count_ != 1) return false; // With one bucket all keys are in it.
        if constexpr (all_plain) {
            *static_cast<key_bucket<bits>*>(buckets_) = *o.buckets_;
            if constexpr (is_map) { // Often half of the values are all. The compiler knows both lengths, so there is no call.
                if (o.buckets_->count <= 8) std::memcpy(static_cast<void*>(buckets_->mapped.at), o.buckets_->mapped.at, sizeof(Mapped) * 8);
                else std::memcpy(static_cast<void*>(buckets_->mapped.at), o.buckets_->mapped.at, sizeof(Mapped) * room);
            }
            inside_ = o.inside_;
        } else {
            if constexpr (!std::is_trivially_destructible_v<Mapped>) for (int p = 0; p < buckets_->count; ++p) buckets_->mapped.destroy(p);
            buckets_->count = buckets_->spilled = 0;
            inside_ = 0;
            copy_elements(o);
        }
        copy_counts(o);
        return true;
    }
    // This container is empty, and the allocators are equal.
    void steal(bucket_core& o) noexcept {
        drop_buckets();
        rest_ = std::move(o.rest_);
        if (o.count_) {
            buckets_ = std::exchange(o.buckets_, nullptr);
            places_ = std::exchange(o.places_, mapper());
            count_ = std::exchange(o.count_, 0u);
            inside_ = std::exchange(o.inside_, 0);
            lead_ = o.lead_;
        }
        limit_ = std::exchange(o.limit_, 0);
        failures_ = std::exchange(o.failures_, std::uint8_t{0});
        fitted_ = std::exchange(o.fitted_, false);
    }
    void set_allocator(const Allocator& alloc) { // This container is empty.
        drop_buckets();
        std::destroy_at(&rest_);
        std::construct_at(&rest_, alloc);
        alloc_ = alloc;
    }

    // For the tests. Returns false if an invariant is broken.
    bool valid() const {
        std::size_t inside = 0, outside = 0;
        auto c = rest_.start();
        bool any = false;
        bits last = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            const bucket& b = buckets_[i];
            if (b.count > room || (count_ > 1 && more().occupied.test(i) != (b.count != 0)) || (b.spilled && !b.count)) return false;
            for (int p = 0; p < b.count; ++p) {
                if (places_.place(b.keys[p]) != i || (any && b.keys[p] <= last)) return false;
                last = b.keys[p];
                any = true;
            }
            inside += b.count;
            for (; c.leaf != bminus::nowhere && places_.place(rest_.key({c.leaf, c.pos})) == i; rest_.step(c), ++outside) {
                const bits k = rest_.key({c.leaf, c.pos});
                if (!b.spilled || k <= last) return false;
                last = k;
            }
        }
        if (!count_) return inside_ == 0 && limit_ <= 0 && !buckets_;
        return c.leaf == bminus::nowhere && inside == inside_ && outside == rest_.size() && inside_ <= static_cast<std::size_t>(limit_);
    }

private:
    void copy_buckets(const bucket_core& o) {
        if constexpr (all_plain) {
            if (o.count_ == 1) { // Lengths that the compiler knows need no loops or calls.
                get_one();
                std::memcpy(static_cast<void*>(buckets_), o.buckets_, sizeof(bucket));
            } else {
                get_block(o.count_);
                std::memcpy(static_cast<void*>(buckets_), o.buckets_, o.count_ * sizeof(bucket));
                more().occupied.set_as(o.more().occupied);
            }
            count_ = o.count_;
            inside_ = o.inside_;
        } else {
            make_buckets(o.count_);
            copy_elements(o);
        }
        if (count_ == 1) return;
        places_.copy(alloc_, o.places_);
        extra &to = more(), &from = o.more();
        to.spills = from.spills;
        to.patience = from.patience;
        to.above = from.above;
        to.below = from.below;
    }
    // Into buckets that are empty.
    void copy_elements(const bucket_core& o) {
        for (std::size_t i = o.next_used(0); i != bit_tree::none; i = o.next_used(i + 1)) {
            const bucket& from = o.buckets_[i];
            bucket& to = buckets_[i];
            for (int p = 0; p < from.count; ++p) {
                to.mapped.make(p, from.mapped[p]);
                to.keys[p] = from.keys[p];
                ++inside_;
                if (!to.count++) mark(i); // So that an exception leaves something to destroy.
            }
            to.spilled = from.spilled;
        }
    }
    void copy_counts(const bucket_core& o) noexcept {
        limit_ = o.limit_;
        failures_ = o.failures_;
        fitted_ = o.fitted_;
    }
    // The first bucket from i on, and the last before i, that has keys. i may be count_.
    std::size_t next_used(std::size_t i) const noexcept {
        if (count_ > 1) [[likely]] return more().occupied.next(i);
        return i < count_ && buckets_->count ? 0 : bit_tree::none;
    }
    std::size_t last_used(std::size_t i) const noexcept {
        if (count_ > 1) [[likely]] return more().occupied.previous(i);
        return i && count_ && buckets_->count ? 0 : bit_tree::none;
    }
    // Not inlined, because most buckets that get a key have some, and add() should stay short.
    [[gnu::noinline]] void mark(std::size_t i) noexcept { if (count_ > 1) more().occupied.set(i); }
    template<class F, class V>
    static bool call(F& f, bits k, V value) {
        const auto go = [&]() -> decltype(auto) {
            if constexpr (is_map) return f(k, const_cast<Mapped&>(value()));
            else return f(k);
        };
        if constexpr (std::is_same_v<decltype(go()), bool>) return go();
        else { go(); return true; }
    }
    template<class F, class Cursor>
    bool call_rest(F& f, bits k, const Cursor& c) const {
        return call(f, k, [&]() -> decltype(auto) {
            if constexpr (is_map) return *rest_.value({c.leaf, c.pos});
            else return bminus::none{};
        });
    }
    static spot anywhere(typename rest::place p) { return p ? spot{0, p.pos, p.leaf} : spot{}; }
    // A place in rest_, if it belongs to bucket i.
    spot in_rest(std::size_t i, typename rest::place p) const {
        if (!p || places_.place(rest_.key(p)) != i) return {};
        return {i, p.pos, p.leaf};
    }
    spot first_from(std::size_t i) const {
#if !defined(__clang__) // Whoever wants the place reads that bucket next. Clang makes slower loops over maps from it.
        if (i < count_ && buckets_[i].count) [[likely]] return {i, 0};
#endif
        i = next_used(i);
        return i == bit_tree::none ? spot{} : spot{i, 0};
    }
    spot last_before(std::size_t i) const {
        i = last_used(i);
        if (i == bit_tree::none) return {};
        const bucket& b = buckets_[i];
        if (b.spilled) {
            // The last key of rest_ that belongs here is followed by one that does not.
            auto p = rest_.last();
            const std::size_t after = next_used(i + 1);
            if (after != bit_tree::none) p = rest_.before(buckets_[after].keys[0]);
            if (const spot s = in_rest(i, p); !s.at_end()) return s;
        }
        return {i, b.count - 1};
    }

    void put(std::size_t i, int r, bits k, Mapped&& m) noexcept {
        bucket& b = buckets_[i];
        const int n = b.count;
        b.mapped.move_up(r, n, 1);
        b.mapped.make(r, std::move(m));
        b.insert(r, k);
        ++inside_;
        if (n == 0) mark(i);
    }
    void drop(std::size_t i, int r) noexcept {
        bucket& b = buckets_[i];
        b.mapped.destroy(r);
        b.mapped.move_down(r + 1, b.count, 1);
        b.erase(r);
        --inside_;
    }
    Mapped value_out(const typename rest::place& p) {
        if constexpr (is_map) return std::move(*rest_.value(p));
        else return {};
    }

    template<class... Args>
    [[gnu::noinline]] std::pair<spot, bool> add_slowly(bits k, Args&&... args) {
        if (!count_) {
            if (limit_ < 0) {
                const auto [p, added] = rest_.insert(k, std::forward<Args>(args)...);
                limit_ += added;
                return {anywhere(p), added};
            }
            if (rest_.empty()) { // The first key. Many containers never get past one bucket, so be quick.
                Mapped m(std::forward<Args>(args)...);
                make_one();
                limit_ = room;
                put(0, 0, k, std::move(m));
                return {spot{0, 0}, true};
            }
        }
        const bool full = count_ && static_cast<std::ptrdiff_t>(inside_) >= limit_;
        if (!count_ || full || (count_ > 1 && more().spills >= more().patience) || moving()) {
            if (const spot s = find(k); !s.at_end()) return {s, false};
            Mapped m(std::forward<Args>(args)...); // First, because args may refer to a value in here.
            rebuild(size() + 1, !full);
            return add_here(k, std::move(m));
        }
        return add_here(k, std::forward<Args>(args)...);
    }
    template<class... Args>
    std::pair<spot, bool> add_here(bits k, Args&&... args) {
        if (!count_) {
            const auto [p, added] = rest_.insert(k, std::forward<Args>(args)...);
            return {anywhere(p), added};
        }
        const std::size_t i = places_.place(k);
        bucket& b = buckets_[i];
        const int r = b.template rank<false>(k);
        if (r < b.count && b.keys[r] == k) return {spot{i, r}, false};
        if (r == b.count && (b.spilled || r == room)) {
            const auto [p, added] = rest_.insert(k, std::forward<Args>(args)...);
            b.spilled = 1;
            count_spill(i, added);
            return {spot{i, p.pos, p.leaf}, added};
        }
        Mapped m(std::forward<Args>(args)...);
        if (b.count == room) { // The largest key makes way.
            const int end = room - 1;
            if constexpr (is_map) rest_.insert_moved(b.keys[end], b.mapped[end]);
            else rest_.insert(b.keys[end]);
            b.spilled = 1;
            count_spill(i, true);
            drop(i, end);
        }
        put(i, r, k, std::move(m));
        return {spot{i, r}, true};
    }
    void count_spill(std::size_t i, bool added) noexcept {
        extra& e = more();
        e.spills += added;
        e.above += added && i + 1 == count_;
        e.below += added && i == 0;
    }
    // Whether new keys keep coming past one end of the buckets, as with keys that ascend.
    // Then it pays to make new ones early, with room for more on that side.
    bool moving() const noexcept {
        if (count_ <= 1 || failures_) return false;
        const std::size_t most = std::max(more().above, more().below);
        return most >= 16 + size() / 16 && most > more().spills - more().spills / 4;
    }
    // Bucket i lost k, its last key. What it has in rest_ comes after k.
    [[gnu::noinline]] void refill(std::size_t i, bits k) {
        bucket& b = buckets_[i];
        if (b.spilled) {
            auto p = rest_.template bound<true>(k);
            while (b.count < room / 2 && p && places_.place(rest_.key(p)) == i) {
                k = rest_.key(p);
                const int r = b.count;
                b.mapped.make(r, value_out(p));
                b.insert(r, k);
                ++inside_;
                rest_.erase(k);
                p = rest_.template bound<true>(k);
            }
            if (b.count < room / 2) b.spilled = 0;
        }
        if (!b.count && count_ > 1) more().occupied.reset(i);
    }

    static std::size_t bytes_for(std::size_t count) noexcept {
        return count == 1 ? sizeof(bucket) : sizeof(extra) + count * sizeof(bucket) + bit_tree::bytes_for(count);
    }
    void drop_buckets() noexcept {
        if (count_) {
            using unit = typename block::unit;
            block b;
            b.start = reinterpret_cast<unit*>(count_ == 1 ? static_cast<void*>(buckets_) : &more()) - lead_;
            b.units = block::units_for(bytes_for(count_));
            b.deallocate(alloc_);
            places_.release(alloc_);
            buckets_ = nullptr;
            places_ = mapper();
            count_ = 0;
        }
        inside_ = 0; // Also without buckets, so that GCC sees that add() won't use any.
        limit_ = 0;
        failures_ = 0;
        fitted_ = false;
    }
    // count empty buckets, in a container that has none.
    [[gnu::always_inline]] void make_buckets(std::size_t count) {
        if (count == 1) return make_one();
        get_block(count);
        for (std::size_t i = 0; i < count; ++i) {
            ::new (static_cast<void*>(buckets_ + i)) bucket;
            buckets_[i].count = buckets_[i].spilled = 0;
        }
        count_ = static_cast<std::uint32_t>(count);
    }
    [[gnu::always_inline]] void make_one() {
        get_one();
        ::new (static_cast<void*>(buckets_)) bucket;
        buckets_->count = buckets_->spilled = 0;
        count_ = 1;
    }
    // The same without making the buckets, and without count_.
    [[gnu::always_inline]] std::byte* get(std::size_t bytes) {
        const block b = block::allocate(alloc_, bytes);
        std::byte* const at = b.aligned();
        lead_ = static_cast<std::uint8_t>(reinterpret_cast<typename block::unit*>(at) - b.start);
        return at;
    }
    [[gnu::always_inline]] void get_one() { buckets_ = reinterpret_cast<bucket*>(get(sizeof(bucket))); }
    [[gnu::always_inline]] void get_block(std::size_t count) {
        if (count > std::numeric_limits<std::uint32_t>::max()) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        std::byte* const at = get(bytes_for(count));
        extra* const e = ::new (static_cast<void*>(at)) extra;
        buckets_ = reinterpret_cast<bucket*>(e + 1);
        e->occupied.use(reinterpret_cast<std::byte*>(buckets_ + count), count);
    }

    // Room for n keys, at 4.5 keys in a bucket. With refit, the given distribution is
    // dropped for one that fits the present keys.
    [[gnu::noinline]] void rebuild(std::size_t n, bool refit) {
        const std::size_t before = size();
        if (refit) fitted_ = true;
        std::size_t count = n <= room ? 1 : (n * 2 + 8) / 9;
        if (!fitted_ && n > room) count = std::max(count, places::expected / 6);
        const int side = !refit || !moving() ? 0 : more().above > more().below ? 1 : -1;
        if (refit) {
            const std::size_t over = overflow(count, side);
            failures_ = static_cast<std::uint8_t>(over > before / 4 ? std::min(failures_ + 1, 20) : 0);
            if (over > before / 4) count = 0; // Not worth reading a bucket first.
        }
        if (count || count_) rebuild_as(count, side);
        const std::size_t patience = std::max<std::size_t>(32, size() / 2) << std::min(2 * failures_, 20);
        if (count_ > 1) {
            more().patience = patience;
            more().spills = more().above = more().below = 0;
        } else if (!count_) limit_ = -static_cast<std::ptrdiff_t>(patience);
    }
    // How many of the present keys would not fit in count buckets.
    std::size_t overflow(std::size_t count, int side) const {
        if (count <= 1) return 0;
        bits knots[mapper::samples];
        sample(knots, side);
        mapper to;
        to.fit(alloc_, knots, mapper::samples, count);
        std::size_t over = 0, in = 0, last = ~std::size_t{0};
        walk(first(), nullptr, [&](bits k, auto&...) {
            const std::size_t i = to.place(k);
            in = i == last ? in + 1 : 1;
            last = i;
            over += in > room;
        });
        to.release(alloc_);
        return over;
    }
    void rebuild_as(std::size_t count, int side) {
        bucket_core next(alloc_);
        bits knots[mapper::samples];
        if (count) next.make_buckets(count);
        if (count > 1) {
            if (places::known && !fitted_) places::knots(knots);
            else sample(knots, side);
            next.places_.fit(alloc_, knots, mapper::samples, count);
        }
        typename rest::cursor end;
        bool known = false;
        std::size_t i = ~std::size_t{0};
        VIBES_TRY { walk(first(), nullptr, [&](bits k, auto&... value) {
            if (count) {
                const std::size_t to = next.places_.place(k);
                bucket& b = next.buckets_[to];
                if constexpr (all_plain) i = to; // The bits follow at the end.
                else if (to != i) next.mark(i = to);
                if (b.count < room) {
                    b.keys[b.count] = k;
                    if constexpr (is_map) b.mapped.make(b.count, std::move(value...));
                    ++b.count;
                    ++next.inside_;
                    return;
                }
                b.spilled = 1;
            }
            if constexpr (is_map) next.rest_.append(end, known, k, std::move(value...));
            else next.rest_.append(end, known, k, Mapped());
        }); } VIBES_CATCH(...) {
            give_back(*this, next);
            VIBES_THROW_AGAIN;
        }
        if constexpr (all_plain) if (count > 1) next.more().occupied.set_each([&](std::size_t b) { return next.buckets_[b].count != 0; });
        if (count) next.limit_ = static_cast<std::ptrdiff_t>(count == 1 ? std::size_t{room} : count * 17 / 2);
        next.failures_ = failures_;
        next.fitted_ = fitted_;
        clear();
        steal(next);
    }
    // Keys at equal steps through the order, from the first to the last. With side 1 or -1
    // the last or first 3 in 7 of the steps lie beyond the keys, where a straight line
    // through the nearer half of them leads.
    void sample(bits* to, int side) const {
        constexpr std::size_t parts = mapper::samples - 1;
        const std::size_t n = size();
        if (n == 0) { std::fill(to, to + parts + 1, bits{0}); return; }
        const double each = (side ? 1.75 : 1.0) * static_cast<double>(n - 1) / static_cast<double>(parts);
        const double from = side < 0 ? -0.75 * static_cast<double>(n - 1) : 0;
        const bits first_key = key(first()), last_key = key(last());
        bits middle = side > 0 ? first_key : last_key;
        std::size_t rank[parts + 1];
        for (std::size_t i = 0; i <= parts; ++i) {
            const double r = from + each * static_cast<double>(i) + 1e-6;
            rank[i] = r < 0 || r >= static_cast<double>(n) ? n : static_cast<std::size_t>(r); // n is beyond.
        }
        if constexpr (parts > 1) {
            std::size_t at = 0, i = 0;
            while (i <= parts && rank[i] == n) ++i;
            walk(first(), nullptr, [&](bits k, auto&...) {
                if (at == n / 2 && side) middle = k;
                for (; i <= parts && at == rank[i]; ++i) to[i] = k;
                ++at;
            });
        } else {
            to[0] = first_key;
            to[1] = last_key;
        }
        if (!side) return;
        const double share = parts > 1 ? 0.5 : 1; // Of the keys, between middle and the end.
        for (std::size_t i = 0; i <= parts; ++i) if (rank[i] == n) {
            const double q = (from + each * static_cast<double>(i)) / static_cast<double>(std::max<std::size_t>(1, n - 1));
            to[i] = side > 0 ? beyond(middle, last_key, (q - 1) / share) : beyond(middle, first_key, -q / share);
        }
    }
    // to + (to - from) * times, or the last value there is.
    static bits beyond(bits from, bits to, double times) noexcept {
        const bool up = to >= from;
        if constexpr (std::is_floating_point_v<Key>) {
            using limits = std::numeric_limits<Key>;
            const double a = static_cast<double>(code::from(from)), b = static_cast<double>(code::from(to));
            const double x = std::clamp(b + (b - a) * times, static_cast<double>(limits::lowest()), static_cast<double>(limits::max()));
            const bits r = x == x ? code::to(static_cast<Key>(x)) : to;
            return up ? std::max(r, to) : std::min(r, to);
        } else {
            const double more = static_cast<double>(up ? to - from : from - to) * times;
            const bits room_left = up ? static_cast<bits>(~to) : to;
            const bits step = more >= static_cast<double>(room_left) ? room_left : static_cast<bits>(more);
            return up ? static_cast<bits>(to + step) : static_cast<bits>(to - step);
        }
    }
};

} // namespace vibes::detail
