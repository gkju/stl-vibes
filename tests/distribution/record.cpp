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
    const auto r = profile::read(path);
    CHECK(r.sites.size() == sites && r.sites[0].kind == "i32" && r.sites[4].kind == "f64" && r.sites[1].mapped_bytes == 4);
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
    std::remove(path.c_str());
    std::puts("ok");
}
