// Replays the containers of one site with each allocator. KEY is the type of key to build for.
#include "replay.hpp"

#include <vibes/allocators.hpp>

#include <algorithm>
#include <chrono>
#include <optional>

namespace profile {
namespace {

using vibes::detail::memory::pool;

// What the allocator below does now. One type for all of them keeps the build short, and
// each pays the same for asking.
enum class way { plain, pool, huge, count };
way now = way::plain;

// Bytes in use at most. The pool never gives memory of one kind to another, so its
// peaks add up. malloc needs 8 bytes more for a block, in steps of 16.
struct counters {
    std::size_t live = 0, most = 0, large = 0, most_large = 0, kinds[pool::kinds] = {}, most_of_kind[pool::kinds] = {};
    static std::size_t in_malloc(std::size_t bytes) { return std::max<std::size_t>(32, (bytes + 23) / 16 * 16); }
    void got(std::size_t bytes) {
        most = std::max(most, live += in_malloc(bytes));
        if (bytes > pool::most) most_large = std::max(most_large, large += in_malloc(bytes));
        else {
            const auto k = vibes::detail::memory::kind_of(bytes);
            most_of_kind[k] = std::max(most_of_kind[k], ++kinds[k]);
        }
    }
    void lost(std::size_t bytes) {
        live -= in_malloc(bytes);
        if (bytes > pool::most) large -= in_malloc(bytes);
        else --kinds[vibes::detail::memory::kind_of(bytes)];
    }
    std::size_t in_pool() const {
        std::size_t n = most_large;
        for (unsigned k = 0; k < pool::kinds; ++k) n += most_of_kind[k] * vibes::detail::memory::size_of(k);
        return n;
    }
} counted;

template<class T>
struct any_allocator {
    using value_type = T;
    using is_always_equal = std::true_type;
    any_allocator() = default;
    template<class U> any_allocator(const any_allocator<U>&) noexcept {}
    T* allocate(std::size_t n) {
        if (now == way::pool) return vibes::pool_allocator<T>().allocate(n);
        if (now == way::huge) return vibes::huge_allocator<T>().allocate(n);
        T* const p = std::allocator<T>().allocate(n);
        if (now == way::count) counted.got(n * sizeof(T));
        return p;
    }
    void deallocate(T* p, std::size_t n) noexcept {
        if (now == way::pool) return vibes::pool_allocator<T>().deallocate(p, n);
        if (now == way::huge) return vibes::huge_allocator<T>().deallocate(p, n);
        if (now == way::count) counted.lost(n * sizeof(T));
        std::allocator<T>().deallocate(p, n);
    }
    template<class U> friend bool operator==(const any_allocator&, const any_allocator<U>&) noexcept { return true; }
};

} // namespace
} // namespace profile

namespace vibes::detail {
template<class T> inline constexpr bool std_allocator<profile::any_allocator<T>> = true;
template<class T> inline std::size_t largest_block<profile::any_allocator<T>> = 0;
} // namespace vibes::detail

namespace profile {
namespace {

// All containers of the site, each alive for as long as in the program. The recording does
// not say how the calls to them took turns, so each gets all of its calls when it is made.
template<class S, class K>
double run(const recording& r, const site& s, const std::vector<std::vector<K>>& keys, const std::vector<std::size_t>& made, const std::vector<std::size_t>& gone) {
    using clock = std::chrono::steady_clock;
    std::vector<std::optional<S>> alive(made.size());
    std::free(std::malloc(1 << 16)); // Lets malloc join what others have freed before the clock starts.
    const auto start = clock::now();
    u64 hits = 0;
    auto next = gone.begin();
    for (const std::size_t c : made) {
        const container& x = r.containers[s.containers[c]];
        for (; r.containers[s.containers[*next]].gone < x.made; ++next) alive[*next].reset();
        hits += play(alive[c].emplace(), x.calls, keys[c].data());
    }
    for (; next != gone.end(); ++next) alive[*next].reset();
    asm volatile("" : : "r"(hits));
    return std::chrono::duration<double, std::nano>(clock::now() - start).count();
}

template<class K, class T, class A>
std::vector<memory_timing> time_all(const recording& r, const site& s, const fit& f, int type, int rounds) {
    using code = vibes::detail::order_code<K>;
    namespace dist = vibes::dist;
    use<K>(f);
    std::vector<std::vector<K>> keys;
    std::vector<std::size_t> made, gone;
    std::size_t count = 0, largest = 0;
    for (const auto c : s.containers) {
        auto& to = keys.emplace_back();
        std::size_t added = 0;
        for (const entry& e : r.containers[c].calls) {
            if (trace::has_key(e.what)) to.push_back(code::from(static_cast<typename code::bits>(e.key)));
            added += e.hit && (e.what == call::insert || e.what == call::load);
        }
        largest = std::max(largest, added);
        count += r.containers[c].calls.size();
        made.push_back(made.size());
    }
    gone = made;
    std::sort(made.begin(), made.end(), [&](auto a, auto b) { return r.containers[s.containers[a]].made < r.containers[s.containers[b]].made; });
    std::stable_sort(gone.begin(), gone.end(), [&](auto a, auto b) { return r.containers[s.containers[a]].gone < r.containers[s.containers[b]].gone; });

    std::vector<memory_timing> all{{"new"}, {"pool"}, {"huge"}};
    const auto on = [&]<class S>(std::type_identity<S>) {
        const auto one = [&](way w) {
            now = w;
            vibes::detail::largest_block<A> = w == way::huge ? vibes::detail::largest_block<vibes::huge_allocator<K>> : 0;
            return run<S>(r, s, keys, made, gone);
        };
        counted = {};
        one(way::count);
        all[0].bytes = all[2].bytes = counted.most;
        all[1].bytes = counted.in_pool();
        for (int i = 0; i < rounds; ++i) for (const way w : {way::plain, way::pool, way::huge}) {
            // Neither can change anything below these sizes.
            if (w == way::pool && s.containers.size() < 16) continue;
            if (w == way::huge && largest * (sizeof(K) + s.mapped_bytes) < vibes::detail::memory::huge_page) continue;
            const double ns = one(w) / static_cast<double>(std::max<std::size_t>(count, 1));
            double& best = all[static_cast<std::size_t>(w)].ns;
            if (best == 0 || ns < best) best = ns;
        }
        now = way::plain;
    };
    const auto fitted = [&]<class D>(std::type_identity<D>) {
        if constexpr (std::is_void_v<T>) on(std::type_identity<vibes::distset<K, D, std::less<K>, A>>());
        else on(std::type_identity<vibes::distmap<K, T, D, std::less<K>, A>>());
    };
    switch (type) {
    case uniform_: fitted(std::type_identity<dist::uniform<>>()); break;
    case uniform_fit: fitted(std::type_identity<measured_uniform>()); break;
    case quantiles_: fitted(std::type_identity<dist::quantiles<>>()); break;
    case quantiles_fit: fitted(std::type_identity<measured_quantiles>()); break;
    case dense_: if constexpr (std::is_integral_v<K>) fitted(std::type_identity<dist::dense<>>()); break;
    case dense_fit: if constexpr (std::is_integral_v<K>) fitted(std::type_identity<measured_dense>()); break;
    default:
        if constexpr (std::is_void_v<T>) on(std::type_identity<vibes::fastset<K, std::less<K>, A>>());
        else on(std::type_identity<vibes::fastmap<K, T, std::less<K>, A>>());
    }
    return all;
}
template<class T>
std::vector<memory_timing> map_to(const recording& r, const site& s, const fit& f, int type, int rounds) {
    return time_all<KEY, T, any_allocator<std::pair<const KEY, T>>>(r, s, f, type, rounds);
}

} // namespace

template<>
std::vector<memory_timing> replay_memory_as<KEY>(const recording& r, const site& s, const fit& f, int type, int rounds) {
    if (s.mapped_bytes == 0) return time_all<KEY, void, any_allocator<KEY>>(r, s, f, type, rounds);
    if (s.mapped_bytes <= 4) return map_to<payload<4>>(r, s, f, type, rounds);
    if (s.mapped_bytes <= 8) return map_to<payload<8>>(r, s, f, type, rounds);
    return map_to<payload<32>>(r, s, f, type, rounds);
}

} // namespace profile
