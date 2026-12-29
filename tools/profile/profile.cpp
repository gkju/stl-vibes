// pogo++: picks data structures from a recorded profile, as a compiler's PGO does for
// code. Finds out how the keys of a program are spread, and which container suits them.
//
//   profile app.trace                        what the program does, fits and timings
//   profile app.trace --header choices.hpp   also write the choices for tuned.hpp
//   profile app.trace --test other.trace     fit on one run, time on another
//   profile app.trace --json choices.json    also write all of it for other tools
//
// Traces come from vibes/record.hpp. The timings replay the recorded calls, so they leave
// out what the program does in between, and its effect on the caches.
#include "candidates.hpp"

#include <vibes/fastset.hpp>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <sstream>
#include <unordered_map>

#ifdef WITH_EASTL
// EASTL's default allocator calls these two overloads.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }
#endif

namespace profile {
namespace {

using sorted = std::vector<u64>;

// ------------------------------------------------------------------ keys

// Infinity and NaN as the largest or smallest number, by the place of their code in the order.
template<class T, class Bits>
T finite(Bits bits) {
    using code = vibes::detail::order_code<T>;
    using limits = std::numeric_limits<T>;
    return code::from(std::clamp(bits, code::to(limits::lowest()), code::to(limits::max())));
}
// A key as C++ source, or to read.
std::string half(const std::string& kind, u32 bits, bool source) {
    if (kind[0] == 'f') {
        std::ostringstream o;
        o.precision(9);
        o << (source ? finite<float>(bits) : vibes::detail::order_code<float>::from(bits));
        std::string s = o.str();
        if (source && s.find_first_of(".e") == s.npos) s += ".0";
        return source ? s + "f" : s;
    }
    if (kind[0] == 'u') return std::to_string(bits) + (source ? "u" : "");
    const int v = vibes::detail::order_code<int>::from(bits);
    return source && v == std::numeric_limits<int>::min() ? "-2147483647 - 1" : std::to_string(v);
}
std::string show(const site& s, u64 bits, bool source = false) {
    if (s.order == trace::order::greater) bits = s.key_bytes == 8 ? ~bits : ~bits & 0xffffffffu;
    if (const auto comma = s.kind.find(','); comma != s.kind.npos)
        return "{" + half(s.kind.substr(0, comma), static_cast<u32>(bits >> 32), source) + ", " + half(s.kind.substr(comma + 1), static_cast<u32>(bits), source) + "}";
    if (s.key_bytes == 4) return half(s.kind, static_cast<u32>(bits), source);
    if (s.kind == "f64") {
        std::ostringstream o;
        o.precision(source ? 17 : 6);
        o << (source ? finite<double>(bits) : vibes::detail::order_code<double>::from(bits));
        const std::string v = o.str();
        return source && v.find_first_of(".e") == v.npos ? v + ".0" : v;
    }
    if (s.kind == "i64") {
        const auto v = vibes::detail::order_code<std::int64_t>::from(bits);
        return source && v == std::numeric_limits<std::int64_t>::min() ? "-9223372036854775807 - 1" : std::to_string(v);
    }
    return std::to_string(bits) + (source ? "u" : "");
}
// How far k is from lo, which is not above it. Large whole numbers are subtracted before
// they become a double, which could not tell neighbours apart.
double distance(const site& s, u64 lo, u64 k) {
    const auto real = [&](u64 b) {
        if (s.order == trace::order::greater) b = s.key_bytes == 8 ? ~b : ~b & 0xffffffffu;
        if (s.kind == "f64") return finite<double>(b) / 4; // So that no difference is infinite.
        return static_cast<double>(finite<float>(static_cast<u32>(s.kind == "f32" ? b : b >> 32)));
    };
    if (s.kind == "f64" || s.kind == "f32" || s.kind.starts_with("f32,")) return std::abs(real(k) - real(lo));
    return static_cast<double>(k - lo);
}
bool fits(const site& s) { return s.key_bytes != 0 && s.kind != "text" && s.kind != "other" && s.order != trace::order::other; }

// ----------------------------------------------------- empirical distributions

u64 quantile(const sorted& v, double q) { return v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))]; }

// Largest distance between the empirical distribution function of v and the straight
// line from its smallest to its largest key. 0 is perfectly uniform.
double from_uniform(const site& s, const sorted& v) {
    const double width = distance(s, v.front(), v.back()), n = static_cast<double>(v.size());
    if (!(width > 0)) return 1;
    double most = 0;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const double x = distance(s, v.front(), v[i]) / width;
        most = std::max({most, std::abs(x - static_cast<double>(i) / n), std::abs(x - static_cast<double>(i + 1) / n)});
    }
    return most;
}
// The same distance between two samples.
double between(const sorted& a, const sorted& b) {
    double most = 0;
    for (std::size_t i = 0, j = 0; i < a.size() && j < b.size();) {
        const u64 k = std::min(a[i], b[j]);
        while (i < a.size() && a[i] <= k) ++i;
        while (j < b.size() && b[j] <= k) ++j;
        most = std::max(most, std::abs(static_cast<double>(i) / static_cast<double>(a.size()) - static_cast<double>(j) / static_cast<double>(b.size())));
    }
    return most;
}

// Every k-th value of a stream, with k doubling so that at most 2^20 remain.
struct sample {
    sorted keys;
    std::size_t every = 1, turn = 0;
    void add(u64 k) {
        if (turn++ % every) return;
        keys.push_back(k);
        if (keys.size() < std::size_t{1} << 20) return;
        std::size_t to = 0;
        for (std::size_t i = 0; i < keys.size(); i += 2) keys[to++] = keys[i];
        keys.resize(to);
        every *= 2;
    }
};

struct profile {
    std::size_t calls[10] = {}, hits[10] = {}, steps = 0, total = 0, containers = 0;
    std::size_t largest = 0, typical = 0; // Keys. Half of the calls are to containers at least as large as typical.
    std::size_t up = 0, down = 0;         // Insertions after, and before, all keys inserted earlier.
    sorted inserted, looked_up, early, late; // Samples. early and late are the halves of inserted.
    sorted live;                          // All keys of the largest container when it was fullest.
    double hot = 0;                       // Share of the lookups that go to the 1% most wanted keys.
    std::vector<std::pair<u64, double>> atoms[3]; // Keys with 2% or more of the insertions, lookups and erasures, and their share.
    struct range { u64 lo, hi; double keys, lookups; };
    std::vector<range> filled;            // Where whole numbers are close together, with the share of the live keys and of the lookups.
    double uniform = 1, shift = 0, drift = 0, density = 0;
    double piled = 0, piled_quantiles = 0; // Share of live keys that do not fit in their buckets.

    bool uses_order() const {
        bool any = steps != 0;
        for (const call c : {call::bound, call::begin, call::last}) any |= calls[static_cast<int>(c)] != 0;
        return any;
    }
};

// Share of the keys beyond 15 in a bucket, at 4.5 keys a bucket, if place says where they go.
template<class Place>
double overflow(const sorted& live, Place place) {
    std::size_t over = 0, in = 0, last = ~std::size_t{0};
    for (const u64 k : live) {
        const std::size_t b = place(k);
        in = b == last ? in + 1 : 1;
        last = b;
        over += in > 15;
    }
    return static_cast<double>(over) / static_cast<double>(live.size());
}

// Exact counts for up to a million keys, and nothing for keys that come after those.
struct counts {
    std::unordered_map<u64, u32> of;
    std::size_t all = 0;
    void add(u64 k) {
        ++all;
        if (of.size() < 1 << 20) ++of[k];
        else if (const auto at = of.find(k); at != of.end()) ++at->second;
    }
    std::vector<std::pair<u64, double>> atoms() const {
        std::vector<std::pair<u64, double>> a;
        for (const auto& [k, n] : of) if (n >= 32 && n * 50.0 >= static_cast<double>(all)) a.emplace_back(k, n / static_cast<double>(all));
        std::sort(a.begin(), a.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
        return a;
    }
};

// Runs of at least 64 keys with at most 32 numbers for each.
std::vector<profile::range> filled(const sorted& live, const sorted& looked_up) {
    std::vector<profile::range> all;
    for (std::size_t from = 0, to; from < live.size(); from = to) {
        for (to = from + 1; to < live.size() && live[to] - live[to - 1] <= 256; ++to) {}
        const u64 lo = live[from], hi = live[to - 1];
        if (to - from < 64 || (hi - lo) / 32 > to - from) continue;
        const auto found = std::upper_bound(looked_up.begin(), looked_up.end(), hi) - std::lower_bound(looked_up.begin(), looked_up.end(), lo);
        all.push_back({lo, hi, static_cast<double>(to - from) / static_cast<double>(live.size()), static_cast<double>(found) / static_cast<double>(std::max<std::size_t>(1, looked_up.size()))});
    }
    std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.keys > b.keys; });
    return all;
}

profile study(const recording& r, const site& s) {
    profile p;
    p.containers = s.containers.size();
    sample in, out;
    std::vector<std::pair<std::size_t, std::size_t>> sizes; // Largest size, calls.
    std::size_t fullest = 0, when = 0;
    counts of[3]; // Insertions, lookups and erasures.
    const auto& wanted = of[1].of;
    for (const auto c : s.containers) {
        const auto& log = r.containers[c].calls;
        std::size_t n = 0, most = 0, at = 0;
        u64 lowest = ~u64{0}, highest = 0;
        for (std::size_t i = 0; i < log.size(); ++i) {
            const entry& e = log[i];
            const int what = static_cast<int>(e.what);
            if (trace::has_count(e.what)) { p.steps += e.key; continue; }
            ++p.calls[what];
            p.hits[what] += e.hit;
            if (e.what == call::insert) of[0].add(e.key);
            else if (e.what == call::erase) of[2].add(e.key);
            if (e.what == call::insert || e.what == call::load) {
                if (!e.hit) continue;
                in.add(e.key);
                p.up += e.key > highest || highest < lowest;
                p.down += e.key < lowest && lowest <= highest;
                lowest = std::min(lowest, e.key);
                highest = std::max(highest, e.key);
                if (++n > most) { most = n; at = i; }
            } else if (e.what == call::erase) n -= e.hit && n;
            else if (e.what == call::clear) n = 0;
            else if (e.what == call::find || e.what == call::bound) {
                out.add(e.key);
                of[1].add(e.key);
            }
        }
        p.total += log.size();
        sizes.emplace_back(most, log.size());
        if (most > p.largest) { p.largest = most; fullest = c; when = at; }
    }
    std::sort(sizes.rbegin(), sizes.rend());
    std::size_t covered = 0;
    for (const auto& [most, calls] : sizes) {
        p.typical = most;
        if ((covered += calls) * 2 >= p.total) break;
    }
    p.early.assign(in.keys.begin(), in.keys.begin() + static_cast<std::ptrdiff_t>(in.keys.size() / 2));
    p.late.assign(in.keys.begin() + static_cast<std::ptrdiff_t>(in.keys.size() / 2), in.keys.end());
    p.inserted = std::move(in.keys);
    p.looked_up = std::move(out.keys);
    for (sorted* v : {&p.early, &p.late, &p.inserted, &p.looked_up}) std::sort(v->begin(), v->end());
    if (p.largest) {
        vibes::fastset<u64> live;
        const auto& log = r.containers[fullest].calls;
        for (std::size_t i = 0; i <= when; ++i) {
            if (log[i].what == call::insert || log[i].what == call::load) live.insert(log[i].key);
            else if (log[i].what == call::erase) live.erase(log[i].key);
            else if (log[i].what == call::clear) live.clear();
        }
        for (const u64 k : live) p.live.push_back(k);
    }
    if (!wanted.empty()) {
        std::vector<u32> counts;
        for (const auto& [k, n] : wanted) counts.push_back(n);
        std::sort(counts.rbegin(), counts.rend());
        const double all = std::accumulate(counts.begin(), counts.end(), 0.0);
        p.hot = std::accumulate(counts.begin(), counts.begin() + static_cast<std::ptrdiff_t>((counts.size() + 99) / 100), 0.0) / all;
    }
    for (int i = 0; i < 3; ++i) p.atoms[i] = of[i].atoms();
    if (p.live.empty() || p.inserted.empty()) return p;
    if (s.kind[0] != 'f' && s.kind.find(',') == s.kind.npos) p.filled = filled(p.live, p.looked_up);
    p.uniform = from_uniform(s, p.inserted);
    if (!p.looked_up.empty()) p.shift = between(p.inserted, p.looked_up);
    if (p.early.size() > 32) p.drift = between(p.early, p.late);
    const auto& l = p.live;
    p.density = static_cast<double>(l.size()) / (static_cast<double>(l.back() - l.front()) + 1);
    const double buckets = static_cast<double>((l.size() * 2 + 8) / 9);
    const double width = distance(s, l.front(), l.back());
    p.piled = width > 0 ? overflow(l, [&](u64 k) { return static_cast<std::size_t>(distance(s, l.front(), k) / width * buckets); }) : 1;
    p.piled_quantiles = overflow(l, [&](u64 k) {
        const auto rank = [&](int i) { return static_cast<std::size_t>(i) * (l.size() - 1) / 32; };
        int part = 0;
        for (int step = 16; step; step /= 2) if (k >= l[rank(part + step)]) part += step;
        const u64 a = l[rank(part)], b = l[rank(part + 1)];
        return static_cast<std::size_t>((part + (b > a ? std::min(static_cast<double>(k - a) / static_cast<double>(b - a), 0.999999) : 0)) * buckets / 32);
    });
    return p;
}

// In words. The numbers behind them are printed too.
std::string describe(const site& s, const profile& p) {
    if (p.inserted.empty()) return "nothing inserted";
    std::vector<std::string> words;
    const double inserts = static_cast<double>(p.calls[static_cast<int>(call::insert)] + p.calls[static_cast<int>(call::load)]);
    const bool whole = s.kind[0] != 'f' && s.kind.find(',') == s.kind.npos;
    if (whole && p.density > 1.0 / 32) words.push_back("dense whole numbers");
    if (static_cast<double>(p.up) > 0.9 * inserts) words.push_back("ascending");
    else if (static_cast<double>(p.down) > 0.9 * inserts) words.push_back("descending");
    if (p.uniform < 0.03 + 1.6 / std::sqrt(static_cast<double>(p.inserted.size()))) words.push_back("uniform");
    else if (p.piled < 0.02) words.push_back("nearly uniform");
    else if (p.piled_quantiles < 0.05) words.push_back("a smooth curve");
    else words.push_back("clustered");
    if (p.drift > 0.2) words.push_back("moving over time");
    std::string all;
    for (const auto& w : words) all += (all.empty() ? "" : ", ") + w;
    return all;
}

fit fit_of(const profile& p) {
    fit f;
    if (p.inserted.empty()) return f;
    f.lo = p.inserted.front();
    f.hi = p.inserted.back();
    for (int i = 0; i <= 32; ++i) f.knots[i] = quantile(p.inserted, i / 32.0);
    f.expected = p.typical;
    f.dense = static_cast<double>(f.hi - f.lo) < 128 * static_cast<double>(p.typical);
    return f;
}

std::vector<timing> replay_all(const recording& r, const site& s, const fit& f, int rounds) {
    if (s.kind == "f32") return replay_as<float>(r, s, f, rounds);
    if (s.kind == "f64") return replay_as<double>(r, s, f, rounds);
    if (s.kind.starts_with("f32,")) return replay_as<float_pair>(r, s, f, rounds); // Whatever the second half is, its order is the same.
    if (s.kind == "i32,i32") return replay_as<int_pair>(r, s, f, rounds);
    if (s.key_bytes == 4) return s.kind[0] == 'i' ? replay_as<int>(r, s, f, rounds) : replay_as<unsigned>(r, s, f, rounds);
    return s.kind == "i64" ? replay_as<long>(r, s, f, rounds) : replay_as<unsigned long>(r, s, f, rounds);
}
std::vector<timing> replay(const recording& r, const site& s, const fit& f, int rounds) {
    auto t = replay_all(r, s, f, rounds);
    // Addresses are different in every run, so fixed ranges and tables are worth nothing.
    if (s.kind == "ptr") for (const int id : {uniform_fit, quantiles_fit, dense_fit}) t[static_cast<std::size_t>(id)].ns = 0;
    // Pairs of other types are replayed as one whole number, but are not dense as such.
    if (s.kind.find(',') != s.kind.npos) for (const int id : {dense_, dense_fit}) t[static_cast<std::size_t>(id)].ns = 0;
    return t;
}

// For tests, which must not depend on how busy the computer is. VIBES_REPLAY_TIMES takes the
// place of what was measured, such as "std=90,vibes=60,fast=50,uniform<>=20". Types that it
// leaves out are not chosen.
void fix(std::vector<timing>& t, std::string times) {
    std::map<std::string, double> ns;
    std::istringstream in(times);
    for (std::string one; std::getline(in, one, ',');) {
        const auto at = one.rfind('=');
        if (at == one.npos || !(ns[one.substr(0, at)] = std::strtod(one.c_str() + at + 1, nullptr))) throw std::runtime_error("no time in VIBES_REPLAY_TIMES: " + one);
    }
    for (const int id : {std_, vibes_, fast_}) if (!ns.count(types[id])) throw std::runtime_error(std::string("VIBES_REPLAY_TIMES needs ") + types[id]);
    for (auto& x : t) x.ns = x.ns && ns.count(x.type) ? ns[x.type] : 0;
}

// The faster of the two trees.
int tree_of(const std::vector<timing>& t) { return t[vibes_].ns < t[fast_].ns ? vibes_ : fast_; }

// The fastest type, but only one that is clearly faster than both trees. A distribution
// that the container finds by itself cannot go out of date, so it wins ties.
int choose(const std::vector<timing>& t) {
    int best = fast_;
    double limit = 0.9 * t[static_cast<std::size_t>(tree_of(t))].ns;
    for (const int id : {uniform_, dense_, quantiles_, uniform_fit, dense_fit, quantiles_fit}) {
        const bool fixed = id == uniform_fit || id == dense_fit || id == quantiles_fit;
        if (t[static_cast<std::size_t>(id)].ns == 0 || t[static_cast<std::size_t>(id)].ns >= limit * (fixed && best != fast_ ? 0.95 : 1)) continue;
        best = id;
        limit = t[static_cast<std::size_t>(id)].ns;
    }
    return best;
}

// The faster hash container, if it is clearly faster than the choice above. -1 if there is none.
int unordered(const std::vector<timing>& t, int best) {
    const int id = t[hash_].ns < t[fast_hash_].ns ? hash_ : fast_hash_;
    const double other = std::min(t[static_cast<std::size_t>(best)].ns, t[static_cast<std::size_t>(tree_of(t))].ns);
    return t[static_cast<std::size_t>(id)].ns > 0 && t[static_cast<std::size_t>(id)].ns < 0.9 * other ? id : -1;
}
std::string unordered_name(int id, bool map) { return std::string(id == fast_hash_ ? "fast_" : "") + "unordered_" + (map ? "map" : "set"); }

// A type that gives up something more, if it is clearly faster than all that a tool may choose by itself. One run
// can't prove that a program can do without, so this is only a suggestion.
struct suggestion {
    int id = -1;
    std::string name, header, price;
};
suggestion relaxed(const std::vector<timing>& t, int best, bool map) {
    suggestion s;
    double limit = std::min(t[static_cast<std::size_t>(best)].ns, t[static_cast<std::size_t>(tree_of(t))].ns);
    for (const int id : {hash_, fast_hash_}) if (t[static_cast<std::size_t>(id)].ns > 0) limit = std::min(limit, t[static_cast<std::size_t>(id)].ns);
    limit *= 0.9;
    for (const int id : {lazy_, small_, grow_}) if (const double ns = t[static_cast<std::size_t>(id)].ns; ns > 0 && ns < limit) {
        s.id = id;
        limit = ns;
    }
    const std::string what = map ? "map" : "set";
    if (s.id == lazy_) s = {s.id, "vibes::lazy" + what, "vibes/fast" + what + ".hpp", "bounds and walks can move elements, so threads that only read need a lock too, and walking soon after changes is slower"};
    if (s.id == small_) s = {s.id, "vibes::small" + what, "vibes/small.hpp", "no order, and every change ends all iterators and references"};
    if (s.id == grow_) s = {s.id, "vibes::grow" + what, "vibes/grow.hpp", "no order, nothing can be erased, and insertions end all references"};
    return s;
}

// Whether a name is a place in the source, such as bank.cpp:12, which the recorder writes for
// a container without a name. Names in tuned.hpp can have colons too, as in bank::accounts.
bool is_place(const std::string& name) {
    const auto colon = name.rfind(':');
    return colon != name.npos && colon + 1 < name.size() && name.find_first_not_of("0123456789", colon + 1) == name.npos;
}

std::string identifier(const std::string& name) {
    std::string s = "keys_of_";
    for (const char c : name) s += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return s;
}
std::string key_type(const std::string& kind) {
    static const std::map<std::string, std::string> names{{"i8", "std::int8_t"}, {"i16", "std::int16_t"}, {"i32", "std::int32_t"}, {"i64", "std::int64_t"},
        {"u8", "std::uint8_t"}, {"u16", "std::uint16_t"}, {"u32", "std::uint32_t"}, {"u64", "std::uint64_t"}, {"f32", "float"}, {"f64", "double"}};
    if (const auto comma = kind.find(','); comma != kind.npos) return "std::pair<" + key_type(kind.substr(0, comma)) + ", " + key_type(kind.substr(comma + 1)) + ">";
    const auto at = names.find(kind);
    return at == names.end() ? "std::uint64_t" : at->second;
}
// The distribution as C++, and what has to be defined before it.
std::pair<std::string, std::string> source(const site& s, const fit& f, int id, const std::string& name) {
    const bool pair = s.kind.find(',') != s.kind.npos;
    fit g = f;
    if (s.order == trace::order::greater) { // show() turns keys back, so put them in ascending order again.
        std::swap(g.lo, g.hi);
        std::reverse(std::begin(g.knots), std::end(g.knots));
    }
    const auto end = [&](u64 b) {
        const std::string v = show(s, b, true);
        return pair ? v.substr(1, v.find(',') - 1) : v;
    };
    const std::string range = end(g.lo) + ", " + end(g.hi);
    const bool point = end(g.lo) == end(g.hi);
    if (id == uniform_ || (id == uniform_fit && point)) return {"vibes::dist::uniform<>", ""};
    if (id == quantiles_) return {"vibes::dist::quantiles<>", ""};
    if (id == dense_ || (id == dense_fit && point)) return {"vibes::dist::dense<>", ""};
    if (id == uniform_fit) return {"vibes::dist::uniform<" + range + ", " + std::to_string(f.expected) + ">", ""};
    if (id == dense_fit) return {"vibes::dist::dense<" + range + ">", ""};
    if (id != quantiles_fit) return {"void", ""};
    std::string table = "struct " + name + " {\n    static constexpr std::size_t expected = " + std::to_string(f.expected) + ";\n    static constexpr " + key_type(s.kind) + " knots[33] = {";
    for (int i = 0; i <= 32; ++i) table += (i % 8 ? " " : "\n        ") + show(s, g.knots[i], true) + ",";
    return {"vibes::dist::quantiles<" + name + ">", table + "\n    };\n};\n"};
}

// JSON for one place in the source. Other tools may rely on the names, so only add to them.
std::string quoted(const std::string& s) {
    std::string q = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') (q += '\\') += c;
        else if (c == '\n') q += "\\n";
        else if (static_cast<unsigned char>(c) < 32) { char u[8]; std::snprintf(u, sizeof u, "\\u%04x", c); q += u; }
        else q += c;
    }
    return q + '"';
}
std::string as_json(const site& s, const profile& p, const std::vector<timing>& t, const fit& f) {
    std::ostringstream o;
    const auto field = [&](const char* name, const auto& v) { o << ",\n     " << quoted(name) << ": " << v; };
    const auto yes = [](bool b) { return b ? "true" : "false"; };
    const bool map = s.mapped_bytes != 0, hashed = s.order == trace::order::hashed;
    const auto calls = [&](call c) { return p.calls[static_cast<int>(c)]; };
    o << "    {\"site\": " << quoted(s.name);
    field("container", hashed ? "\"hash\"" : map ? "\"map\"" : "\"set\"");
    field("key", quoted(s.kind));
    field("mapped_bytes", s.mapped_bytes);
    field("containers", p.containers);
    field("calls", p.total);
    field("largest", p.largest);
    field("typical", p.typical);
    o << ",\n     \"operations\": {\"insert\": " << calls(call::insert) + calls(call::load) << ", \"erase\": " << calls(call::erase) << ", \"find\": " << calls(call::find)
      << ", \"bound\": " << calls(call::bound) << ", \"begin\": " << calls(call::begin) << ", \"steps\": " << p.steps << "}";
    field("order_used", yes(p.uses_order()));
    field("hot_share", p.hot);
    if (fits(s) && !p.inserted.empty()) {
        field("keys", quoted(describe(s, p)));
        o << ",\n     \"misfits\": {\"uniform\": " << p.piled << ", \"quantiles\": " << p.piled_quantiles << "}";
    }
    if (t.empty()) { // No replay, so nothing to go by.
        field("pick", "null");
        return o.str() + "}";
    }
    o << ",\n     \"ns_per_call\": {";
    const char* comma = "";
    for (const timing& x : t) if (x.ns) { o << comma << quoted(x.type) << ": " << x.ns; comma = ", "; }
    o << "}";
    const int best = choose(t), tree = tree_of(t);
    const auto [d, table] = source(s, f, best, identifier(s.name));
    const bool plain = d == "void";
    const std::string what = std::string(plain ? tree == fast_ ? "fast" : "" : "dist") + (map ? "map" : "set");
    field("pick", quoted("vibes::" + what));
    field("header", quoted("vibes/" + what + ".hpp"));
    field("distribution", plain ? "null" : quoted(d));
    field("definitions", quoted(plain ? "" : table));
    field("speed_over_std", t[std_].ns / t[static_cast<std::size_t>(plain ? tree : best)].ns);
    field("speed_over_tree", t[static_cast<std::size_t>(tree)].ns / t[static_cast<std::size_t>(plain ? tree : best)].ns);
    if (const int id = unordered(t, best); id >= 0) // Only right if the program never needs the order, which one run can't prove.
        o << ",\n     \"if_order_is_never_needed\": {\"pick\": " << quoted("vibes::" + unordered_name(id, map)) << ", \"header\": " << (id == hash_ ? "\"vibes/unordered.hpp\"" : "\"vibes/fast_unordered.hpp\"")
          << ", \"speed_over_std\": " << t[std_].ns / t[static_cast<std::size_t>(id)].ns << "}";
    if (const suggestion x = relaxed(t, best, map); x.id >= 0)
        o << ",\n     \"if_less_is_enough\": {\"pick\": " << quoted(x.name) << ", \"header\": " << quoted(x.header) << ", \"price\": " << quoted(x.price)
          << ", \"speed_over_std\": " << t[std_].ns / t[static_cast<std::size_t>(x.id)].ns << "}";
    return o.str() + "}";
}

void print_quantiles(const site& s, const char* what, const sorted& v) {
    std::printf("  %-10s", what);
    for (const double q : {0.0, 0.01, 0.25, 0.5, 0.75, 0.99, 1.0}) std::printf(" %14s", show(s, quantile(v, q)).c_str());
    std::puts("");
}

} // namespace
} // namespace profile

int main(int argc, char** argv) try {
    using namespace profile;
    std::string path, header, json, test;
    int rounds = 3;
    std::size_t least = 1000;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--header" && i + 1 < argc) header = argv[++i];
        else if (a == "--json" && i + 1 < argc) json = argv[++i];
        else if (a == "--test" && i + 1 < argc) test = argv[++i];
        else if (a == "--rounds" && i + 1 < argc) rounds = std::atoi(argv[++i]);
        else if (a == "--least" && i + 1 < argc) least = static_cast<std::size_t>(std::atoll(argv[++i]));
        else if (path.empty() && a[0] != '-') path = a;
        else path = "", i = argc;
    }
    if (path.empty()) {
        std::fputs("pogo++: picks data structures from a recorded profile\nusage: profile app.trace [--header choices.hpp] [--json choices.json] [--test other.trace] [--rounds 3] [--least 1000 calls]\n", stderr);
        return 2;
    }
    const recording r = read(path);
    recording other;
    if (!test.empty()) other = read(test);
    if (r.sample > 1) std::printf("One key in %" PRIu64 " was recorded. Counts are for those keys only, and nothing can be timed.\n", r.sample);

    std::string tables, choices, objects;
    std::set<std::string> named;
    const auto note = [&](const std::string& object) { (objects += objects.empty() ? "" : ",\n") += object; };
    std::vector<const site*> sites;
    for (const site& s : r.sites) sites.push_back(&s);
    const auto weight = [&](const site* s) {
        std::size_t n = 0;
        for (const auto c : s->containers) n += r.containers[c].calls.size();
        return n;
    };
    std::sort(sites.begin(), sites.end(), [&](auto* a, auto* b) { return weight(a) > weight(b); });
    for (const site* s : sites) {
        if (weight(s) < least) continue;
        const auto p = study(r, *s);
        const auto percent = [&](call c) { return 100.0 * static_cast<double>(p.calls[static_cast<int>(c)]) / static_cast<double>(p.total); };
        const auto hit = [&](call c) { return 100.0 * static_cast<double>(p.hits[static_cast<int>(c)]) / static_cast<double>(std::max<std::size_t>(1, p.calls[static_cast<int>(c)])); };
        std::printf("\n%s: %s of %s%s\n", s->name.c_str(), s->order == trace::order::hashed ? "hash container" : s->mapped_bytes ? "map" : "set", s->kind.c_str(),
                    s->mapped_bytes ? (" to " + std::to_string(s->mapped_bytes) + " bytes").c_str() : "");
        std::printf("  %zu containers, %zu calls, largest %zu keys, typical %zu\n", p.containers, p.total, p.largest, p.typical);
        std::printf("  insert %.0f%% (%.0f%% new), erase %.0f%% (%.0f%% there), find %.0f%% (%.0f%% there), bound %.0f%%, begin %.0f%%, %.1f steps a call\n",
                    percent(call::insert) + percent(call::load), hit(call::insert), percent(call::erase), hit(call::erase), percent(call::find), hit(call::find),
                    percent(call::bound), percent(call::begin), static_cast<double>(p.steps) / static_cast<double>(p.total));
        if (!p.uses_order() && s->order != trace::order::hashed) std::puts("  The order of the keys is never used, so a hash container would also do.");
        if (!fits(*s)) { std::puts("  No distribution can be used with this key type or comparator."); note(as_json(*s, p, {}, {})); continue; }
        if (p.inserted.empty()) { note(as_json(*s, p, {}, {})); continue; }
        std::printf("  %-10s %14s %14s %14s %14s %14s %14s %14s\n", "", "least", "1%", "25%", "50%", "75%", "99%", "most");
        print_quantiles(*s, "inserted", p.inserted);
        if (!p.looked_up.empty()) print_quantiles(*s, "looked up", p.looked_up);
        std::printf("  Keys are %s.\n", describe(*s, p).c_str());
        std::printf("  distance from uniform %.3f, looked up from inserted %.3f, later from earlier %.3f\n", p.uniform, p.shift, p.drift);
        std::printf("  when fullest: 1 key in %.3g numbers, %.1f%% do not fit in uniform buckets, %.1f%% in quantile buckets\n", 1 / p.density, 100 * p.piled, 100 * p.piled_quantiles);
        const char* const ops[] = {"insertions", "lookups", "erasures"};
        for (int i = 0; i < 3; ++i) if (!p.atoms[i].empty()) {
            double all = 0;
            for (const auto& [k, share] : p.atoms[i]) all += share;
            std::printf("  atoms: %.0f%% of the %s are of %zu keys:", 100 * all, ops[i], p.atoms[i].size());
            for (std::size_t j = 0; j < std::min<std::size_t>(5, p.atoms[i].size()); ++j) std::printf(" %s (%.0f%%)", show(*s, p.atoms[i][j].first).c_str(), 100 * p.atoms[i][j].second);
            std::puts(p.atoms[i].size() > 5 ? " ..." : "");
        }
        if (p.filled.size() > 1 || (p.filled.size() == 1 && p.filled[0].keys < 0.999)) for (std::size_t j = 0; j < std::min<std::size_t>(3, p.filled.size()); ++j) {
            const auto& f = p.filled[j];
            std::printf("  dense range %s to %s: %.0f%% of the keys, %.0f%% of the lookups\n", show(*s, f.lo).c_str(), show(*s, f.hi).c_str(), 100 * f.keys, 100 * f.lookups);
        }
        if (p.hot > 0.1) std::printf("  %.0f%% of the lookups go to the 1%% most wanted keys\n", 100 * p.hot);
        if (r.sample > 1 || other.sample > 1) { note(as_json(*s, p, {}, {})); continue; }

        const fit f = fit_of(p);
        auto t = replay(r, *s, f, rounds);
        if (const char* times = std::getenv("VIBES_REPLAY_TIMES")) fix(t, times);
        const int best = choose(t);
        note(as_json(*s, p, t, f));
        const auto print = [&](const char* what) {
            std::printf("  %-10s", what);
            for (const timing& x : t) if (x.ns) std::printf(" %s %.1f", x.type, x.ns);
            std::puts("  (ns a call)");
        };
        print("replay");
        std::string name = identifier(s->name);
        while (tables.find("struct " + name + " {") != tables.npos) name += '_'; // Two names can differ only in signs.
        const auto [d, table] = source(*s, f, best, name);
        if (d == "void") std::printf("  -> keep the tree, %s is the faster one with %.2f times the speed of std\n", tree_of(t) == vibes_ ? "vibes" : "fast", t[std_].ns / t[static_cast<std::size_t>(tree_of(t))].ns);
        else std::printf("  -> %s, %.2f times the speed of the faster tree and %.2f of std\n", d.c_str(), t[static_cast<std::size_t>(tree_of(t))].ns / t[static_cast<std::size_t>(best)].ns, t[std_].ns / t[static_cast<std::size_t>(best)].ns);
        if (const int id = unordered(t, best); id >= 0) std::printf("  -> vibes::%s if the program never needs the order of the keys, %.2f times the speed of std\n", unordered_name(id, s->mapped_bytes != 0).c_str(), t[std_].ns / t[static_cast<std::size_t>(id)].ns);
        if (const suggestion x = relaxed(t, best, s->mapped_bytes != 0); x.id >= 0)
            std::printf("  -> %s if the program can do with less (%s), %.2f times the speed of std\n", x.name.c_str(), x.price.c_str(), t[std_].ns / t[static_cast<std::size_t>(x.id)].ns);
        if (!test.empty()) for (const site& o : other.sites) if (o.name == s->name && o.kind == s->kind && o.mapped_bytes == s->mapped_bytes) {
            t = replay(other, o, f, rounds);
            print("other run");
            std::printf("     the choice has %.2f times the speed of the faster tree there and %.2f of std\n", t[static_cast<std::size_t>(tree_of(t))].ns / t[static_cast<std::size_t>(best)].ns, t[std_].ns / t[static_cast<std::size_t>(best)].ns);
        }
        if (is_place(s->name)) continue; // Not from tuned.hpp.
        // A choice is for a name, so it has to suit every container with that name.
        bool mixed = false;
        for (const site& o : r.sites) mixed |= o.name == s->name && (o.kind != s->kind || o.order != s->order);
        if (mixed) { std::printf("  This name is also used with other keys or another order, so the header keeps the tree. Give each its own name.\n"); continue; }
        if (!named.insert(s->name).second) continue; // The same keys with other values. The one with more calls counts.
        tables += table;
        const std::string line = "template<> struct vibes::choice<\"" + s->name + "\"> { using distribution = " + d + "; };\n";
        // Before version 18, Clang has no floating-point template arguments. It keeps the tree.
        const bool fraction = s->kind[0] == 'f' && (d.starts_with("vibes::dist::uniform<") || d.starts_with("vibes::dist::dense<")) && !d.ends_with("<>");
        choices += fraction ? "#if !defined(__clang__) || __clang_major__ >= 18\n" + line + "#endif\n" : line;
    }
    if (!header.empty()) {
        std::ofstream out(header);
        out << "// Written by pogo++ (tools/profile). Include it before anything that names the containers,\n// for example with -include.\n#pragma once\n#include <vibes/tuned.hpp>\n\n" << tables << choices;
        if (!out.flush()) throw std::runtime_error("cannot write " + header);
    }
    if (!json.empty()) {
        std::ofstream out(json);
        out << "{\"version\": 1,\n \"sampled\": " << r.sample << ",\n \"sites\": [\n" << objects << "\n]}\n";
        if (!out.flush()) throw std::runtime_error("cannot write " + json);
    }
} catch (const std::exception& e) {
    std::fprintf(stderr, "profile: %s\n", e.what());
    return 1;
}
