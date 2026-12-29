// A recorded container does what its base does, and the trace says what happened.
#include "../../tools/profile/trace.hpp"
#include "shapes.hpp"

#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>

#include <unordered_map>
#include <unordered_set>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); std::exit(1); } } while (0)

namespace {
using vibes::trace::call;

template<class Base>
void drive(std::size_t& calls) {
    vibes::recorded<Base> s;
    Base model;
    using key = typename Base::key_type;
    std::mt19937_64 rng(3);
    for (int i = 0; i < 20000; ++i) {
        const key k = static_cast<key>(rng() % 2000);
        switch (rng() % 6) {
        case 0: case 1:
            if constexpr (requires { typename Base::mapped_type; }) CHECK(s.insert({k, 1}).second == model.insert({k, 1}).second);
            else CHECK(s.insert(k).second == model.insert(k).second);
            break;
        case 2: CHECK(s.erase(k) == model.erase(k)); break;
        case 3: CHECK(s.contains(k) == (model.count(k) != 0)); break;
        case 4: CHECK((s.find(k) == s.end()) == (model.find(k) == model.end())); break;
        default:
            if constexpr (requires { model.lower_bound(k); }) {
                auto a = s.lower_bound(k);
                auto b = model.lower_bound(k);
                CHECK((a == s.end()) == (b == model.end()));
                if (b != model.end()) {
                    CHECK(*a == *b);
                    ++calls; // The step.
                    ++a, ++b;
                    CHECK((a == s.end()) == (b == model.end()));
                }
            } else CHECK(s.count(k) == model.count(k));
        }
        ++calls;
    }
    std::size_t n = 0;
    for (auto it = s.begin(); it != s.end(); ++it) ++n;
    CHECK(n == model.size() && s.size() == model.size());
    calls += 2; // begin and its steps.
}

// The calls that one container made at one place in the source.
const std::vector<profile::entry>& calls_of(const profile::recording& r, const std::string& name, std::size_t c = 0) {
    for (const auto& s : r.sites) if (s.name == name) return r.containers.at(s.containers.at(c)).calls;
    std::printf("no calls of %s\n", name.c_str());
    std::exit(1);
}
std::size_t times(const std::vector<profile::entry>& calls, call what) {
    return static_cast<std::size_t>(std::count_if(calls.begin(), calls.end(), [&](const auto& e) { return e.what == what; }));
}

// Reading a damaged trace throws or gives something, but touches no other memory.
void damage(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::string good(std::istreambuf_iterator<char>(in), {});
    in.close();
    good.resize(std::min<std::size_t>(good.size(), 4000));
    const std::string bad = path + ".bad";
    std::mt19937_64 rng(4);
    const auto attempt = [&](const std::string& bytes) {
        std::ofstream(bad, std::ios::binary) << bytes;
        try { profile::read(bad); } catch (const std::runtime_error&) { return true; }
        return false;
    };
    for (std::size_t i = 16; i < 200; ++i) for (const int v : {0, 1, 7, 12, 255}) {
        std::string b = good;
        b[i] = static_cast<char>(v);
        attempt(b);
    }
    for (int i = 0; i < 2000; ++i) {
        std::string b = good.substr(0, rng() % good.size());
        for (int j = 0; j < 3 && !b.empty(); ++j) b[rng() % b.size()] = static_cast<char>(rng());
        attempt(b);
    }
    // One site, then one block of calls.
    const auto trace = [](std::uint32_t key_bytes, std::uint32_t site, const std::string& calls) {
        std::string s(vibes::trace::magic, sizeof vibes::trace::magic);
        const auto put = [&](const auto& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
        put(std::uint64_t{1});
        put(vibes::trace::block::site);
        put(vibes::trace::site_header{0, key_bytes, 0, 1, 1, 3});
        s += "sf64";
        put(vibes::trace::block::calls);
        put(vibes::trace::calls_header{site, static_cast<std::uint32_t>(calls.size()), 0});
        return s + calls;
    };
    CHECK(!attempt(trace(8, 0, std::string(9, '\0'))));
    const auto end = [&](std::uint64_t container, std::uint64_t when) {
        std::string s = trace(8, 0, std::string(9, '\0'));
        const auto put = [&](const auto& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); };
        put(vibes::trace::block::end);
        put(vibes::trace::end_header{container, when});
        return s;
    };
    CHECK(!attempt(end(0, 1)) && !attempt(end(77, 78))); // The second one made no calls.
    CHECK(attempt(end(5, 5)));                             // Gone before it was made.
    CHECK(attempt(trace(200, 0, std::string(201, '\0')))); // Keys longer than any.
    CHECK(attempt(trace(8, 0, std::string(12, '\0'))));    // Ends within a key.
    CHECK(attempt(trace(8, 0, "\x0c")));                   // No such call.
    CHECK(attempt(trace(8, 5, std::string(9, '\0'))));     // No such site.
    std::remove(bad.c_str());
}

} // namespace

int main(int, char** argv) {
    const std::string path = std::string(argv[0]) + ".trace";
    setenv("VIBES_TRACE", path.c_str(), 1);
    std::size_t calls = 0, sites = 8;
    drive<std::set<int>>(calls);
    drive<std::map<std::int64_t, int>>(calls);
    drive<std::unordered_set<unsigned>>(calls);
    drive<std::unordered_map<int, int>>(calls);
    drive<vibes::fastset<double>>(calls);
    drive<vibes::fastmap<short, int>>(calls);
    {
        std::vector<vibes::recorded_set<int>> many(3);
        many[0].insert(5);
        many[1] = many[0];
        many[2] = std::move(many[0]);
        CHECK(many[1].size() == 1 && *many[2].begin() == 5 && many[1] == many[2]);
    }
    {
        struct fixed { // Cannot be copied or moved.
            int n;
            explicit fixed(int i) : n(i) {}
            fixed(const fixed&) = delete;
        };
        vibes::recorded_map<int, fixed> m;
        const auto put = [&](int k) { return m.emplace(std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(2 * k)); };
        CHECK(put(7).second && !put(7).second && m.find(7)->second.n == 14);
    }
    std::string here, there;
    {
        vibes::recorded<vibes::fastset<int>> s{3, 1, 2};
        vibes::recorded<vibes::fastmap<int, int>> m;
        here = "record.cpp:" + std::to_string(__LINE__ - 2);
        there = "record.cpp:" + std::to_string(__LINE__ - 2);
        int sum = 0;
        s.for_each([&](int k) { sum = 10 * sum + k; });
        s.for_each(2, 9, [&](int k) { sum = 10 * sum + k; return false; });
        CHECK(sum == 1232);
        s = {7, 8};
        s.contains(7);
        CHECK(s.size() == 2);
        m.insert({1, 2});
        m.for_each([](int, int& v) { v = 5; });
        std::as_const(m).for_each([&](int, const int& v) { sum = v; });
        CHECK(sum == 5 && m.at(1) == 5);
    }
    {
        static_assert(std::is_nothrow_move_constructible_v<vibes::recorded_set<int>> == std::is_nothrow_move_constructible_v<std::set<int>>);
        std::vector<vibes::recorded_set<int>> v;
        for (int i = 0; i < 100; ++i) {
            v.emplace_back();
            v.back().insert(i);
        }
    }
    {
        std::vector<vibes::recorded_set<int>> v;
        v.reserve(3);
        for (int i = 0; i < 3; ++i) {
            vibes::recorded_set<int> one{i};
            v.push_back(std::move(one));
        }
        v.erase(v.begin()); // The other two move, and the first one is gone before them.
    }
    const auto r = profile::read(path);
    CHECK(r.sites.size() >= sites && r.sites[0].kind == "i32" && r.sites[4].kind == "f64" && r.sites[1].mapped_bytes == 4);
    CHECK(r.sites[0].name.starts_with("record.cpp:"));
    std::size_t seen = 0;
    for (std::size_t c = 0; c < 6; ++c) {
        // Replaying the insertions and erasures gives the hits that were logged.
        CHECK(r.sites[c].containers.size() == 1);
        std::set<std::uint64_t> model;
        const auto& log = r.containers[r.sites[c].containers[0]].calls;
        for (const auto& e : log) {
            if (e.what == call::insert) CHECK(model.insert(e.key).second == e.hit);
            else if (e.what == call::erase) CHECK((model.erase(e.key) != 0) == e.hit);
            else if (e.what == call::find) CHECK((model.count(e.key) != 0) == e.hit);
            else if (e.what == call::bound) CHECK((model.lower_bound(e.key) != model.end()) == e.hit);
        }
        CHECK(log.back().what == call::forward && log.back().key == model.size());
        seen += log.size();
    }
    CHECK(seen == calls);
    CHECK(r.containers[r.sites[6].containers[1]].calls.back().key == vibes::detail::order_code<int>::to(5));
    const auto& put = r.containers[r.sites[7].containers[0]].calls;
    CHECK(put[0].what == call::insert && put[0].hit && put[1].what == call::insert && !put[1].hit && put[1].key == put[0].key);
    {
        const auto& s = calls_of(r, here);
        // Three loaded, a whole loop, a loop from 2 on, two assigned and one search.
        const call want[] = {call::load, call::load, call::load, call::begin, call::forward, call::bound, call::forward, call::clear, call::load, call::load, call::find};
        CHECK(s.size() == std::size(want));
        for (std::size_t i = 0; i < s.size(); ++i) CHECK(s[i].what == want[i]);
        CHECK(s[4].key == 3 && s[6].key == 1);
        const auto& m = calls_of(r, there);
        CHECK(times(m, call::begin) == 2 && times(m, call::forward) == 2);
        std::size_t loads = 0, inserts = 0;
        for (const auto& site : r.sites) if (site.containers.size() == 100) for (const auto c : site.containers) { // The sets in the vector.
            loads += times(r.containers[c].calls, call::load);
            inserts += times(r.containers[c].calls, call::insert);
        }
        CHECK(loads == 0 && inserts == 100);
    }
    {
        // Every container was made and destroyed at a moment of its own.
        std::set<std::uint64_t> moments;
        for (const auto& c : r.containers) {
            CHECK(c.made < c.gone && c.gone != ~std::uint64_t{0});
            CHECK(moments.insert(c.made).second && moments.insert(c.gone).second);
        }
    }
    damage(path);
    std::remove(path.c_str());
    std::puts("ok");
}
