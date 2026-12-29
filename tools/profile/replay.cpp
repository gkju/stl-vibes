// Replays the containers of one site. KEY is the type of key to build for.
#include "replay.hpp"

#include <algorithm>
#include <chrono>

namespace profile {
namespace {

struct result {
    double ns;
    std::size_t outside;
    u64 digest;
};

template<class S, class K>
result run(const recording& r, const site& s, const std::vector<std::vector<K>>& keys) {
    using clock = std::chrono::steady_clock;
    u64 digest = 0;
    std::size_t outside = 0;
    const auto start = clock::now();
    for (std::size_t c = 0; c < s.containers.size(); ++c) {
        const auto& calls = r.containers[s.containers[c]].calls;
        const K* k = keys[c].data();
        S set;
        const u64 hits = play(set, calls, k);
        digest = digest * 31 + hits * 7 + set.size();
        if constexpr (requires { set.outside(); }) outside += set.outside();
    }
    return {std::chrono::duration<double, std::nano>(clock::now() - start).count(), outside, digest};
}

template<class K, class T>
std::vector<timing> time_all(const recording& r, const site& s, const fit& f, int rounds) {
    using t = types_for<K, T>;
    namespace dist = vibes::dist;
    using code = vibes::detail::order_code<K>;
    using bits = typename code::bits;
    use<K>(f);

    std::vector<std::vector<K>> keys;
    std::size_t count = 0;
    [[maybe_unused]] bool ordered = false; // Whether a hash container can't answer some call.
    for (const auto c : s.containers) {
        auto& to = keys.emplace_back();
        for (const entry& e : r.containers[c].calls) {
            if (trace::has_key(e.what)) to.push_back(code::from(static_cast<bits>(e.key)));
            ordered |= uses_order(e.what);
        }
        count += r.containers[c].calls.size();
    }
    std::vector<timing> all;
    for (const char* name : types) all.push_back({name});
    u64 digest = 0;
    bool any = false;
    const auto one = [&]<class S>(std::type_identity<S>, type_id id) {
        const result x = run<S>(r, s, keys);
        if (any && x.digest != digest) throw std::runtime_error(std::string("replay: ") + types[id] + " disagrees with the others");
        digest = x.digest;
        any = true;
        const double ns = x.ns / static_cast<double>(std::max<std::size_t>(count, 1));
        if (all[id].ns == 0 || ns < all[id].ns) all[id].ns = ns;
        all[id].outside = static_cast<double>(x.outside);
    };
    for (int i = 0; i < rounds; ++i) {
        one(std::type_identity<typename t::std_t>(), std_);
#ifdef WITH_EASTL
        one(std::type_identity<typename t::eastl_t>(), eastl_);
#endif
        one(std::type_identity<typename t::vibes_t>(), vibes_);
        one(std::type_identity<typename t::fast_t>(), fast_);
        one(std::type_identity<typename t::template fitted<dist::uniform<>>>(), uniform_);
        one(std::type_identity<typename t::template fitted<measured_uniform>>(), uniform_fit);
        one(std::type_identity<typename t::template fitted<dist::quantiles<>>>(), quantiles_);
        one(std::type_identity<typename t::template fitted<measured_quantiles>>(), quantiles_fit);
        if constexpr (std::is_integral_v<K>) {
            one(std::type_identity<typename t::template fitted<dist::dense<>>>(), dense_);
            if (f.dense) one(std::type_identity<typename t::template fitted<measured_dense>>(), dense_fit);
        }
        if constexpr (std::is_arithmetic_v<K>) if (!ordered) { // Pairs have no std::hash.
            one(std::type_identity<typename t::hash_t>(), hash_);
            one(std::type_identity<typename t::fast_hash_t>(), fast_hash_);
        }
    }
    return all;
}

} // namespace

// Values are only as large as in the program, up to 32 bytes.
template<>
std::vector<timing> replay_as<KEY>(const recording& r, const site& s, const fit& f, int rounds) {
    if (s.mapped_bytes == 0) return time_all<KEY, void>(r, s, f, rounds);
    if (s.mapped_bytes <= 4) return time_all<KEY, payload<4>>(r, s, f, rounds);
    if (s.mapped_bytes <= 8) return time_all<KEY, payload<8>>(r, s, f, rounds);
    return time_all<KEY, payload<32>>(r, s, f, rounds);
}

} // namespace profile
