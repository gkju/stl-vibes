#pragma once

#include <vibes/distset.hpp>

#include <vector>

// Other ways to approximate the distribution of the keys, to compare dist::pieces with.
//
// Ways to bend any shape of keys into a uniform one: a function that never decreases and is
// close to the share of keys before k, the empirical distribution function. The uniform
// layout then works on its result. All are fitted to knots, which are keys at equal steps
// through the order, and all map to positions in units of 2^-32 bucket.
//
// quantile_places in the library is the simplest of them, with 32 straight lines.
namespace vibes::dist {

// Parts straight lines over equally many keys each, found by one or two SIMD searches.
template<int Parts> struct cuts {};
// Straight lines that are off by at most Error of the average bucket, each as long as
// possible, as in the PGM-index (Ferragina and Vinciguerra, VLDB 2020). Up to 1,024.
template<int Error = 4> struct lines {};
// Cells equally wide pieces with a line in each. No search, only a multiplication to find
// the piece, as in the two-stage models of Kraska et al., SIGMOD 2018.
template<int Cells> struct cells {};
// The same, with cells for about Share buckets each and more where the keys need them.
template<int Share = 32, int Least = 16, int Most = 4096> struct curve {};
// The same after a logarithm, which spreads out keys that are much denser near one end.
template<int Cells> struct log_cells {};
// Cells whose line fits badly are cut into cells again, as the nodes of ALEX are
// (Ding et al., SIGMOD 2020).
template<int Cells = 256> struct nodes {};

} // namespace vibes::dist

namespace vibes::detail {

inline constexpr std::uint64_t bucket_unit = std::uint64_t{1} << 32;

// A block of tables that is copied as bytes.
template<class T>
class table_block {
    T* t_ = nullptr;
    bminus::raw_block<64> block_;

public:
    T* get() const noexcept { return t_; }
    void release(const auto& alloc) noexcept {
        block_.deallocate(alloc);
        t_ = nullptr;
    }
    T& make(const auto& alloc) {
        if (!t_) {
            block_ = bminus::raw_block<64>::allocate(alloc, sizeof(T));
            t_ = ::new (static_cast<void*>(block_.aligned())) T;
        }
        return *t_;
    }
    void copy(const auto& alloc, const table_block& o) {
        if (o.t_) std::memcpy(static_cast<void*>(&make(alloc)), static_cast<const void*>(o.t_), sizeof(T));
    }
};

// The function that the knots describe: position of k among n - 1 equal steps, in units
// that make the last knot `top`. For fitting only.
template<class Bits>
class knot_curve {
    const Bits* knots_;
    std::size_t steps_;
    std::uint64_t top_;

public:
    knot_curve(const Bits* knots, std::size_t count, std::uint64_t top) : knots_(knots), steps_(count - 1), top_(top) {}
    std::uint64_t at_knot(std::size_t i) const { return static_cast<std::uint64_t>(static_cast<double>(top_) * static_cast<double>(i) / static_cast<double>(steps_)); }
    // The knot that starts the step of k. Repeated knots count as the last one.
    std::size_t step(std::uint64_t k) const {
        const std::size_t i = static_cast<std::size_t>(std::upper_bound(knots_, knots_ + steps_ + 1, k, [](std::uint64_t a, Bits b) { return a < b; }) - knots_);
        return i == 0 ? 0 : std::min(i - 1, steps_ - 1);
    }
    std::uint64_t operator()(std::uint64_t k) const { return within(step(k), k); }
    std::uint64_t within(std::size_t i, std::uint64_t k) const {
        const std::uint64_t a = knots_[i], b = knots_[i + 1];
        if (k <= a) return at_knot(i);
        if (k >= b) return at_knot(i + 1);
        const double part = static_cast<double>(k - a) / static_cast<double>(b - a);
        return at_knot(i) + static_cast<std::uint64_t>(part * static_cast<double>(at_knot(i + 1) - at_knot(i)));
    }
};

// Straight lines, and a search tree of one or two nodes over where they start.
template<class Bits>
struct line_table {
    using node = bminus::guides<Bits, true, bminus::direction::up>;
    struct part { std::uint64_t start; line along; };
    static constexpr int most = 1024;
    int groups;
    node top;
    node low[32];
    part parts[most];

    // Starts ascend strictly, the first counts as 0. value[i] is the position there, and value[count] at `end`.
    void build(const Bits* start, const std::uint64_t* value, int count, std::uint64_t end) {
        groups = (count + 31) / 32;
        top.clear();
        top.count = static_cast<decltype(top.count)>(groups - 1);
        for (int g = 1; g < groups; ++g) top.make(g - 1, start[g * 32]);
        for (int g = 0; g < groups; ++g) {
            low[g].clear();
            const int here = std::min(32, count - g * 32);
            low[g].count = static_cast<decltype(low[g].count)>(here - 1);
            for (int i = 1; i < here; ++i) low[g].make(i - 1, start[g * 32 + i]);
        }
        for (int i = 0; i < count; ++i) {
            const std::uint64_t lo = start[i], hi = i + 1 == count ? std::max<std::uint64_t>(end, lo) : std::max<std::uint64_t>(lo + 1, start[i + 1]) - 1;
            parts[i] = {value[i], line::over(lo, hi, std::max<std::uint64_t>(1, value[i + 1] - value[i]))};
        }
    }
    template<bool Two>
    std::uint64_t operator()(Bits b, std::bool_constant<Two>) const noexcept {
        int g = 0;
        if constexpr (Two) g = bminus::rank_number<true>(top, b);
        const part& p = parts[g * 32 + bminus::rank_number<true>(low[g], b)];
        return p.start + p.along(b);
    }
};

template<class Bits, int Parts>
class cut_places {
    static_assert(Parts == 32 || Parts == 1024);
    table_block<line_table<Bits>> t_;

public:
    using key_type = Bits;
    static constexpr std::size_t samples = Parts + 1;
    void release(const auto& alloc) noexcept { t_.release(alloc); }
    void copy(const auto& alloc, const cut_places& o) { t_.copy(alloc, o.t_); }
    void fit(const auto& alloc, const Bits* knots, std::size_t count, std::size_t buckets) {
        const knot_curve<Bits> curve(knots, count, static_cast<std::uint64_t>(buckets) * bucket_unit);
        Bits start[Parts];
        std::uint64_t value[Parts + 1];
        int n = 0;
        for (std::size_t i = 0; i + 1 < count; ++i) {
            if (n && knots[i] == start[n - 1]) { value[n - 1] = curve.at_knot(i); continue; }
            start[n] = knots[i];
            value[n++] = curve.at_knot(i);
        }
        value[n] = static_cast<std::uint64_t>(buckets) * bucket_unit;
        t_.make(alloc).build(start, value, n, knots[count - 1]);
    }
    std::size_t place(Bits b) const noexcept {
        if (!t_.get()) return 0;
        return static_cast<std::size_t>((*t_.get())(b, std::bool_constant<(Parts > 32)>()) >> 32);
    }
};

template<class Bits, int Error>
class line_places {
    table_block<line_table<Bits>> t_;

public:
    using key_type = Bits;
    static constexpr std::size_t samples = 4097;
    void release(const auto& alloc) noexcept { t_.release(alloc); }
    void copy(const auto& alloc, const line_places& o) { t_.copy(alloc, o.t_); }
    // Each line starts at a knot and takes in further knots as long as one slope passes
    // all of them closely enough. If that needs too many lines, the error doubles.
    void fit(const auto& alloc, const Bits* knots, std::size_t count, std::size_t buckets) {
        const std::uint64_t end = static_cast<std::uint64_t>(buckets) * bucket_unit;
        const knot_curve<Bits> curve(knots, count, end);
        constexpr int most = line_table<Bits>::most;
        Bits start[most + 1];
        std::uint64_t value[most + 1];
        int n = 0;
        for (double error = static_cast<double>(Error) / 4 * static_cast<double>(bucket_unit);; error *= 2) {
            n = 0;
            std::size_t i = 0;
            while (i + 1 < count && n < most) {
                while (i + 2 < count && knots[i + 1] == knots[i]) ++i;
                const double x0 = static_cast<double>(knots[i]), y0 = static_cast<double>(curve.at_knot(i));
                double least = 0, greatest = std::numeric_limits<double>::infinity();
                std::size_t j = i + 1;
                for (; j < count; ++j) {
                    const double x = static_cast<double>(knots[j]) - x0, y = static_cast<double>(curve.at_knot(j)) - y0;
                    if (x <= 0) continue;
                    // The line has to pass exactly through its last knot, so that the next one joins it.
                    if (y / x < least || y / x > greatest) break;
                    least = std::max(least, (y - error) / x);
                    greatest = std::min(greatest, (y + error) / x);
                }
                start[n] = knots[i];
                value[n++] = curve.at_knot(i);
                i = std::max(i + 1, j - 1);
            }
            if (i + 1 >= count) break;
        }
        value[n] = end;
        t_.make(alloc).build(start, value, n, knots[count - 1]);
    }
    std::size_t place(Bits b) const noexcept {
        const auto* t = t_.get();
        if (!t) return 0;
        return static_cast<std::size_t>((t->groups > 1 ? (*t)(b, std::true_type()) : (*t)(b, std::false_type())) >> 32);
    }
};

// Whole numbers in the order of the logarithm: the exponent, then the bits after the first one.
inline std::uint64_t log_order(std::uint64_t k) noexcept {
    const int e = 63 - std::countl_zero(k | 1);
    return static_cast<std::uint64_t>(e) << 52 | ((k << (63 - e)) << 1) >> 12;
}
// The least number whose log_order is at least l.
inline std::uint64_t from_log(std::uint64_t l) noexcept {
    const int e = static_cast<int>(l >> 52);
    if (e > 63) return ~std::uint64_t{0};
    const std::uint64_t m = (l & ((std::uint64_t{1} << 52) - 1)) | std::uint64_t{1} << 52;
    return e >= 52 ? m << (e - 52) : (m + ((std::uint64_t{1} << (52 - e)) - 1)) >> (52 - e);
}

template<class Bits, int Cells, bool Log>
class cell_places {
    struct tables {
        std::uint64_t lo, span, scale; // Position in cells is (k - lo) * scale / 2^64.
        std::uint32_t shift;
        std::uint64_t at[Cells + 1];
    };
    table_block<tables> t_;

    static std::uint64_t order(std::uint64_t k) noexcept {
        if constexpr (Log) return log_order(k); else return k;
    }

public:
    using key_type = Bits;
    static constexpr std::size_t samples = 1025;
    void release(const auto& alloc) noexcept { t_.release(alloc); }
    void copy(const auto& alloc, const cell_places& o) { t_.copy(alloc, o.t_); }
    void fit(const auto& alloc, const Bits* knots, std::size_t count, std::size_t buckets) {
        tables& t = t_.make(alloc);
        const std::uint64_t first = knots[0], last = knots[count - 1];
        const line l = line::over(order(0), order(last - first), Cells); // From first on, so that a logarithm has its fine end there.
        t.lo = first;
        t.span = last - first;
        t.scale = l.scale;
        t.shift = l.shift;
        const knot_curve<Bits> curve(knots, count, static_cast<std::uint64_t>(buckets) * bucket_unit);
        const double wide = static_cast<double>(order(t.span) - order(0)) + 1;
        std::uint64_t before = 0;
        for (int i = 0; i <= Cells; ++i) {
            const double x = wide * i / Cells;
            std::uint64_t k = x >= static_cast<double>(order(t.span) - order(0)) ? t.span : static_cast<std::uint64_t>(x);
            if constexpr (Log) k = std::min(t.span, from_log(k));
            before = t.at[i] = i == 0 ? 0 : std::max(before, curve(first + k));
        }
        t.at[Cells] = static_cast<std::uint64_t>(buckets) * bucket_unit;
    }
    std::size_t place(Bits b) const noexcept {
        const tables* t = t_.get();
        if (!t) return 0;
        const std::uint64_t k = std::uint64_t{b} > t->lo ? b - t->lo : 0;
        const std::uint64_t x = order(std::min(k, t->span)) << t->shift;
        __extension__ using wide = unsigned __int128;
        const wide p = static_cast<wide>(x) * t->scale;
        const std::size_t c = static_cast<std::size_t>(p >> 64);
        return static_cast<std::size_t>((t->at[c] + multiply_high(t->at[c + 1] - t->at[c], static_cast<std::uint64_t>(p))) >> 32);
    }
};

// Starts with a cell for about Share buckets and takes four times as many as long as the
// keys do not fit, up to one for each bucket. If one straight line fits, that is used alone.
template<class Bits, int Share, int Least, int Most>
class curve_places {
    struct tables {
        std::uint64_t lo, span, scale;
        std::uint32_t shift, cells; // One cell stands for a straight line, and scale then leads to buckets.
        std::uint64_t at[Most + 1]; // Only the first cells + 1 are used.
        static std::size_t bytes(std::uint32_t cells) { return offsetof(tables, at) + (std::size_t{cells} + 1) * 8; }
        std::uint64_t scaled(std::uint64_t b) const noexcept { return std::min(b > lo ? b - lo : 0, span) << shift; }
        std::uint64_t position(std::uint64_t b) const noexcept {
            __extension__ using wide = unsigned __int128;
            const wide p = static_cast<wide>(scaled(b)) * scale;
            const std::size_t c = static_cast<std::size_t>(p >> 64);
            return at[c] + multiply_high(at[c + 1] - at[c], static_cast<std::uint64_t>(p));
        }
    };
    tables* t_ = nullptr;
    bminus::raw_block<64> block_;

    void make(const auto& alloc, std::uint32_t cells) {
        block_ = bminus::raw_block<64>::allocate(alloc, tables::bytes(cells));
        t_ = static_cast<tables*>(static_cast<void*>(block_.aligned()));
    }
    void draw(const Bits* knots, std::size_t count, std::uint32_t cells, std::uint64_t end) {
        tables& t = *t_;
        const line l = line::over(knots[0], knots[count - 1], cells);
        t.lo = l.lo;
        t.span = l.span;
        t.scale = l.scale;
        t.shift = l.shift;
        t.cells = cells;
        const double wide = (static_cast<double>(l.span) + 1) / cells, step = static_cast<double>(end) / static_cast<double>(count - 1);
        t.at[0] = 0;
        std::size_t i = 0; // The step that holds k.
        double a = 0, b = static_cast<double>(knots[1] - l.lo), slope = b > 0 ? step / b : 0;
        for (std::uint32_t c = 1; c < cells; ++c) {
            const double k = wide * c;
            if (b <= k && i + 2 < count) {
                do { ++i; b = static_cast<double>(knots[i + 1] - l.lo); } while (b <= k && i + 2 < count);
                a = static_cast<double>(knots[i] - l.lo);
                slope = b > a ? step / (b - a) : 0;
            }
            const double y = step * static_cast<double>(i) + std::clamp((k - a) * slope, 0.0, step);
            t.at[c] = std::clamp(static_cast<std::uint64_t>(y), t.at[c - 1], end);
        }
        t.at[cells] = end;
    }
    // The steps between knots all have as many keys. How many of them get less than Part of their share of the buckets?
    std::size_t squeezed(const Bits* knots, std::size_t count, double end, double part) const {
        const double least = end / static_cast<double>(count - 1) * part;
        std::size_t n = 0;
        std::uint64_t before = t_->position(knots[0]);
        for (std::size_t i = 1; i < count; ++i) {
            const std::uint64_t now = t_->position(knots[i]);
            n += static_cast<double>(now - before) < least;
            before = now;
        }
        return n;
    }

public:
    using key_type = Bits;
    static constexpr std::size_t samples = 4 * 1024 + 1;
    static std::uint32_t cells_for(std::size_t buckets) noexcept { return static_cast<std::uint32_t>(std::clamp<std::size_t>(std::bit_ceil(buckets / Share + 1), Least, 1024)); }
    static std::size_t samples_for(std::size_t keys) noexcept { return std::clamp<std::size_t>(cells_for(keys * 2 / 9) * std::size_t{4}, 32, std::max<std::size_t>(32, keys)) + 1; }
    void release(const auto& alloc) noexcept {
        block_.deallocate(alloc);
        t_ = nullptr;
    }
    void copy(const auto& alloc, const curve_places& o) {
        if (!o.t_) return;
        make(alloc, o.t_->cells);
        std::memcpy(static_cast<void*>(t_), static_cast<const void*>(o.t_), tables::bytes(o.t_->cells));
    }
    void fit(const auto& alloc, const Bits* knots, std::size_t count, std::size_t buckets) {
        const std::uint64_t end = static_cast<std::uint64_t>(buckets) * bucket_unit;
        make(alloc, 1);
        draw(knots, count, 1, end);
        if (squeezed(knots, count, static_cast<double>(end), 0.6) == 0) {
            t_->scale = line::over(knots[0], knots[count - 1], buckets).scale;
            return;
        }
        for (std::size_t cells = cells_for(buckets);; cells *= 4) {
            block_.deallocate(alloc);
            make(alloc, static_cast<std::uint32_t>(cells));
            draw(knots, count, static_cast<std::uint32_t>(cells), end);
            if (cells * 4 > std::min<std::size_t>(Most, std::bit_ceil(buckets)) || squeezed(knots, count, static_cast<double>(end), 0.4) * 64 <= count) break;
        }
    }
    std::size_t place(Bits b) const noexcept {
        const tables* t = t_;
        if (!t) return 0;
        if (t->cells == 1) return static_cast<std::size_t>(multiply_high(t->scaled(b), t->scale));
        return static_cast<std::size_t>(t->position(b) >> 32);
    }
};

template<class Bits, int Cells>
class node_places {
    static constexpr int most = 64, fan = 64; // Nodes below the first, and their cells.
    struct cell { std::uint64_t at; std::uint64_t width_or_node; }; // The top bit tells which.
    static constexpr std::uint64_t is_node = std::uint64_t{1} << 63;
    struct inner { cell cells[fan]; };
    struct tables {
        std::uint64_t lo, span, scale;
        std::uint32_t shift;
        int used;
        cell cells[Cells];
        inner below[most];
    };
    table_block<tables> t_;

    // Whether the curve strays from a straight line over [a, b) by more than two buckets.
    static bool bent(const Bits* knots, const knot_curve<Bits>& curve, std::uint64_t a, std::uint64_t b) {
        const std::uint64_t from = curve(a), to = curve(b);
        const double slope = static_cast<double>(to - from) / static_cast<double>(b - a);
        for (std::size_t i = curve.step(a) + 1, e = curve.step(b); i <= e; ++i) {
            const double y = static_cast<double>(from) + slope * static_cast<double>(knots[i] - a);
            if (std::abs(y - static_cast<double>(curve.at_knot(i))) > 2 * static_cast<double>(bucket_unit)) return true;
        }
        return false;
    }
    void fill(tables& t, cell* to, int count, double a, double b, const Bits* knots, const knot_curve<Bits>& curve, std::uint64_t end, bool deeper) {
        const double step = (b - a) / count;
        const auto key = [&](double x) { return x >= static_cast<double>(t.span) ? t.lo + t.span : t.lo + static_cast<std::uint64_t>(x); };
        for (int i = 0; i < count; ++i) {
            const double x = a + step * i, y = a + step * (i + 1);
            const std::uint64_t from = key(x), until = key(y);
            const std::uint64_t p = x <= 0 ? 0 : curve(from), q = y > static_cast<double>(t.span) ? end : curve(until);
            to[i] = {p, q > p ? q - p : 0};
            if (deeper && t.used < most && until > from + fan && bent(knots, curve, from, until)) {
                const int node = t.used++;
                to[i].width_or_node = is_node | static_cast<std::uint64_t>(node);
                fill(t, t.below[node].cells, fan, x, y, knots, curve, end, true);
            }
        }
    }

public:
    using key_type = Bits;
    static constexpr std::size_t samples = 1025;
    void release(const auto& alloc) noexcept { t_.release(alloc); }
    void copy(const auto& alloc, const node_places& o) { t_.copy(alloc, o.t_); }
    void fit(const auto& alloc, const Bits* knots, std::size_t count, std::size_t buckets) {
        tables& t = t_.make(alloc);
        const line l = line::over(knots[0], knots[count - 1], Cells);
        t.lo = l.lo;
        t.span = l.span;
        t.scale = l.scale;
        t.shift = l.shift;
        t.used = 0;
        const std::uint64_t end = static_cast<std::uint64_t>(buckets) * bucket_unit;
        fill(t, t.cells, Cells, 0, static_cast<double>(t.span) + 1, knots, knot_curve<Bits>(knots, count, end), end, true);
    }
    std::size_t place(Bits b) const noexcept {
        const tables* t = t_.get();
        if (!t) return 0;
        const std::uint64_t x = std::min(std::uint64_t{b} > t->lo ? b - t->lo : 0, t->span) << t->shift;
        __extension__ using wide = unsigned __int128;
        wide p = static_cast<wide>(x) * t->scale;
        const cell* c = &t->cells[static_cast<std::size_t>(p >> 64)];
        while (c->width_or_node & is_node) {
            p = static_cast<wide>(static_cast<std::uint64_t>(p)) * fan;
            c = &t->below[c->width_or_node ^ is_node].cells[static_cast<std::size_t>(p >> 64)];
        }
        return static_cast<std::size_t>((c->at + multiply_high(c->width_or_node, static_cast<std::uint64_t>(p))) >> 32);
    }
};

// Takes keys at equal steps from all keys, for up to the wanted number of knots.
template<class Places>
struct from_knots : Places {
    static constexpr std::size_t samples = 2;
    double cells_a_bucket(std::size_t) const noexcept { return 0; }
    void copy(const auto& alloc, const from_knots& o) { Places::copy(alloc, o); }
    template<class Feed>
    std::size_t fit(const auto& alloc, std::uint64_t lo, std::uint64_t hi, std::size_t n, std::size_t buckets, std::size_t room, double, Feed feed) {
        using bits = typename Places::key_type;
        std::size_t taken = Places::samples;
        if constexpr (requires { Places::samples_for(n); }) taken = Places::samples_for(n);
        else if (taken > 33) taken = std::clamp<std::size_t>(n / 4, 33, taken);
        std::vector<bits> knots(taken, static_cast<bits>(lo));
        std::size_t at = 0, i = 0;
        feed([&](std::uint64_t k) {
            for (; i < taken && at == i * (n - 1) / (taken - 1); ++i) knots[i] = static_cast<bits>(k);
            ++at;
        });
        knots.back() = static_cast<bits>(hi);
        Places::fit(alloc, knots.data(), taken, buckets);
        std::size_t over = 0, in = 0, last = ~std::size_t{0};
        feed([&](std::uint64_t k) {
            const std::size_t b = Places::place(static_cast<bits>(k));
            in = b == last ? in + 1 : 1;
            last = b;
            over += in > room;
        });
        return over;
    }
};
template<class Type>
struct fitted_places {
    using type = from_knots<Type>;
    static constexpr bool known = false;
    static constexpr std::size_t expected = 0;
    static void knots(auto*) noexcept {}
};
template<class Key, class Bits, class Code, int N> struct places_for<Key, Bits, Code, dist::cuts<N>> : fitted_places<cut_places<Bits, N>> {};
template<class Key, class Bits, class Code, int N> struct places_for<Key, Bits, Code, dist::lines<N>> : fitted_places<line_places<Bits, N>> {};
template<class Key, class Bits, class Code, int N> struct places_for<Key, Bits, Code, dist::cells<N>> : fitted_places<cell_places<Bits, N, false>> {};
template<class Key, class Bits, class Code, int S, int L, int M> struct places_for<Key, Bits, Code, dist::curve<S, L, M>> : fitted_places<curve_places<Bits, S, L, M>> {};
template<class Key, class Bits, class Code, int N> struct places_for<Key, Bits, Code, dist::log_cells<N>> : fitted_places<cell_places<Bits, N, true>> {};
template<class Key, class Bits, class Code, int N> struct places_for<Key, Bits, Code, dist::nodes<N>> : fitted_places<node_places<Bits, N>> {};

} // namespace vibes::detail
