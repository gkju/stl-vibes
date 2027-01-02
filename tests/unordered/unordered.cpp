#include "inspect.hpp"

#include <algorithm>
#include <any>
#include <array>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <new>
#include <random>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The standard has no hash for these strings, so a program may bring its own.
#ifdef _LIBCPP_VERSION
struct byte_traits : std::char_traits<char> {}; // It has none for unsigned char.
using byte_text = std::basic_string<char, byte_traits>;
#else
using byte_text = std::basic_string<unsigned char>;
#endif
template<>
struct std::hash<byte_text> {
    static inline int calls = 0;
    std::size_t operator()(const byte_text& s) const noexcept {
        ++calls;
        return s.size();
    }
};

// All of these are equal, but their hashes differ. The standard forbids that, but some programs do it. libstdc++ mostly
// keeps such keys apart, and these containers have to as well.
struct alike {
    int id;
    explicit alike(int i) : id(i) {}
    friend bool operator==(const alike&, const alike&) = default; // Only to compare whole maps.
};
template<> struct std::hash<alike> { std::size_t operator()(const alike& k) const { return std::hash<int>()(k.id); } };
template<> struct std::equal_to<alike> { bool operator()(const alike&, const alike&) const { return true; } };

namespace {

using vibes::detail::hashing::inspect;

// ------------------------------------------------------------- ingredients

struct constant_hash { std::size_t operator()(const auto&) const { return 42; } };
struct few_hashes { // Not noexcept, and almost everything collides.
    template<class T> std::size_t operator()(const T& k) const { return std::hash<T>()(k) % 13; }
};
struct high_bits_only { // Tests that mix() reaches the bits that pick groups.
    template<class T> std::size_t operator()(const T& k) const noexcept { return std::hash<T>()(k) << 40; }
};
struct finished_hash {
    using is_avalanching = void;
    std::size_t operator()(std::uint64_t k) const noexcept { k *= 0x9e3779b97f4a7c15ull; k ^= k >> 32; return k * 0xd6e8feb86659fd93ull; }
};
struct text_hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>()(s); }
};
enum class colour : std::uint32_t {};
struct pair_key {
    int a, b;
    friend bool operator==(const pair_key&, const pair_key&) = default;
};
struct pair_hash { std::size_t operator()(const pair_key& k) const noexcept { return static_cast<std::size_t>(k.a) * 31 + static_cast<std::size_t>(k.b); } };

// Counts live objects, and can be told to throw.
struct tracked {
    static inline long alive = 0, fuse = -1;
    static void burn() { if (fuse >= 0 && fuse-- == 0) throw std::runtime_error("fuse"); }
    std::string text;
    tracked(std::uint64_t v = 0) : text("tracked value " + std::to_string(v)) { burn(); ++alive; }
    tracked(const tracked& o) : text(o.text) { burn(); ++alive; }
    tracked(tracked&& o) : text(std::move(o.text)) { burn(); ++alive; }
    tracked& operator=(const tracked&) = default;
    tracked& operator=(tracked&&) = default;
    ~tracked() { --alive; }
    friend bool operator==(const tracked& a, const tracked& b) { return a.text == b.text; }
};
struct tracked_hash {
    static inline long fuse = -1;
    std::size_t operator()(const tracked& t) const { return (*this)(t.text); }
    std::size_t operator()(const std::string& s) const {
        if (fuse >= 0 && fuse-- == 0) throw std::runtime_error("hash");
        return std::hash<std::string>()(s);
    }
    std::size_t operator()(std::uint64_t v) const {
        if (fuse >= 0 && fuse-- == 0) throw std::runtime_error("hash");
        return v;
    }
};

template<class K>
K make(std::uint64_t r) {
    if constexpr (std::is_same_v<K, std::string>) return (r % 3 ? "k" : "a key too long to be stored inside the string ") + std::to_string(r);
    else if constexpr (std::is_same_v<K, pair_key>) return {static_cast<int>(r % 50), static_cast<int>(r / 50)};
    else if constexpr (std::is_same_v<K, tracked>) return tracked(r);
    else if constexpr (std::is_pointer_v<K>) return reinterpret_cast<K>(static_cast<std::uintptr_t>(r * 8));
    else if constexpr (std::is_enum_v<K>) return static_cast<K>(r);
    else if constexpr (std::is_floating_point_v<K>) return r == 0 ? K(-0.0) : r == 1 ? K(0.0) : static_cast<K>(r) / 3;
    else if (r % 101 == 0) return std::numeric_limits<K>::max();
    else return static_cast<K>(r * (r % 2 ? 1 : 1024)); // Low entropy in the low bits.
}

template<class T> constexpr bool is_map = requires { typename T::mapped_type; };
template<class T> constexpr bool is_stable = requires(const T& t) { t.bucket_size(0); };
template<class T> constexpr bool iterates = requires(const T& t) { t.begin(); };

template<class V>
const auto& key_of(const V& v) { if constexpr (requires { v.first; }) return v.first; else return v; }

// ------------------------------------------------- comparison with std

template<class T, class Std>
void same(const T& t, const Std& model) {
    inspect::check(t);
    CHECK(t.size() == model.size() && t.empty() == model.empty());
    for (const auto& v : model) {
        CHECK(t.contains(key_of(v)) && t.count(key_of(v)) == 1);
        if constexpr (is_map<T>) CHECK(t.at(key_of(v)) == v.second);
        if constexpr (iterates<T>) {
            const auto it = t.find(key_of(v));
            CHECK(it != t.end());
            if constexpr (is_map<T>) CHECK(it->first == v.first && it->second == v.second);
            else CHECK(*it == v);
        }
    }
    std::size_t n = 0;
    if constexpr (iterates<T>) for (const auto& v : t) { CHECK(model.count(key_of(v))); ++n; }
    else if constexpr (is_map<T>) t.for_each([&](const auto& k, const auto& v) { CHECK(model.at(k) == v); ++n; });
    else t.for_each([&](const auto& k) { CHECK(model.count(k)); ++n; });
    CHECK(n == model.size());
    if constexpr (is_stable<T>) {
        std::size_t in_buckets = 0;
        if (t.bucket_count() < 5000) for (std::size_t b = 0; b < t.bucket_count(); ++b)
            for (auto it = t.begin(b); it != t.end(b); ++it) { CHECK(t.bucket(key_of(*it)) == b); ++in_buckets; }
        else in_buckets = n;
        CHECK(in_buckets == n);
        CHECK(t.load_factor() <= t.max_load_factor());
    }
}

// Random operations on both. Stable containers must also keep the address of
// every surviving element.
template<class T, class Std>
void replay(unsigned seed, std::size_t steps, std::uint64_t range) {
    using K = typename T::key_type;
    std::mt19937_64 rng(seed);
    T t;
    Std model;
    std::unordered_map<K, const void*, typename T::hasher, typename T::key_equal> where;
    std::uint64_t erase_bias = 3;
    for (std::size_t i = 0; i < steps; ++i) {
        if (i % (steps / 4 + 1) == 0) erase_bias = 2 + rng() % 6;
        const K k = make<K>(rng() % range);
        const int v = static_cast<int>(rng() % 1000);
        const bool had = model.count(k) != 0;
        if (rng() % 8 < erase_bias) {
            if constexpr (iterates<T>) {
                if (rng() % 2) {
                    const auto it = t.find(k);
                    CHECK((it != t.end()) == had);
                    if (had) t.erase(it);
                } else CHECK(t.erase(k) == std::size_t{had});
            } else CHECK(t.erase(k) == std::size_t{had});
            model.erase(k);
            where.erase(k);
        } else {
            bool added;
            const auto took = [](const auto& r) { if constexpr (requires { r.second; }) return r.second; else return r; };
            if constexpr (is_map<T>) {
                switch (rng() % 5) {
                case 0: added = took(t.insert({k, v})); model.insert({k, v}); break;
                case 1: added = took(t.emplace(k, v)); model.emplace(k, v); break;
                case 2: added = took(t.try_emplace(k, v)); model.try_emplace(k, v); break;
                case 3: added = took(t.insert_or_assign(k, v)); model.insert_or_assign(k, v); break;
                default: added = !had; t[k] += v; model[k] += v;
                }
            } else {
                added = rng() % 2 ? took(t.insert(k)) : took(t.emplace(K(k)));
                model.insert(k);
            }
            CHECK(added == !had);
            if constexpr (is_stable<T>) if (added) where[k] = std::addressof(*t.find(k));
        }
        if (rng() % 512 == 0) t.reserve(t.size() + rng() % 100);
        if constexpr (is_stable<T>) { if (rng() % 512 == 0) t.rehash(rng() % 300); }
        else if (rng() % 512 == 0) t.shrink_to_fit();
        if (rng() % 1024 == 0 || i + 1 == steps) {
            same(t, model);
            for (const auto& [key, address] : where) if constexpr (is_stable<T>) CHECK(std::addressof(*t.find(key)) == address);
            T copy(t);
            same(copy, model);
            CHECK(copy == t);
            T moved(std::move(copy));
            same(moved, model);
            CHECK(copy.empty());
            copy = moved;
            CHECK(copy == moved);
            moved.clear();
            CHECK(moved.empty() && (copy.empty() || !(copy == moved)));
            swap(moved, copy);
            same(moved, model);
            same(copy, Std());
            const auto gone = [](const auto& x, const auto&...) {
                if constexpr (requires { x.first; }) return x.second % 2 == 0;
                else return sizeof(x) % 2 == 1;
            };
            if constexpr (is_stable<T>) {
                std::size_t n = 0;
                for (auto& x : model) n += gone(x);
                CHECK(erase_if(moved, gone) == n && moved.size() == model.size() - n);
                inspect::check(moved);
            }
        }
        if (rng() % 8192 == 0) { t.clear(); model.clear(); where.clear(); }
    }
}

template<class K, class H = std::hash<K>, class E = std::equal_to<K>>
void replay_all(std::uint64_t range = 3000, std::size_t steps = 12000) {
    using std_set = std::unordered_set<K, H, E>;
    using std_map = std::unordered_map<K, int, H, E>;
    for (const std::uint64_t r : {std::uint64_t{12}, std::uint64_t{70}, range}) {
        replay<vibes::unordered_set<K, H, E>, std_set>(1, steps, r);
        replay<vibes::unordered_map<K, int, H, E>, std_map>(2, steps, r);
        replay<vibes::fast_unordered_set<K, H, E>, std_set>(3, steps, r);
        replay<vibes::fast_unordered_map<K, int, H, E>, std_map>(4, steps, r);
        replay<vibes::fastfast_unordered_set<K, H, E>, std_set>(5, steps, r);
        replay<vibes::fastfast_unordered_map<K, int, H, E>, std_map>(6, steps, r);
    }
}

// ---------------------------------------------------- the std interface

template<class T> concept has_mapped = requires { typename T::mapped_type; };
template<class T> concept has_extract = requires(T t) { t.extract(t.begin()); };

void interface() {
    using set = vibes::unordered_set<int>;
    using map = vibes::unordered_map<std::string, int>;
    static_assert(!has_mapped<set> && has_mapped<map> && has_extract<set> && has_extract<map>);
    static_assert(std::forward_iterator<set::iterator> && std::forward_iterator<map::const_iterator> && std::forward_iterator<map::local_iterator>);
    static_assert(std::is_convertible_v<map::iterator, map::const_iterator> && !std::is_convertible_v<map::const_iterator, map::iterator>);
    static_assert(std::is_same_v<map::value_type, std::pair<const std::string, int>>);
    static_assert(std::is_nothrow_move_constructible_v<set> && std::is_nothrow_move_assignable_v<map> && std::is_nothrow_swappable_v<map>);
    static_assert(std::is_same_v<std::iterator_traits<set::iterator>::iterator_category, std::forward_iterator_tag>);

    const std::vector<int> v{3, 1, 4, 1, 5, 9, 2, 6};
    set s(v.begin(), v.end());
    CHECK(s.size() == 7 && s == set({9, 6, 5, 4, 3, 2, 1}) && s != set{1});
    set from_buckets(100);
    CHECK(from_buckets.bucket_count() >= 100 && from_buckets.empty() && from_buckets.begin() == from_buckets.end());
    s = {7, 8};
    CHECK(s.size() == 2 && s.count(8) && !s.count(9));
    const auto [lo, hi] = s.equal_range(7);
    CHECK(std::distance(lo, hi) == 1 && *lo == 7);
    CHECK(s.equal_range(1).first == s.end());
    CHECK(*s.insert(s.end(), 20) == 20 && *s.emplace_hint(s.begin(), 21) == 21);
    s.insert({1, 2, 3});
    s.rehash(1000);
    CHECK(s.bucket_count() >= 1000);
    s.rehash(0);
    CHECK(s.bucket_count() < 100 && s.size() == 7);
    CHECK(s.bucket(1) < s.bucket_count() && s.bucket_size(s.bucket(1)) >= 1);
    CHECK(s.erase(s.begin(), s.end()) == s.end() && s.empty());
    set none;
    CHECK(none.find(1) == none.end() && !none.erase(1) && none.begin(none.bucket(1)) == none.end(0));
    none.clear();

    map m{{"a", 1}, {"b", 2}};
    m["c"] = 3;
    std::string key = "d";
    m[std::move(key)] = 4;
    CHECK(m.at("d") == 4 && std::as_const(m).at("a") == 1);
    bool threw = false;
    try { (void)m.at("z"); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
    m.find("a")->second = 10;
    for (auto& [k, x] : m) x += static_cast<int>(k.size());
    CHECK(m.at("a") == 11);
    m.begin(m.bucket("a"))->second += 0;
    CHECK(m.insert(std::pair<const char*, short>("e", short{5})).second && m.at("e") == 5);
    CHECK(m.emplace(std::piecewise_construct, std::forward_as_tuple(3, 'x'), std::forward_as_tuple(7)).second && m.at("xxx") == 7);
    CHECK(!m.emplace("xxx", 1).second);
    m.insert_or_assign("xxx", 8);
    CHECK(m.try_emplace(m.end(), "xxx", 9)->second == 8);
    CHECK(m.insert_or_assign(m.end(), "xxx", 9)->second == 9);

    // Move-only values, and keys that are only moved in.
    vibes::unordered_map<int, std::unique_ptr<int>> owners;
    owners[1] = std::make_unique<int>(5);
    owners.try_emplace(2, new int(6));
    owners.emplace(3, std::make_unique<int>(7));
    auto taken = std::move(owners);
    CHECK(*taken.at(2) == 6 && owners.empty());
    vibes::unordered_set<std::unique_ptr<int>> pointers;
    pointers.insert(std::make_unique<int>(1));
    pointers.emplace(new int(2));
    CHECK(pointers.size() == 2);

    // Looking up a string by something else must not build a string.
    vibes::unordered_set<std::string, text_hash, std::equal_to<>> words{"one", "two"};
    CHECK(words.contains(std::string_view("one")) && words.find("two") != words.end() && words.count("three") == 0);
    vibes::fast_unordered_map<std::string, int, text_hash, std::equal_to<>> counts{{"one", 1}};
    CHECK(counts.contains("one") && *counts.get(std::string_view("one")) == 1 && counts.erase(std::string_view("one")) == 1);
}

// Pointers, iterators and the order of iteration survive everything but the
// erasure of their element.
template<class T>
void stability() {
    T t;
    std::vector<typename T::iterator> its;
    std::vector<const void*> at;
    for (std::uint64_t i = 0; i < 5000; ++i) {
        its.push_back(t.insert(make<typename T::key_type>(i * 7 + 1)).first);
        at.push_back(std::addressof(*its.back()));
    }
    t.rehash(50000);
    t.rehash(0);
    for (std::size_t i = 0; i < its.size(); ++i) CHECK(std::addressof(*its[i]) == at[i]);
    std::vector<const void*> order;
    for (auto& v : t) order.push_back(std::addressof(v));
    // Erase two of three while iterating, and see each survivor once, in order.
    std::size_t i = 0, left = 0;
    for (auto it = t.begin(); it != t.end(); ++i) {
        CHECK(std::addressof(*it) == order[i]);
        if (i % 3) it = t.erase(it);
        else ++it, ++left;
    }
    CHECK(i == order.size() && t.size() == left);
    i = 0;
    for (auto& v : t) { CHECK(std::addressof(v) == order[i]); i += 3; }
    inspect::check(t);
    T other;
    const auto first = t.begin();
    other.swap(t);
    CHECK(first == other.begin() && t.empty());
    // Popping the front must not walk over the holes left behind.
    while (!other.empty()) other.erase(other.begin());
    inspect::check(other);
}

// ------------------------------------------------------ lazy iterators

template<class It> concept gives_reference = requires(It it) { [](auto&) {}(*it); };

void lazy() {
    using set = vibes::fast_unordered_set<std::uint64_t>;
    using map = vibes::fast_unordered_map<std::string, std::string>;
    static_assert(std::forward_iterator<set::iterator> && std::forward_iterator<map::iterator>);
    static_assert(std::is_same_v<decltype(*std::declval<set::iterator>()), const std::uint64_t&> && !gives_reference<map::iterator>);
    static_assert(std::forward_iterator<map::const_iterator> && std::is_same_v<set::iterator, set::const_iterator>);
    static_assert(std::is_convertible_v<map::iterator, map::const_iterator> && !std::is_convertible_v<map::const_iterator, map::iterator>);
    static_assert(std::is_same_v<decltype((*std::declval<map::iterator>()).second), std::string&>);
    static_assert(std::is_same_v<decltype((*std::declval<map::const_iterator>()).second), const std::string&>);
    static_assert(gives_reference<vibes::unordered_map<int, int>::iterator>);

    set s;
    std::vector<set::iterator> its;
    for (std::uint64_t i = 0; i < 1000; ++i) its.push_back(s.insert(i).first);
    for (std::uint64_t i = 0; i < 1000; ++i) CHECK(*its[i] == i && its[i] == s.find(i)); // Many growths later.
    for (std::uint64_t i = 0; i < 1000; i += 2) CHECK(s.erase(i) == 1);
    for (std::uint64_t i = 1; i < 1000; i += 2) {
        CHECK(*its[i] == i && its[i] == s.find(i));
        auto a = its[i], b = s.find(i);
        CHECK(++a == ++b);
    }
    // The iterators of erased keys still know their key and their place.
    const auto after = s.erase(s.find(501));
    auto stale = its[500];
    s.erase(its[501]);
    CHECK(*stale == 500 && s.size() == 499);
    CHECK(after == s.end() || s.contains(*after));

    // Erasing by key in a loop, then stepping on, visits every element.
    std::size_t seen = 0;
    const std::size_t before = s.size();
    for (auto it = s.begin(); it != s.end(); ++it, ++seen) s.erase(*it);
    CHECK(seen == before && s.empty());
    CHECK(++its[1] == s.end());

    // A remembered place can lie outside a table that has shrunk since, or hold
    // another key by now.
    for (std::uint64_t i = 0; i < 5000; ++i) s.insert(i);
    its.clear();
    for (std::uint64_t i = 0; i < 5000; ++i) its.push_back(s.find(i));
    for (std::uint64_t i = 10; i < 5000; ++i) s.erase(i);
    s.shrink_to_fit();
    for (std::uint64_t i = 0; i < 10; ++i) CHECK(its[i] == s.find(i) && ++its[i] == ++s.find(i));
    s.clear();
    s.shrink_to_fit();
    CHECK(++its[20] == s.end());
    vibes::fast_unordered_map<int, int> moving{{1, 1}, {2, 2}, {3, 3}};
    const auto third = moving.find(3), first = moving.find(1);
    moving.erase(1);
    moving[4] = 4; // Takes the place of 1.
    moving[1] = 10;
    CHECK(first->second == 10 && third->second == 3 && first->first == 1);

    map m;
    m["one"] = "1";
    const auto it = m.find("one");
    for (int i = 0; i < 100; ++i) m[std::to_string(i)] = "x";
    CHECK(it->second == "1" && (*it).first == "one");
    m["one"] = "changed";
    CHECK(it->second == "changed");
    m.erase("one");
    bool threw = false;
    try { (void)*it; } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
    m["one"] = "back";
    CHECK(it->second == "back" && m.erase(it) != it && !m.contains("one"));

    // A swapped or reassigned container is a changed one.
    set a{1, 2, 3}, b{4, 5, 6};
    const auto two = a.find(2);
    swap(a, b);
    CHECK(two != a.find(4) && *two == 2);
    auto next = two;
    CHECK(++next == a.end());
}

// What the searches return can be tested and followed, but it is no pointer: the
// element next to it in memory may not exist.
template<class P>
concept steps = requires(P p) { ++p; } || requires(P p) { p++; } || requires(P p) { --p; } || requires(P p) { p--; } ||
                requires(P p) { p += 1; } || requires(P p) { p + 1; } || requires(P p) { p - 1; } || requires(P p) { p - p; } ||
                requires(P p) { p[0]; } || requires(P p) { p < p; } || std::is_convertible_v<P, const void*>;
static_assert(steps<const int*>); // The concept does notice pointers.
template<class P, class To>
constexpr bool only_points = !steps<P> && std::is_same_v<decltype(*std::declval<P>()), To&> && std::is_constructible_v<bool, P> &&
                             !std::is_convertible_v<P, bool> && requires(P p) { p == nullptr; p == p; };
template<class T, class To, class Q>
constexpr bool search_results = only_points<decltype(std::declval<T&>().get(std::declval<Q>())), To> && only_points<decltype(std::declval<const T&>().get(std::declval<Q>())), const To>;
template<class T, class To, class Q>
constexpr bool find_results = only_points<decltype(std::declval<T&>().find(std::declval<Q>())), To> && only_points<decltype(std::declval<const T&>().find(std::declval<Q>())), const To>;
static_assert(search_results<vibes::fast_unordered_set<int>, const int, int> && search_results<vibes::fast_unordered_map<int, long>, long, int>);
static_assert(search_results<vibes::fastfast_unordered_set<int>, const int, int> && search_results<vibes::fastfast_unordered_map<int, long>, long, int>);
static_assert(find_results<vibes::fastfast_unordered_set<int>, const int, int> && find_results<vibes::fastfast_unordered_map<int, long>, long, int>);
using seen_through = vibes::fastfast_unordered_map<std::string, int, text_hash, std::equal_to<>>;
static_assert(search_results<seen_through, int, std::string_view> && find_results<seen_through, int, std::string_view>);
static_assert(only_points<decltype(std::declval<vibes::fastfast_unordered_map<int, long>&>().try_emplace(1).first), long>);

void fastfast() {
    using set = vibes::fastfast_unordered_set<int>;
    using map = vibes::fastfast_unordered_map<std::string, std::vector<int>>;
    static_assert(!iterates<set> && !iterates<map>);
    set s{1, 2, 3, 2};
    CHECK(s.size() == 3 && !s.insert(2) && s.insert(4) && *s.get(4) == 4 && !s.get(5));
    int seen = 0;
    s.for_each([&](int) { return ++seen < 2; });
    CHECK(seen == 2 && s.find(4) == s.get(4) && !s.find(99));
    CHECK(erase_if(s, [](int k) { return k % 2; }) == 2 && s == set({4, 2}));
    map m;
    m["a"].push_back(1);
    m.try_emplace("a").first->push_back(2);
    CHECK(m.get("a")->size() == 2 && !m.get("b") && m.at("a")[1] == 2);
    m.for_each([](const std::string&, std::vector<int>& v) { v.clear(); });
    CHECK(m.at("a").empty());
    CHECK(erase_if(m, [](const std::string&, std::vector<int>& v) { return v.empty(); }) == 1 && m.empty());

    // Arguments may point into the table that is about to grow.
    vibes::fastfast_unordered_map<std::string, std::string> self;
    const std::string start = "a value too long to be stored inside the string";
    self["0"] = start;
    for (int i = 1; i < 500; ++i) {
        const std::string& last = *self.get(std::to_string(i - 1));
        CHECK(self.insert_or_assign(std::to_string(i), last));
    }
    for (int i = 0; i < 500; ++i) CHECK(self.at(std::to_string(i)) == start);
    vibes::fastfast_unordered_map<int, std::string> lines;
    lines[0] = start;
    for (int i = 1; i < 500; ++i) lines.insert_or_assign(i, *lines.get(i - 1));
    for (int i = 0; i < 500; ++i) CHECK(lines.at(i) == start);
}

// The parts of the standard's interface that make sense without fixed places.
// It runs on the standard's containers too, so that the test itself is right.
template<template<class...> class Set, template<class...> class Map>
void like_std() {
    using set = Set<int>;
    using map = Map<std::string, int>;
    using hash = std::hash<int>;
    using equal = std::equal_to<int>;
    const std::allocator<int> alloc;
    const std::vector<int> v{3, 1, 4, 1, 5};
    const set want{1, 3, 4, 5};
    CHECK(set(v.begin(), v.end()) == want && set(v.begin(), v.end(), 100) == want && set(v.begin(), v.end(), 1, hash(), equal(), alloc) == want);
    CHECK(set(v.begin(), v.end(), 1, alloc) == want && set(v.begin(), v.end(), 1, hash(), alloc) == want);
    CHECK(set({1, 3, 4, 5}, 100) == want && set({1, 3, 4, 5}, 1, hash(), equal(), alloc) == want);
    CHECK(set({1, 3, 4, 5}, 1, alloc) == want && set({1, 3, 4, 5}, 1, hash(), alloc) == want);
    CHECK(set(10, alloc).empty() && set(10, hash(), alloc).empty() && set(want, alloc) == want);
    set from = want;
    CHECK(set(std::move(from), alloc) == want);

    set s;
    CHECK((s.bucket_count() >= 1 || std::is_same_v<set, std::unordered_set<int>>) && s.load_factor() == 0); // The one of libc++ has none yet.
    s = {7, 8, 7};
    s.insert({8, 9});
    s.max_load_factor(1);
    CHECK(s == set({7, 8, 9}) && s.max_load_factor() == 1 && s.max_bucket_count() > 1000);
    s.rehash(1000);
    CHECK(s.bucket_count() >= 1000 && s.load_factor() <= 0.003f);
    s.rehash(0);
    CHECK(s.bucket_count() < 100 || std::is_same_v<set, std::unordered_set<int>>); // The one of MSVC never shrinks.
    CHECK(s.load_factor() > 0 && s == set({7, 8, 9}));
    for (int i = 0; i < 100000; ++i) s.insert(i);
    CHECK(s.load_factor() > 0.2f && s.load_factor() <= 1 && s.bucket_count() >= s.size());

    map m;
    m.insert({"a", 1});
    m.insert({{"b", 2}, {"a", 3}});
    m.insert(std::pair<const char*, short>("c", short{3}));
    m.insert(std::pair<std::string, int>("d", 4));
    std::pair<std::string, int> pair("e", 5);
    m.insert(pair);
    m.emplace(pair);
    m.emplace("f", 6);
    CHECK(m == map({{"a", 1}, {"b", 2}, {"c", 3}, {"d", 4}, {"e", 5}, {"f", 6}}) && pair.first == "e");
    m = {{"z", 26}};
    CHECK(m.size() == 1 && m.at("z") == 26);

    // Values that can only be moved, in a pair that isn't quite the value_type.
    Map<int, std::unique_ptr<int>> owners;
    owners.insert(std::pair<int, std::unique_ptr<int>>(1, new int(5)));
    owners.insert(std::make_pair(short{2}, std::make_unique<int>(6)));
    CHECK(*owners.at(1) == 5 && *owners.at(2) == 6);
}
template<template<class...> class Set, template<class...> class Map>
void like_std_with_iterators() {
    using map = Map<std::string, int>;
    static_assert(std::is_same_v<decltype(*std::declval<typename map::iterator>()), typename map::reference>);
    Set<int> s{1, 2, 3};
    const auto [lo, hi] = s.equal_range(2);
    CHECK(std::distance(lo, hi) == 1 && *lo == 2);
    CHECK(s.equal_range(9).first == s.end() && s.equal_range(9).second == s.end());
    CHECK(*s.insert(s.end(), 20) == 20 && *s.emplace_hint(s.begin(), 21) == 21 && s.size() == 5);
    CHECK(*s.insert(s.begin(), 20) == 20 && s.size() == 5);

    map m{{"a", 1}};
    const typename map::value_type b("b", 2);
    CHECK(m.insert(m.end(), b)->second == 2 && m.insert(m.end(), {"a", 5})->second == 1);
    CHECK(m.insert(m.end(), std::pair<const char*, short>("c", short{3}))->first == "c");
    CHECK(m.insert(std::pair<const char*, short>("c", short{4})).first->second == 3);
    CHECK(m.emplace_hint(m.end(), "d", 4)->second == 4);
    std::string e = "e";
    CHECK(m.try_emplace(m.end(), "a", 9)->second == 1 && m.try_emplace(m.end(), std::move(e), 5)->first == "e");
    CHECK(m.insert_or_assign(m.end(), "a", 9)->second == 9 && m.size() == 5);
    const std::string a = "a";
    CHECK(m.insert_or_assign(m.end(), a, 10)->second == 10 && m.try_emplace(m.end(), a, 11)->second == 10);
    CHECK(std::as_const(m).equal_range("a").first->second == 10);
}

// ---------------------------------------------------------- allocators

struct ledger { long blocks = 0, objects = 0, fuse = -1; };
template<class T, bool Propagate>
struct counting {
    using value_type = T;
    using propagate_on_container_copy_assignment = std::bool_constant<Propagate>;
    using propagate_on_container_move_assignment = std::bool_constant<Propagate>;
    using propagate_on_container_swap = std::bool_constant<Propagate>;
    ledger* book;
    explicit counting(ledger& b) : book(&b) {}
    template<class U> counting(const counting<U, Propagate>& o) : book(o.book) {}
    template<class U> struct rebind { using other = counting<U, Propagate>; };
    T* allocate(std::size_t n) {
        if (book->fuse >= 0 && book->fuse-- == 0) throw std::bad_alloc();
        ++book->blocks;
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) { --book->blocks; std::allocator<T>().deallocate(p, n); }
    template<class U, class... A> void construct(U* p, A&&... a) { ::new (static_cast<void*>(p)) U(std::forward<A>(a)...); ++book->objects; }
    template<class U> void destroy(U* p) { p->~U(); --book->objects; }
    template<class U> friend bool operator==(const counting& a, const counting<U, Propagate>& b) { return a.book == b.book; }
};

template<template<class> class Make, bool Propagate>
void allocators() {
    ledger one, two;
    {
        using T = Make<counting<int, Propagate>>;
        const typename T::hasher h;
        const typename T::key_equal e;
        T a(0, h, e, typename T::allocator_type(one)), b(0, h, e, typename T::allocator_type(two));
        for (int i = 0; i < 300; ++i) a[make<typename T::key_type>(static_cast<std::uint64_t>(i))] = "value";
        b = a;
        CHECK(b == a && a.size() > 290);
        b[make<typename T::key_type>(1000)] = "more";
        a = std::move(b);
        CHECK(a.size() > 290 && a.contains(make<typename T::key_type>(1000)));
        inspect::check(a);
        inspect::check(b);
        b = a;
        T c(a);
        c.clear();
        CHECK(c.get_allocator() == a.get_allocator());
        T d(a, b.get_allocator());
        CHECK(d == a && d.get_allocator() == b.get_allocator());
        const T e1(std::move(d), a.get_allocator()), e2(T(a), a.get_allocator());
        CHECK(e1 == a && e2 == a && e1.get_allocator() == a.get_allocator());
        inspect::check(e1);
        if constexpr (Propagate) swap(a, b);
        a.clear();
    }
    CHECK(one.blocks == 0 && two.blocks == 0 && one.objects == 0 && two.objects == 0);
}
template<class A, class K> using rebound = typename std::allocator_traits<A>::template rebind_alloc<K>;
template<class A> using stable_ints = vibes::unordered_map<int, std::string, std::hash<int>, std::equal_to<int>, rebound<A, std::pair<const int, std::string>>>;
template<class A> using stable_text = vibes::unordered_map<std::string, std::string, std::hash<std::string>, std::equal_to<std::string>, rebound<A, std::pair<const std::string, std::string>>>;
template<class A> using fast_ints = vibes::fast_unordered_map<int, std::string, std::hash<int>, std::equal_to<int>, rebound<A, std::pair<const int, std::string>>>;
template<class A> using fast_text = vibes::fastfast_unordered_map<std::string, std::string, std::hash<std::string>, std::equal_to<std::string>, rebound<A, std::pair<const std::string, std::string>>>;

// Exercise all four positions of a 16-byte allocation within a cache line.
template<class T>
struct shifted {
    using value_type = T;
    std::size_t offset;
    explicit shifted(std::size_t n) : offset(n) {}
    template<class U> shifted(const shifted<U>& o) noexcept : offset(o.offset) {}
    friend bool operator==(const shifted&, const shifted&) = default;

    static constexpr std::align_val_t align{std::max<std::size_t>(64, alignof(T))};
    std::size_t prefix() const noexcept { return alignof(T) > 16 ? static_cast<std::size_t>(align) : offset; }
    T* allocate(std::size_t n) {
        auto* p = static_cast<std::byte*>(::operator new(prefix() + n * sizeof(T), align)) + prefix();
        ::new (p - sizeof(n)) std::size_t(n);
        return reinterpret_cast<T*>(p);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        auto* start = reinterpret_cast<std::byte*>(p) - prefix();
        CHECK(reinterpret_cast<std::uintptr_t>(start) % 64 == 0);
        CHECK(*reinterpret_cast<std::size_t*>(start + prefix() - sizeof(n)) == n);
        ::operator delete(start, align);
    }
};

struct alignas(64) in_line { int i; friend bool operator==(const in_line&, const in_line&) = default; };

template<class V, class Hash = std::hash<int>> void segment_alignment() {
    using A = shifted<std::pair<const int, V>>;
    using C = vibes::fast_unordered_map<int, V, Hash, std::equal_to<int>, A>;
    for (std::size_t offset : {16u, 32u, 48u, 64u}) {
        C a{A(offset)}, b{A(16 + offset % 64)};
        for (int i = 0; i != 100; ++i) {
            a[i] = V{i};
            CHECK(reinterpret_cast<std::uintptr_t>(&a.at(i)) % alignof(V) == 0);
            if (i == 0 || i == 3 || i == 7 || i == 14 || i == 99) {
                C c(a, b.get_allocator());
                b = a;
                CHECK(a == b && a == c);
                inspect::check(b);
                inspect::check(c);
            }
        }
    }
}

struct alignas(128) wide { std::uint64_t v; friend bool operator==(const wide&, const wide&) = default; };
struct wide_hash { std::size_t operator()(const wide& w) const noexcept { return w.v; } };

void alignment() {
    segment_alignment<int>();
    segment_alignment<in_line>();
    segment_alignment<int, high_bits_only>();
    segment_alignment<in_line, high_bits_only>();
    vibes::fast_unordered_map<int, in_line, high_bits_only> large;
    for (int i = 0; i != 257; ++i) large[i] = {i};
    auto copy = large;
    copy.rehash(4096);
    CHECK(large == copy);
    for (int i = 0; i != 257; ++i)
        CHECK(reinterpret_cast<std::uintptr_t>(&copy.at(i)) % alignof(in_line) == 0);
    inspect::check(large);
    inspect::check(copy);
    vibes::unordered_set<wide, wide_hash> a;
    vibes::fast_unordered_set<wide, wide_hash> b;
    vibes::fastfast_unordered_map<std::uint64_t, wide> c;
    for (std::uint64_t i = 0; i < 500; ++i) { a.insert({i}); b.insert({i}); c[i] = {i}; }
    for (std::uint64_t i = 0; i < 500; ++i) {
        CHECK(reinterpret_cast<std::uintptr_t>(&*a.find({i})) % 128 == 0 && a.find({i})->v == i);
        CHECK(reinterpret_cast<std::uintptr_t>(&*b.get({i})) % 128 == 0);
        CHECK(reinterpret_cast<std::uintptr_t>(&*c.get(i)) % 128 == 0 && c.get(i)->v == i);
    }
    std::pmr::monotonic_buffer_resource pool;
    vibes::unordered_set<int, std::hash<int>, std::equal_to<int>, std::pmr::polymorphic_allocator<int>> p(&pool);
    for (int i = 0; i < 1000; ++i) p.insert(i);
    CHECK(p.size() == 1000);
}

// ---------------------------------------------------------- exceptions

// Fails at every possible point in turn. A stable container must be as it was.
// A fast one must be usable, and nothing may leak.
template<class T>
void exceptions() {
    using K = typename T::key_type;
    std::vector<K> keys;
    for (std::uint64_t i = 0; i < 40; ++i) keys.push_back(make<K>(i));
    const long outside = tracked::alive;
    for (long* fuse : {&tracked::fuse, &tracked_hash::fuse}) {
        for (long at = 0; at < 250; ++at) {
            {
                T t;
                *fuse = at;
                std::size_t n = 0;
                try {
                    for (const K& k : keys) { t.try_emplace(k, std::uint64_t{5}); ++n; }
                    T copy(t);
                    CHECK(copy.size() == t.size());
                } catch (const std::runtime_error&) {}
                *fuse = -1;
                inspect::check(t);
                if constexpr (is_stable<T>) {
                    CHECK(t.size() == n);
                    for (std::size_t i = 0; i < n; ++i) CHECK(t.contains(keys[i]));
                }
                for (const K& k : keys) t[k] = tracked(6);
                CHECK(t.size() == keys.size());
                inspect::check(t);
            }
            CHECK(tracked::alive == outside);
        }
    }
}

// Up to four strings live in one block without a table. The fifth brings the table.
void few_without_table() {
    using A = counting<std::pair<const std::string, int>, true>;
    using map = vibes::unordered_map<std::string, int, std::hash<std::string>, std::equal_to<std::string>, A>;
    ledger book;
    {
        map m(A{book});
        std::vector<std::pair<const std::string, int>*> at;
        for (int i = 0; i < 4; ++i) {
            const auto [it, added] = m.emplace(std::piecewise_construct, std::forward_as_tuple("key " + std::to_string(i)), std::forward_as_tuple(i));
            CHECK(added && book.blocks == 1 && m.bucket_count() == 4);
            at.push_back(std::addressof(*it));
            if (i < 3) CHECK(!m.emplace(std::piecewise_construct, std::forward_as_tuple("key " + std::to_string(i)), std::forward_as_tuple(9)).second); // In a full block it would need another one.
            CHECK(!m.try_emplace("key " + std::to_string(i), 9).second);
            inspect::check(m);
        }
        const map copy = m;
        CHECK(copy == m && book.blocks == 2);
        std::size_t in_buckets = 0;
        for (std::size_t b = 0; b < m.bucket_count(); ++b) in_buckets += m.bucket_size(b);
        CHECK(in_buckets == 4 && m.load_factor() == 1.0f);

        CHECK(m.erase("key 1") == 1 && m.erase("key 1") == 0 && !m.contains("key 1") && m.size() == 3);
        CHECK(m.erase(m.find("key 0")) != m.end() && m.count("key 0") == 0 && m.size() == 2);
        inspect::check(m);
        for (int i = 4; i < 7; ++i) { m["key " + std::to_string(i)] = i; inspect::check(m); }
        CHECK(book.blocks == 4 && m.size() == 5 && m.bucket_count() > 4);
        CHECK(std::addressof(*m.find("key 2")) == at[2] && std::addressof(*m.find("key 3")) == at[3]);
        for (const int i : {2, 3, 4, 5, 6}) CHECK(m.at("key " + std::to_string(i)) == i);

        map moved = std::move(m);
        CHECK(moved.size() == 5 && m.empty() && m.begin() == m.end());
        m = copy;
        m.clear();
        CHECK(m.empty() && !m.contains("key 0") && m.insert({"key 0", 1}).second && m.size() == 1);
        m.swap(moved);
        CHECK(m.size() == 5 && moved.size() == 1 && moved.contains("key 0"));
        m.reserve(100);
        inspect::check(m);
        inspect::check(moved);
    }
    CHECK(book.blocks == 0 && book.objects == 0);
}

// Grows from no table to one and goes back to a few elements.
template<class Map>
void hashes_come_first(int most) {
    using key = typename Map::key_type;
    Map m;
    for (int i = 0; i < most; ++i) {
        const key k(i);
        CHECK(!m.contains(k) && m.find(k) == m.end() && m.erase(k) == 0);
        if (i % 4 == 0) CHECK(m.try_emplace(k, i).second);
        else if (i % 4 == 1) CHECK(m.insert({k, i}).second);
        else if (i % 4 == 2) CHECK(m.emplace(std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(i)).second);
        else m[k] = i;
        inspect::check(m);
        CHECK(!m.try_emplace(k, -1).second && m.size() == static_cast<std::size_t>(i + 1));
        for (int j = 0; j <= i; ++j) CHECK(m.at(key(j)) == j && m.count(key(j)) == 1);
    }
    const Map copy = m;
    CHECK(copy == m);
    for (int i = 0; i < most; ++i) {
        CHECK(m.erase(key(i)) == 1 && !m.contains(key(i)) && m.erase(key(i)) == 0);
        inspect::check(m);
        for (int j = i + 1; j < most; ++j) CHECK(m.at(key(j)) == j);
    }
    CHECK(m.empty() && copy.size() == static_cast<std::size_t>(most));
}
struct any_equal {
    template<class T>
    bool operator()(const T&, const T&) const { return true; }
};
struct id_hash {
    std::size_t operator()(const alike& k) const noexcept { return std::hash<int>()(k.id); }
};

void failed_allocations() {
    using A = counting<std::pair<const int, int>, true>;
    for (long at = 0; at < 30; ++at) {
        ledger book;
        {
            vibes::unordered_map<int, int, std::hash<int>, std::equal_to<int>, A> t(A{book});
            vibes::fast_unordered_map<int, int, std::hash<int>, std::equal_to<int>, A> f(A{book});
            book.fuse = at;
            std::size_t n = 0, nf = 0;
            try { for (int i = 0; i < 1000; ++i) { t[i] = i; ++n; } } catch (const std::bad_alloc&) {}
            book.fuse = at;
            try { for (int i = 0; i < 1000; ++i) { f[i] = i; ++nf; } } catch (const std::bad_alloc&) {}
            book.fuse = -1;
            CHECK(t.size() == n && f.size() == nf);
            inspect::check(t);
            inspect::check(f);
        }
        CHECK(book.blocks == 0 && book.objects == 0);
    }
}

// All keys go to the last of many segments, so that making room takes several splits, and each moves them all.
struct crowded_hash {
    using is_avalanching = void;
    std::size_t operator()(int k) const noexcept {
        const std::uint64_t h = static_cast<std::uint64_t>(k) * 0x9e3779b97f4a7c15ull;
        return h >> 40 | std::uint64_t{0xff000000} | h << 32;
    }
};
// Has a construct, so that the elements are outside the table.
template<class T>
struct with_construct : std::allocator<T> {
    with_construct() = default;
    template<class U> with_construct(const with_construct<U>&) {}
    template<class U> struct rebind { using other = with_construct<U>; };
    template<class U, class... A> void construct(U* p, A&&... a) { ::new (static_cast<void*>(p)) U(std::forward<A>(a)...); }
};
// Has no construct and destroy, so that the elements sit in the table.
template<class T>
struct limited {
    using value_type = T;
    ledger* book;
    explicit limited(ledger& b) : book(&b) {}
    template<class U> limited(const limited<U>& o) : book(o.book) {}
    T* allocate(std::size_t n) {
        if (book->fuse >= 0 && book->fuse-- == 0) throw std::bad_alloc();
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) { std::allocator<T>().deallocate(p, n); }
    template<class U> friend bool operator==(const limited& a, const limited<U>& b) { return a.book == b.book; }
};
// An iterator must still work if the table has grown a little when the memory runs out.
void failed_splits() {
    using A = limited<std::pair<const int, int>>;
    int failures = 0;
    for (long at = 0; at < 12; ++at) for (int n = 50; n < 700; n += 13) {
        ledger book;
        vibes::fast_unordered_map<int, int, crowded_hash, std::equal_to<int>, A> t(A{book});
        for (int i = 0; i < n; ++i) t[i] = i;
        std::vector<decltype(t.begin())> all;
        for (int i = 0; i < n; ++i) all.push_back(t.find(i));
        book.fuse = at;
        try { for (int i = n; i < n + 20; ++i) t[i] = i; } catch (const std::bad_alloc&) { ++failures; }
        book.fuse = -1;
        inspect::check(t);
        for (int i = 0; i < n; ++i) t[i] = -i;
        for (int i = 0; i < n; ++i) CHECK((*all[static_cast<std::size_t>(i)]).first == i && (*all[static_cast<std::size_t>(i)]).second == -i);
    }
    CHECK(failures > 0);
}

// Erases the first element until none is left, and sometimes adds some. This must not search the empty start again
// each time. With 200,000 elements, that would take 1000 times as long as this may.
template<class T>
void first_goes_first(int n) {
    T t;
    for (int i = 0; i < n; ++i) t.insert(i);
    std::mt19937_64 rng(3);
    std::vector<char> there(static_cast<std::size_t>(n), 1);
    for (std::size_t left = there.size(); left; --left) {
        const int k = *t.begin();
        CHECK(there[static_cast<std::size_t>(k)]);
        there[static_cast<std::size_t>(k)] = 0;
        t.erase(t.begin());
        if (rng() % 4 == 0) {
            const auto again = static_cast<std::size_t>(rng() % there.size());
            if (!there[again]) {
                CHECK(t.insert(static_cast<int>(again)).second);
                there[again] = 1;
                ++left;
            }
        }
        if (left % 4096 == 0) {
            const T copy = t;
            CHECK(copy.size() == left - 1 && (copy.empty() || there[static_cast<std::size_t>(*copy.begin())]));
        }
    }
    CHECK(t.empty() && t.begin() == t.end());
}

// Sizes that no memory can hold, up to those that would overflow.
template<class T>
void impossible_sizes() {
    const auto throws = [](auto f) {
        try { f(); } catch (const std::length_error&) { return true; }
        return false;
    };
    T t;
    for (const int x : {1, 2, 3}) {
        if constexpr (has_mapped<T>) t.try_emplace(static_cast<typename T::key_type>(x));
        else t.insert(x);
    }
    for (const std::size_t n : {std::numeric_limits<std::size_t>::max(), std::numeric_limits<std::size_t>::max() / 2, t.max_size() + 1}) {
        CHECK(throws([&] { t.reserve(n); }));
        CHECK(throws([&] { t.rehash(n); }));
        CHECK(throws([&] { T other(n); }));
    }
    CHECK(t.size() == 3 && t.contains(2));
    inspect::check(t);
}

// The standard keeps local iterators valid as long as an insertion leaves
// size() <= max_load_factor() * bucket_count(). Ours survive even longer, also
// when erasures force a rebuild or make the table grow below that size.
template<class K, class H, class E>
void local_iterators(std::size_t largest = 3000) {
    using set = vibes::unordered_set<K, H, E>;
    std::mt19937_64 rng(5);
    const auto fresh = [&](const set& s) {
        for (;;) if (K k = make<K>(rng() >> 1); !s.contains(k)) return k;
    };
    int rebuilt = 0, grown_early = 0;
    for (const std::size_t buckets : {1, 3, 7, 15, 20, 100, 700, 3000}) {
        if (buckets > largest) break;
        for (const bool churn : {false, true}) {
            set s;
            s.rehash(buckets);
            const std::size_t count = s.bucket_count();
            CHECK(count >= buckets && s.max_load_factor() == 1.0f);
            while (s.size() < (count + 1) / 2) s.insert(fresh(s));

            struct saved { typename set::const_local_iterator at, end; std::vector<const K*> rest; };
            std::vector<saved> all;
            std::unordered_set<const K*> kept;
            for (std::size_t b = 0; b < count; ++b) {
                std::vector<const K*> in;
                for (auto it = s.cbegin(b); it != s.cend(b); ++it) in.push_back(std::addressof(*it));
                CHECK(in.size() == s.bucket_size(b));
                kept.insert(in.begin(), in.end());
                auto it = s.cbegin(b);
                for (std::size_t i = 0; i < in.size(); ++i, ++it) all.push_back({it, s.cend(b), {in.begin() + static_cast<std::ptrdiff_t>(i), in.end()}});
            }
            CHECK(kept.size() == s.size());
            const auto check = [&] {
                for (const saved& v : all) {
                    std::size_t found = 0;
                    std::set<const K*> seen;
                    for (auto it = v.at; it != v.end; ++it) {
                        CHECK(seen.insert(std::addressof(*it)).second);
                        if (found < v.rest.size() && v.rest[found] == std::addressof(*it)) ++found;
                        else CHECK(!kept.count(std::addressof(*it))); // Added since then.
                    }
                    CHECK(found == v.rest.size());
                }
            };

            if (!churn) {
                while (s.size() < count) s.insert(fresh(s));
                CHECK(s.bucket_count() == count && s.load_factor() == 1.0f);
                check();
                s.insert(fresh(s));
                CHECK(s.bucket_count() > count && s.load_factor() <= 1.0f);
                check();
                continue;
            }
            // Erase and insert others, first at a low size and then near the limit.
            for (const std::size_t most : {count * 5 / 8, count}) {
                std::vector<K> others;
                for (const K& k : s) if (!kept.count(std::addressof(k))) others.push_back(k);
                for (std::size_t step = 0; step < 6 * count; ++step) {
                    if (s.size() >= most && !others.empty()) {
                        const std::size_t i = rng() % others.size();
                        CHECK(s.erase(others[i]) == 1);
                        others[i] = others.back();
                        others.pop_back();
                    }
                    if (s.size() >= most) break;
                    others.push_back(fresh(s));
                    const std::size_t limit = inspect::limit(s), before = s.bucket_count();
                    s.insert(others.back());
                    CHECK(s.size() <= count);
                    if (s.bucket_count() != before) { ++grown_early; check(); }
                    else if (inspect::limit(s) > limit) { if (rebuilt++ % 8 == 0) check(); }
                }
                check();
            }
        }
    }
    CHECK(rebuilt > 0 && grown_early > 0); // Otherwise this tested too little.

    set s;
    CHECK(s.bucket_count() >= 1 && s.load_factor() == 0 && s.begin(0) == s.end(0) && s.bucket_size(0) == 0);
    s.reserve(1000);
    const std::size_t count = s.bucket_count();
    while (s.size() < 1000) s.insert(fresh(s));
    CHECK(count >= 1000 && s.bucket_count() == count);
}
// Too large to sit in the table.
struct roomy {
    int number;
    char more[300]{};
    roomy(int n) : number(n) {}
    operator int() const noexcept { return number; }
};

// Strings of every length, with any characters. The tables hash them in their own way.
template<class Map>
void texts() {
    using key = typename Map::key_type;
    using letter = typename key::value_type;
    std::vector<std::basic_string<letter>> words;
    for (std::size_t n = 0; n < 200; ++n) {
        words.emplace_back(n, letter(0));
        if (!n) continue;
        for (const std::size_t i : {std::size_t{0}, n / 2, n - 1})
            for (const int c : {1, 200}) {
                words.push_back(words[words.size() - 1]);
                std::fill(words.back().begin(), words.back().end(), letter(0));
                words.back()[i] = static_cast<letter>(c);
            }
    }
    std::sort(words.begin(), words.end());
    words.erase(std::unique(words.begin(), words.end()), words.end());
    std::shuffle(words.begin(), words.end(), std::mt19937(7));
    for (const std::size_t most : {std::size_t{1}, std::size_t{4}, std::size_t{5}, std::size_t{16}, std::size_t{17}, words.size() / 2}) {
        Map m;
        for (std::size_t i = 0; i < most; ++i) CHECK(m.try_emplace(key(words[i]), static_cast<int>(i)).second);
        for (std::size_t i = 0; i < words.size(); ++i) {
            // Copies of exactly the right size, so that sanitizers see a read past the end.
            const std::vector<letter> copy(words[i].begin(), words[i].end());
            const key k(copy.data(), copy.size());
            CHECK(m.contains(k) == (i < most));
            if (i >= most) continue;
            CHECK(m.at(k) == static_cast<int>(i) && !m.try_emplace(k, -1).second);
            if constexpr (requires { m.find(k)->first; }) CHECK(m.find(k)->first == k && m.find(k)->second == static_cast<int>(i));
        }
        for (std::size_t i = 0; i < words.size(); ++i) CHECK(m.erase(key(words[i])) == (i < most));
        CHECK(m.empty());
    }
}

// Its own data() and size() say nothing about the text that it converts to.
struct named {
    std::string name;
    int number;
    operator std::string_view() const noexcept { return name; }
    const int* data() const noexcept { return &number; }
    std::size_t size() const noexcept { return 1; }
    friend bool operator==(const named& a, const named& b) noexcept { return a.name == b.name; }
};

// == of containers with the same elements in another order, or with one that differs in its key or value.
template<class Map>
void compared() {
    using key = typename Map::key_type;
    const auto text = [](int i) { return std::string(static_cast<std::size_t>(i * 7 % 150), 'k') + std::to_string(i); };
    const auto make = [&](int i) { if constexpr (std::is_arithmetic_v<key>) return static_cast<key>(i); else return key(text(i)); };
    for (int n = 0; n < 40; ++n) {
        Map a, b, erased;
        for (int i = 0; i < n; ++i) a.emplace(make(i), i);
        for (int i = n; i-- > 0;) b.emplace(make(i), i);
        for (int i = -1; i < n; ++i) erased.emplace(i < 0 ? make(1000) : make(i), i);
        CHECK(!(a == erased) && !(erased == a));
        erased.erase(make(1000));
        CHECK(a == b && b == a && a == a && a == erased && erased == a);
        for (int i = 0; i < n; ++i) {
            b.at(make(i)) = -1;
            CHECK(!(a == b) && !(b == a));
            b.erase(make(i));
            b.emplace(make(i + 100), i);
            CHECK(!(a == b) && !(b == a));
            b.erase(make(i + 100));
            b.emplace(make(i), i);
            CHECK(a == b && b == a);
        }
    }
}
// Keys that the program calls equal still have to be equal with ==, as in std.
template<template<class, class, class> class Set>
void compared_with_own_equal() {
    struct hash { std::size_t operator()(const std::string& s) const { return s.size(); } };
    struct equal { bool operator()(const std::string& a, const std::string& b) const { return a.size() == b.size(); } };
    for (std::size_t n = 1; n < 30; ++n) {
        Set<std::string, hash, equal> a, b, c;
        for (std::size_t i = 0; i < n; ++i) a.insert(std::string(i, 'a')), b.insert(std::string(i, 'a')), c.insert(std::string(i, i + 1 == n ? 'b' : 'a'));
        CHECK(a == b && (a == c) == (n == 1));
    }
}

// Keys that can be made from anything, and so also from any helper that is passed to them by mistake.
struct any_number {
    long value = 0;
    any_number() = default;
    template<class T> requires (!std::is_same_v<std::remove_cvref_t<T>, any_number>)
    any_number(const T& from) { if constexpr (std::is_convertible_v<T, long>) value = static_cast<long>(from); else value = -1; }
};
template<template<class, class, class> class Set, class Key>
void made_from_anything() {
    static constexpr auto number = [](const Key& k) { if constexpr (std::is_same_v<Key, std::any>) return std::any_cast<int>(k); else return static_cast<int>(k.value); };
    struct hash { std::size_t operator()(const Key& k) const { return std::hash<int>()(number(k)); } };
    struct equal { bool operator()(const Key& a, const Key& b) const { return number(a) == number(b); } };
    Set<Key, hash, equal> s;
    for (int i = 0; i < 40; ++i) {
        const auto [it, added] = s.insert(Key(i));
        CHECK(added && number(*it) == i);
        const auto again = s.emplace(Key(i));
        CHECK(!again.second && number(*again.first) == i);
    }
    const auto kept = s.find(Key(1));
    for (int i = 0; i < 40; i += 3) {
        const auto it = s.find(Key(i));
        CHECK(it != s.end() && number(*it) == i);
        s.erase(it);
        CHECK(!s.contains(Key(i)) && number(*kept) == 1);
    }
    CHECK(s.size() == 26);
}

// An iterator that has waited for a while goes on to the same element as one from a new search, and a loop sees
// every element once, whatever the gaps between them.
template<class M, class MakeKey>
void waiting_iterators(MakeKey key) {
    std::mt19937_64 rng(11);
    for (const int most : {3, 40, 700, 9000}) {
        M m;
        std::map<typename M::key_type, int> model;
        for (int round = 0; round < 300; ++round) {
            const auto k = key(static_cast<int>(rng() % static_cast<unsigned>(most)));
            m.try_emplace(k, 1), model.try_emplace(k);
            const auto waits = m.find(k);
            for (int changes = static_cast<int>(rng() % 6); changes--;) {
                const auto other = key(static_cast<int>(rng() % static_cast<unsigned>(most)));
                if (other == k) continue;
                if (rng() % 3) m.try_emplace(other, 1), model.try_emplace(other);
                else m.erase(other), model.erase(other);
            }
            auto a = waits, b = m.find(k);
            CHECK(a == b && a.key() == k && (*a).first == k && a->first == k);
            CHECK(++a == ++b && (a == m.end() || (a.key() == b.key() && (*a).first == b->first)));
            if (round % 50 == 0) for (int i = 0; i < most / 8; ++i) {
                const auto more = key(static_cast<int>(rng() % static_cast<unsigned>(most)));
                m.try_emplace(more, 1), model.try_emplace(more);
            }
        }
        std::size_t seen = 0;
        for (const auto& e : m) seen += model.erase(e.first);
        CHECK(seen == m.size() && model.empty());
    }
}

// An assignment can leave an iterator with a number that leads to its element in another way than a new search does.
// It must still meet the iterators from new searches.
void iterators_after_assignment() {
    using map = vibes::fast_unordered_map<int, int>;
    map b;
    for (int n = 1; n < 6000; ++n) {
        const std::size_t room = b.capacity();
        b[n] = n;
        if (b.capacity() == room) continue; // Now some parts of a larger table have just split, and others not yet.
        map a;
        a.reserve(static_cast<std::size_t>(n) * 11 / 10);
        for (int i = 1; i <= n; ++i) a[i] = i;
        std::vector<map::iterator> held;
        for (int i = 1; i <= n; ++i) held.push_back(a.find(i));
        a = b;
        for (auto& it : held) {
            CHECK(it == a.find(it.key()));
            ++it;
            for (int steps = 0; steps < 3 && it != a.end(); ++steps, ++it) CHECK(it == a.find(it.key()));
        }
    }
}

// Loops over tables of every small size with holes at the start, in the middle and at the end, which
// is where a loop has to look further than the next cell. The table then changes during the loop.
template<class Set, class MakeKey>
void loops_over_holes(MakeKey key) {
    using K = typename Set::key_type;
    for (int n = 0; n <= 70; ++n)
        for (int from = 0; from <= n; from += 1 + n / 7)
            for (int to = from; to <= n; to += 1 + n / 7) {
                Set s;
                for (int i = 0; i < n; ++i) s.insert(key(i));
                std::vector<K> order;
                s.for_each([&](const K& k) { order.push_back(k); });
                for (int i = from; i < to; ++i) s.erase(order[static_cast<std::size_t>(i)]);
                order.erase(order.begin() + from, order.begin() + to);
                std::vector<K> seen;
                for (const K& k : s) seen.push_back(k);
                CHECK(seen == order);
                // Every step after an erasure.
                seen.clear();
                for (auto it = s.begin(); it != s.end(); ++it) {
                    seen.push_back(*it);
                    s.erase(seen.back());
                    CHECK(*it == seen.back()); // The iterator's own copy.
                }
                CHECK(seen == order && s.empty() && s.begin() == s.end());
            }
}

// The iterators of a set refer to its keys, for longer than the iterator lives.
template<class Key>
void references_from_set_iterators() {
    using set = vibes::fast_unordered_set<Key>;
    set s;
    for (int i = 0; i < 500; ++i) s.insert(make<Key>(i));
    for (int i = 0; i < 500; ++i) {
        const Key& key = *s.find(make<Key>(i));
        CHECK(std::addressof(key) == s.get(make<Key>(i)).operator->() && std::addressof(key) == s.find(key).operator->());
    }
    // An old iterator refers to its element again.
    const auto old = s.find(make<Key>(7));
    for (int i = 500; i < 2000; ++i) s.insert(make<Key>(i));
    CHECK(std::addressof(*old) == s.get(make<Key>(7)).operator->());
    s.erase(make<Key>(3));
    CHECK(std::addressof(*old) == s.get(make<Key>(7)).operator->());
    // Without the element, it still knows the key.
    s.erase(*old);
    CHECK(*old == make<Key>(7) && !s.contains(*old) && s.insert(*old).second && !s.insert(*old).second);
    set other;
    for (const Key& k : s) other.insert(k);
    CHECK(other == s && std::vector<Key>(s.begin(), s.end()).size() == s.size());
    while (!s.empty()) s.erase(*s.begin());
}

// The iterators of a map refer to its elements, and still survive changes.
template<class Mapped>
void references_from_iterators() {
    using map = vibes::fast_unordered_map<std::string, Mapped>;
    const auto name = [](int i) { return std::string(static_cast<std::size_t>(i % 3 * 12), 'k') + std::to_string(i); };
    map m;
    for (int i = 0; i < 500; ++i) m.try_emplace(name(i), i);
    for (auto [key, value] : m) value = Mapped(int(value) + 1);
    for (auto it = m.begin(); it != m.end(); ++it) it->second = Mapped(int(it->second) + 1);
    for (int i = 0; i < 500; ++i) {
        const auto it = std::as_const(m).find(name(i));
        CHECK(int(it->second) == i + 2 && std::addressof((*it).second) == std::addressof(m.at(name(i))));
        CHECK(it == m.find(name(i)) && m.find(name(i)) == it && it != m.end());
    }
    // A copy of the element stays as it is.
    const typename map::value_type copy = *m.find(name(7));
    std::vector<std::pair<std::string, Mapped>> all(m.begin(), m.end());
    CHECK(all.size() == 500 && map(m.begin(), m.end()).size() == 500);
    auto taken = vibes::value_of(*m.find(name(7)));
    static_assert(std::is_same_v<decltype(taken), typename map::value_type> && std::is_same_v<decltype(vibes::value_of(*m.cbegin())), typename map::value_type>);
    CHECK(std::addressof(taken.second) != std::addressof(m.at(name(7))));
    for (auto [key, value] : vibes::values_of(std::as_const(m))) value = Mapped(0);
    CHECK(int(m.at(name(7))) == 9);
    // The key and the value last longer than the iterator.
    const std::string& key = m.find(name(7))->first;
    Mapped& value = m.find(name(7))->second;
    CHECK(key == name(7) && std::addressof(key) == std::addressof((*m.find(name(7))).first) && std::addressof(value) == std::addressof(m.at(name(7))));
    std::size_t length = 0;
    for (const auto& k : m | std::views::keys) length += k.size();
#if defined(_LIBCPP_VERSION) && !VIBES_COMMON_PAIRS // See seen_pair.
    for (const auto& e : std::as_const(m)) length -= e.first.size();
#else
    for (const auto& k : std::as_const(m) | std::views::keys) length -= k.size();
#endif
    for (auto&& v : m | std::views::values) v = Mapped(int(v) + 1);
    for (auto&& v : m | std::views::values) v = Mapped(int(v) - 1);
    CHECK(length == 0 && int(m.at(name(7))) == 9);
    CHECK(std::ranges::count_if(std::as_const(m), [](const auto& e) { return int(e.second) == 9; }) == 1);
    // Erasing by key in a loop, also with the key that the iterator holds.
    int left = 500;
    for (auto it = m.begin(); it != m.end(); ++it) {
        if (left % 2) m.erase(it.key());
        else m.erase((*it).first);
        CHECK(m.size() == static_cast<std::size_t>(--left));
    }
    CHECK(m.empty() && copy.first == name(7) && int(copy.second) == 9);
    for (int i = 0; i < 100; ++i) m.try_emplace(name(i), i);
    typename map::const_iterator from = m.begin();
    from = m.erase(from);
    CHECK(m.size() == 99 && m.erase(from, m.cend()) == m.end() && m.empty());
}

// If the key can't be copied, a step leaves the iterator at the element where it was.
struct costly {
    int value;
    static inline bool fails = false;
    explicit costly(int v) : value(v) {}
    costly(const costly& o) : value(o.value) { if (fails) throw std::bad_alloc(); }
    costly& operator=(const costly& o) { if (fails) throw std::bad_alloc(); value = o.value; return *this; }
    friend bool operator==(const costly& a, const costly& b) { return a.value == b.value; }
};
void failed_steps() {
    struct hash { std::size_t operator()(const costly& k) const { return std::hash<int>()(k.value); } };
    vibes::fast_unordered_map<costly, int, hash> m;
    for (int i = 0; i < 40; ++i) m.try_emplace(costly(i), i);
    int failures = 0;
    for (auto it = m.begin(); std::next(it) != m.end(); ++it) {
        const int was = it.key().value;
        costly::fails = true;
        try { ++it; } catch (const std::bad_alloc&) { ++failures; }
        costly::fails = false;
        CHECK(it.key().value == was && (*it).first.value == was && (*it).second == was);
    }
    CHECK(failures == 39);
}

// Iterators keep texts of up to 15 characters in themselves, and longer ones in memory of their own.
struct own_text_equal { // Not known to the library, so it has to be asked, with a std::string.
    bool operator()(const std::string& a, const std::string& b) const { return a == b; }
};
template<class Equal>
void kept_texts() {
    using set = vibes::fast_unordered_set<std::string, std::hash<std::string>, Equal>;
    using iterator = typename set::iterator;
    std::vector<std::string> texts{"", std::string(3, '\0'), std::string("a\0b", 3)};
    for (const std::size_t n : {1, 2, 7, 8, 14, 15, 16, 17, 31, 32, 33, 100, 5000})
        for (const char c : {'a', 'b'}) texts.push_back(std::string(n - 1, 'x') + c);
    set s(texts.begin(), texts.end());
    const std::size_t all = s.size();
    CHECK(all == texts.size());

    std::vector<iterator> held;
    for (const auto& a : texts) for (const auto& b : texts) { // Every length after every other.
        iterator i = s.find(a);
        const iterator first = i;
        CHECK(*i == a && i.key() == a && i->size() == a.size() && std::addressof(i.key()) == std::addressof(i.key()));
        i = s.find(b);
        CHECK(*i == b && i.key() == b && first.key() == a && (first == i) == (a == b));
        iterator other(first);
        std::swap(i, other);
        CHECK(i.key() == a && other.key() == b);
        const iterator taken(std::move(other));
        CHECK(taken.key() == b && *taken == b);
        other = i;
        other = *std::addressof(other);
        CHECK(other == first && other.key() == a);
        held.push_back(taken);
    }
    std::size_t steps = 0;
    std::set<std::string> seen;
    for (auto i = s.begin(); i != s.end(); ++steps) {
        CHECK(i.key() == *i && seen.insert(*i).second);
        const auto old = i++;
        CHECK(old.key() == *old && seen.contains(*old) && std::next(old) == i);
    }
    CHECK(steps == all);

    // The table grows, so all of them search for their texts.
    for (int i = 0; i < 3000; ++i) s.insert("number " + std::to_string(i));
    for (std::size_t i = 0; i < held.size(); ++i) {
        const std::string& b = texts[i % texts.size()];
        CHECK(held[i] == s.find(b) && *held[i] == b && held[i].key() == b);
    }
    // Erased, a set's iterator shows its own copy.
    for (const auto& a : texts) CHECK(s.erase(a) == 1);
    for (std::size_t i = 0; i < held.size(); ++i) {
        const std::string& b = texts[i % texts.size()];
        const iterator copy = held[i];
        CHECK(held[i] != s.end() && *held[i] == b && held[i]->size() == b.size() && held[i].key() == b && *copy == b);
        CHECK(std::addressof(*held[i]) == std::addressof(held[i].key()) && std::addressof(*copy) != std::addressof(*held[i]));
        CHECK(!s.contains(*held[i]));
    }
    for (auto& i : held) if (++i != s.end()) CHECK(i.key() == *i);

    // The same in small tables, which compare instead of hashing. Each iterator has shown its key before it changes.
    for (std::size_t n = 1; n <= texts.size(); ++n) {
        set few(texts.begin(), texts.begin() + static_cast<std::ptrdiff_t>(n));
        std::vector<iterator> old;
        for (std::size_t i = 0; i < n; ++i) old.push_back(few.find(texts[i]));
        const auto check = [&] {
            for (std::size_t i = 0; i < n; ++i) {
                const auto now = few.find(texts[i]);
                CHECK(*old[i] == texts[i] && old[i].key() == texts[i] && (now == few.end() || (old[i] == now && std::addressof(*old[i]) == std::addressof(*now))));
                CHECK(n == 1 || old[i] != old[(i + 1) % n]);
            }
        };
        few.insert("one more");
        few.erase("one more");
        check();
        few.reserve(500);
        check();
        few.erase(texts[0]);
        check();
        iterator walker = old[0];
        for (std::size_t i = 0; i < n; ++i) {
            CHECK(walker.key() == texts[i ? i - 1 : 0]);
            walker = old[i]; // Shorter and longer ones in turn.
            CHECK(walker.key() == texts[i] && *walker == texts[i]);
        }
    }
}

// The returned iterator copies the key. If that throws, nothing has been added or erased, as in std.
struct rationed {
    int value;
    static inline int copies = -1; // Until one fails, or -1 for never.
    explicit rationed(int v) : value(v) {}
    rationed(const rationed& o) : value(o.value) { use(); }
    rationed& operator=(const rationed& o) { use(); value = o.value; return *this; }
    friend bool operator==(const rationed& a, const rationed& b) { return a.value == b.value; }
    static void use() { if (copies >= 0 && copies-- == 0) throw std::bad_alloc(); }
};
void failed_iterators() {
    struct hash { std::size_t operator()(const rationed& k) const { return std::hash<int>()(k.value); } };
    using map = vibes::fast_unordered_map<rationed, std::string, hash>;
    using set = vibes::fast_unordered_set<rationed, hash>;
    int failures = 0;
    // Runs change with the first copy failing, then the second, and so on until it works.
    const auto until_it_works = [&](auto& c, int key, bool before, auto change) {
        for (int copies = 0;; ++copies) {
            const std::size_t n = c.size();
            rationed::copies = copies;
            bool worked = true;
            try { change(); } catch (const std::bad_alloc&) { worked = false; }
            rationed::copies = -1;
            CHECK(c.contains(rationed(key)) == (worked != before) && c.size() == (!worked ? n : before ? n - 1 : n + 1));
            std::size_t seen = 0;
            c.for_each([&](const auto&...) { ++seen; });
            CHECK(seen == c.size());
            if (worked) return;
            ++failures;
        }
    };
    map m;
    set s;
    const std::string text = "a value that is too long to be stored inside the string";
    for (int i = 0; i < 200; ++i) { // Through several growths.
        const rationed k(i);
        const typename map::value_type pair(k, text);
        until_it_works(m, i, false, [&] {
            switch (i % 5) {
            case 0: CHECK(m.try_emplace(k, text).second); break;
            case 1: CHECK(m.insert(pair).second); break;
            case 2: CHECK(m.emplace(k, text).second); break;
            case 3: CHECK(m.insert_or_assign(k, text).second); break;
            default: CHECK((*m.try_emplace(m.cend(), rationed(k), text)).second == text);
            }
        });
        until_it_works(s, i, false, [&] { CHECK(i % 2 ? s.insert(k).second : s.emplace(k).second); });
        CHECK(m.at(k) == text);
    }
    // A key that is there. Its value must stay as it was if the call throws.
    for (int i = 0; i < 200; ++i)
        for (int copies = 0;; ++copies) {
            const rationed k(i);
            const std::string now = text + std::to_string(i);
            rationed::copies = copies;
            bool worked = true;
            try {
                if (i % 2) CHECK(!m.insert_or_assign(k, now).second);
                else CHECK((*m.insert_or_assign(m.cend(), k, now)).second == now);
            } catch (const std::bad_alloc&) { worked = false; }
            rationed::copies = -1;
            CHECK(m.at(k) == (worked ? now : text) && m.size() == 200);
            if (worked) break;
            ++failures;
        }
    for (int i = 0; i < 200; ++i) {
        const auto in_map = m.find(rationed(i));
        const auto in_set = s.find(rationed(i));
        until_it_works(m, i, true, [&] { m.erase(in_map); });
        until_it_works(s, i, true, [&] { s.erase(in_set); });
    }
    CHECK(m.empty() && s.empty() && failures > 800);
}

struct counted { // A value that runs code when it is copied, which takes another path.
    int value = 0;
    counted() = default;
    counted(int v) : value(v) {}
    counted(const counted& o) : value(o.value) {}
    counted& operator=(const counted& o) { value = o.value; return *this; }
    friend bool operator==(const counted&, const counted&) = default;
};
// A single integer needs no table. The second one brings it, and nothing that refers to the first may notice.
template<class Map>
void single_numbers() {
    using K = typename Map::key_type;
    for (const K first : {K(0), K(7), std::numeric_limits<K>::max()}) {
        for (int way = 0; way < 4; ++way) {
            Map m;
            CHECK(!m.contains(first) && m.find(first) == m.end() && !m.erase(first) && m.begin() == m.end());
            auto& value = m[first];
            value = 5;
            const auto it = m.find(first);
            CHECK(m.size() == 1 && it != m.end() && m.count(first) && !m.contains(K(3)) && !m.try_emplace(first, 6).second);
            CHECK(!m.insert({first, 6}).second && !m.insert_or_assign(first, 5).second && !m.erase(K(3)));
            CHECK(m.load_factor() <= m.max_load_factor() && m.bucket_size(m.bucket(first)) == 1 && m.begin(m.bucket(first))->first == first);
            const Map copy = m;
            Map assigned;
            for (K i = 10; i < 30; ++i) assigned[i] = 1;
            assigned = m;
            CHECK(copy.bucket_count() == 1 && assigned.bucket_count() == 1); // Neither has a table.
            CHECK(copy == m && assigned == m && copy.at(first) == 5 && copy.size() == 1 && assigned.size() == 1);
            switch (way) {
            case 0: m[K(3)] = 1; break;
            case 1: m.reserve(100); break;
            case 2: m.rehash(5), m.emplace(K(3), 1), m.emplace(K(4), 1); break;
            default: for (K i = 10; i < 120; ++i) m[i] = 1;
            }
            CHECK(&value == &m.at(first) && it == m.find(first) && it->second == 5 && value == 5);
            const auto after = m.erase(it);
            CHECK(way == 1 ? after == m.end() : after->first == (way == 3 ? K(10) : K(3)));
            CHECK(!m.contains(first));
            m = copy;
            CHECK(m.erase(first) == 1 && m.empty() && !m.contains(first) && m.begin() == m.end());
            m[K(9)] = 2;
            CHECK(m.size() == 1 && m.at(K(9)) == 2);
        }
    }
}

// Keys that only convert to the string that the hash takes, or have a hash that isn't the standard's.
template<template<class, class, class> class Set>
void not_quite_strings() {
    std::vector<std::string> words;
    for (int i = 0; i < 300; ++i) words.push_back(std::string(static_cast<std::size_t>(i % 40), 'x') + std::to_string(i));
    const std::vector<std::string> again = words;
    Set<const char*, std::hash<std::string_view>, std::equal_to<std::string_view>> pointers;
    Set<named, std::hash<std::string_view>, std::equal_to<named>> objects;
    Set<std::filesystem::path, std::hash<std::filesystem::path::string_type>, std::equal_to<std::filesystem::path>> paths;
    Set<byte_text, std::hash<byte_text>, std::equal_to<byte_text>> bytes;
    const auto byte = [](const std::string& s) { return byte_text(s.begin(), s.end()); };
    std::hash<byte_text>::calls = 0;
    for (std::size_t n = 0; n < words.size(); ++n) {
        pointers.insert(words[n].c_str());
        objects.insert(named{words[n], static_cast<int>(n)});
        paths.insert(std::filesystem::path(words[n]));
        bytes.insert(byte(words[n]));
        if (n > 8 && n % 50) continue;
        for (std::size_t i = 0; i < words.size(); ++i) {
            CHECK(pointers.contains(again[i].c_str()) == (i <= n));
            CHECK(objects.contains(named{again[i], -1}) == (i <= n));
            CHECK(paths.contains(std::filesystem::path(again[i])) == (i <= n));
            CHECK(bytes.contains(byte(again[i])) == (i <= n));
        }
    }
    CHECK(std::hash<byte_text>::calls >= 300);
    for (const std::string& w : again) CHECK(pointers.erase(w.c_str()) && objects.erase(named{w, -1}) && paths.erase(w) && bytes.erase(byte(w)));
    CHECK(pointers.empty() && objects.empty() && paths.empty() && bytes.empty());
}
template<class K, class H, class E> using std_set = std::unordered_set<K, H, E>;
template<class K, class H, class E> using stable_set = vibes::unordered_set<K, H, E>;
template<class K, class H, class E> using fast_set = vibes::fast_unordered_set<K, H, E>;
template<class K, class H, class E> using fastfast_set = vibes::fastfast_unordered_set<K, H, E>;

[[maybe_unused]] void basics() {
    interface();
    stability<vibes::unordered_set<std::uint64_t>>();
    stability<vibes::unordered_set<std::string>>();
    stability<vibes::unordered_set<pair_key, pair_hash>>();
    local_iterators<std::uint64_t, std::hash<std::uint64_t>, std::equal_to<>>();
    local_iterators<std::uint32_t, std::hash<std::uint32_t>, std::equal_to<>>();
    local_iterators<std::string, std::hash<std::string>, std::equal_to<>>();
    local_iterators<std::uint64_t, few_hashes, std::equal_to<>>(100);
    like_std<std::unordered_set, std::unordered_map>();
    like_std<vibes::unordered_set, vibes::unordered_map>();
    like_std<vibes::fast_unordered_set, vibes::fast_unordered_map>();
    like_std<vibes::fastfast_unordered_set, vibes::fastfast_unordered_map>();
    like_std_with_iterators<std::unordered_set, std::unordered_map>();
    like_std_with_iterators<vibes::unordered_set, vibes::unordered_map>();
    like_std_with_iterators<vibes::fast_unordered_set, vibes::fast_unordered_map>();
    lazy();
    fastfast();
    allocators<stable_ints, true>();
    allocators<stable_ints, false>();
    allocators<stable_text, true>();
    allocators<stable_text, false>();
    allocators<fast_ints, true>();
    allocators<fast_ints, false>();
    allocators<fast_text, true>();
    allocators<fast_text, false>();
    alignment();
    exceptions<vibes::unordered_map<tracked, tracked, tracked_hash>>();
    exceptions<vibes::unordered_map<std::uint64_t, tracked, tracked_hash>>();
    exceptions<vibes::fast_unordered_map<tracked, tracked, tracked_hash>>();
    exceptions<vibes::fastfast_unordered_map<std::uint64_t, tracked, tracked_hash>>();
    few_without_table();
    texts<vibes::unordered_map<std::string, int>>();
    texts<vibes::unordered_map<std::string_view, int>>();
    texts<vibes::unordered_map<std::wstring, int>>();
    texts<vibes::unordered_map<std::u16string_view, int>>();
    texts<vibes::fast_unordered_map<std::string, int>>();
    texts<vibes::fast_unordered_map<std::string_view, int>>();
    compared<std::unordered_map<std::string, int>>();
    compared<vibes::unordered_map<std::string, int>>();
    compared<vibes::unordered_map<std::string, int, std::hash<std::string>, std::equal_to<>>>();
    compared<vibes::unordered_map<int, int>>();
    compared<vibes::unordered_map<double, int>>();
    compared<vibes::fast_unordered_map<std::string, int>>();
    compared<vibes::fastfast_unordered_map<std::string, int>>();
    compared_with_own_equal<std_set>();
    compared_with_own_equal<stable_set>();
    texts<vibes::fast_unordered_map<std::string, roomy>>();
    texts<vibes::fastfast_unordered_map<std::string, int>>();
    texts<vibes::fastfast_unordered_map<std::wstring, roomy>>();
    failed_steps();
    failed_iterators();
    kept_texts<std::equal_to<std::string>>();
    kept_texts<own_text_equal>();
    single_numbers<vibes::unordered_map<std::uint32_t, int>>();
    single_numbers<vibes::unordered_map<std::uint64_t, long>>();
    loops_over_holes<vibes::fast_unordered_set<int>>([](int i) { return i; });
    loops_over_holes<vibes::fast_unordered_set<long long>>([](int i) { return static_cast<long long>(i) << 33; });
    loops_over_holes<vibes::fast_unordered_set<std::string>>([](int i) { return std::string(static_cast<std::size_t>(i % 20), 'x') + std::to_string(i); });
    single_numbers<vibes::unordered_map<std::uint64_t, counted>>();
    references_from_set_iterators<int>();
    references_from_set_iterators<std::string>();
    references_from_iterators<int>();
    references_from_iterators<roomy>();
    iterators_after_assignment();
    waiting_iterators<vibes::fast_unordered_map<int, int>>([](int i) { return i; });
    waiting_iterators<vibes::fast_unordered_map<long long, roomy>>([](int i) { return static_cast<long long>(i) << 33; });
    waiting_iterators<vibes::fast_unordered_map<std::string, int>>([](int i) { return std::string(static_cast<std::size_t>(i % 20), 'x') + std::to_string(i); });
    made_from_anything<std_set, std::any>();
    made_from_anything<std_set, any_number>();
    made_from_anything<stable_set, std::any>();
    made_from_anything<stable_set, any_number>();
    made_from_anything<fast_set, std::any>();
    made_from_anything<fast_set, any_number>();
    not_quite_strings<std_set>();
    not_quite_strings<stable_set>();
    not_quite_strings<fast_set>();
    not_quite_strings<fastfast_set>();
    for (const int most : {1, 4, 5, 8, 100}) {
        hashes_come_first<vibes::unordered_map<alike, int>>(most);
        hashes_come_first<vibes::unordered_map<alike, int, id_hash, any_equal>>(most);
    }
    hashes_come_first<vibes::unordered_map<double, int, std::hash<double>, any_equal>>(4); // Their hashes are not saved.
    failed_allocations();
    failed_splits();
    first_goes_first<vibes::unordered_set<int>>(200000);
    first_goes_first<vibes::fast_unordered_set<int>>(200000);
    first_goes_first<vibes::fast_unordered_set<int, constant_hash>>(300);
    using counted = vibes::fast_unordered_set<int, std::hash<int>, std::equal_to<int>, with_construct<int>>;
    first_goes_first<counted>(200000);
    impossible_sizes<vibes::unordered_set<int>>();
    impossible_sizes<vibes::unordered_map<short, std::string>>();
    impossible_sizes<vibes::fast_unordered_set<int>>();
    impossible_sizes<vibes::fast_unordered_map<long, long>>();
    impossible_sizes<vibes::fastfast_unordered_map<short, std::string>>();
    impossible_sizes<vibes::fastfast_unordered_map<int, std::array<char, 300>>>();
}

// Many keys with one hash among keys with all kinds. The table must make room
// for both.
template<std::size_t Bytes>
struct padded_int {
    std::uint64_t v;
    std::byte pad[Bytes - 8];
    friend bool operator==(const padded_int& a, const padded_int& b) { return a.v == b.v; }
};
struct one_in_four_equal {
    std::size_t operator()(std::uint64_t v) const noexcept { return v % 4 ? std::hash<std::uint64_t>()(v) : 0; }
    template<std::size_t Bytes>
    std::size_t operator()(const padded_int<Bytes>& k) const noexcept { return (*this)(k.v); }
};
template<class Set, class Make>
void clump(Make make) {
    for (const std::uint64_t equal : {40u, 400u, 1500u}) {
        Set s;
        for (std::uint64_t i = 0; i < 6000; ++i) CHECK(s.insert(make(4 * i + 1)));
        for (std::uint64_t i = 0; i < equal; ++i) CHECK(s.insert(make(4 * i)));
        CHECK(s.size() == 6000 + equal);
        for (std::uint64_t i = 0; i < 6000; ++i) CHECK(s.contains(make(4 * i + 1)) && !s.contains(make(4 * i + 2)));
        for (std::uint64_t i = 0; i < equal; ++i) CHECK(s.contains(make(4 * i)));
        for (std::uint64_t i = 0; i < equal; ++i) CHECK(s.erase(make(4 * i)) == 1);
        const Set copy = s;
        CHECK(copy.size() == 6000 && !copy.contains(make(0)) && copy.contains(make(1)));
        s.reserve(20000);
        CHECK(s.size() == 6000 && s.contains(make(1)));
    }
}
[[maybe_unused]] void clumps() {
    clump<vibes::fastfast_unordered_set<std::uint64_t, one_in_four_equal>>([](std::uint64_t v) { return v; });
    clump<vibes::fastfast_unordered_set<padded_int<32>, one_in_four_equal>>([](std::uint64_t v) { return padded_int<32>{v, {}}; });
    clump<vibes::fastfast_unordered_set<padded_int<128>, one_in_four_equal>>([](std::uint64_t v) { return padded_int<128>{v, {}}; });
}

} // namespace

int main() {
#if VIBES_TEST_PART == 0
    basics();
    clumps();
#elif VIBES_TEST_PART == 1
    replay_all<int>();
    replay_all<std::uint64_t>();
    replay_all<std::uint64_t, finished_hash>();
    replay_all<std::uint32_t, high_bits_only>();
#elif VIBES_TEST_PART == 2
    replay_all<std::string>();
    replay_all<pair_key, pair_hash>();
    replay_all<double>();
    replay_all<short>();
#else
    replay_all<colour>();
    replay_all<int*>();
    replay_all<int, constant_hash>(120, 3000);
    replay_all<std::uint64_t, few_hashes>(400, 5000);
    replay_all<std::string, constant_hash>(120, 3000);
    replay_all<std::string, few_hashes>(400, 5000);
#endif
}
