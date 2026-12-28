// Small, named functions for disassembly, independent of the timing harness.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

using u32 = std::uint32_t;
using u64 = std::uint64_t;
extern "C" bool fast_set32(const vibes::fastset<u32>& x, u32 q) { return x.contains(q); }
extern "C" bool fast_set64(const vibes::fastset<u64>& x, u64 q) { return x.contains(q); }
extern "C" bool set32(const vibes::set<u32>& x, u32 q) { return x.contains(q); }
extern "C" bool hash32(const vibes::unordered_set<u32>& x, u32 q) { return x.contains(q); }
extern "C" u32 fast_map32(const vibes::fastmap<u32, u32>& x, u32 q) {
    auto it = x.find(q);
    return it == x.end() ? 0 : it->second;
}
extern "C" u32 map32(const vibes::map<u32, u32>& x, u32 q) {
    auto it = x.find(q);
    return it == x.end() ? 0 : it->second;
}
extern "C" u32 hash_map32(const vibes::unordered_map<u32, u32>& x, u32 q) {
    auto it = x.find(q);
    return it == x.end() ? 0 : it->second;
}
