#pragma once
// Reads what vibes/record.hpp writes.
#include <vibes/record.hpp>

#include <cstring>
#include <fstream>
#include <stdexcept>

namespace profile {
namespace trace = vibes::trace;
using u64 = std::uint64_t;
using u32 = std::uint32_t;
using trace::call;

struct entry { // One call.
    u64 key; // As an unsigned number in the container's order. Or the number of steps.
    call what;
    bool hit;
};
struct container {
    u32 site = 0;
    u64 made = 0, gone = ~u64{0}; // Moments, counted by the recorder.
    std::vector<entry> calls;
};
struct site {
    std::string name, kind;
    u32 key_bytes = 0, mapped_bytes = 0;
    trace::order order = trace::order::less;
    std::vector<std::size_t> containers; // Indices into recording::containers.
};
struct recording {
    std::vector<site> sites;
    std::vector<container> containers;
    u64 sample = 1;
};

// Throws if the file is no trace or makes no sense. If only its end is missing, because
// the program was killed, the rest is used.
inline recording read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    recording r;
    char magic[sizeof trace::magic];
    const auto get = [&](auto& v) { return static_cast<bool>(in.read(reinterpret_cast<char*>(&v), sizeof v)); };
    if (!in.read(magic, sizeof magic) || std::memcmp(magic, trace::magic, sizeof magic) || !get(r.sample)) throw std::runtime_error(path + " is not a trace");
    std::map<u64, std::size_t> known; // Swaps can give one container calls at two sites; the first wins.
    const auto check = [&](bool good) { if (!good) throw std::runtime_error(path + " is damaged"); };
    constexpr u32 longest = 1 << 20; // The recorder writes texts and blocks that are far shorter.
    check(r.sample > 0);
    trace::block b;
    std::vector<char> bytes;
    while (get(b)) {
        if (b == trace::block::site) {
            trace::site_header h;
            if (!get(h)) break;
            check((h.key_bytes == 0 || h.key_bytes == 4 || h.key_bytes == 8) && h.order <= static_cast<u32>(trace::order::other));
            check(h.site == r.sites.size() && h.name_bytes <= longest && h.kind_bytes <= longest);
            site s;
            s.name.resize(h.name_bytes);
            s.kind.resize(h.kind_bytes);
            if (!in.read(s.name.data(), h.name_bytes) || !in.read(s.kind.data(), h.kind_bytes)) break;
            s.key_bytes = h.key_bytes;
            s.mapped_bytes = h.mapped_bytes;
            s.order = static_cast<trace::order>(h.order);
            r.sites.push_back(s);
        } else if (b == trace::block::end) {
            trace::end_header h;
            if (!get(h)) break;
            check(h.when > h.container);
            if (const auto at = known.find(h.container); at != known.end()) r.containers[at->second].gone = h.when;
        } else {
            trace::calls_header h;
            check(b == trace::block::calls);
            if (!get(h)) break;
            check(h.site < r.sites.size() && h.bytes <= longest);
            bytes.resize(h.bytes);
            if (!in.read(bytes.data(), h.bytes)) break; // The program was killed.
            const auto [at, fresh] = known.try_emplace(h.container, r.containers.size());
            if (fresh) {
                r.containers.push_back({h.site, h.container, ~u64{0}, {}});
                r.sites.at(h.site).containers.push_back(at->second);
            }
            auto& calls = r.containers[at->second].calls;
            const u32 key_bytes = r.sites.at(h.site).key_bytes;
            const u64 flip = r.sites.at(h.site).order != trace::order::greater ? 0 : key_bytes == 8 ? ~u64{0} : (u64{1} << 8 * key_bytes) - 1;
            for (const char *p = bytes.data(), *end = p + bytes.size(); p < end;) {
                const auto first = static_cast<std::uint8_t>(*p++);
                entry e{0, static_cast<call>(first & 15), (first & trace::hit) != 0};
                check((first & 15) <= static_cast<int>(call::back));
                const std::size_t n = trace::has_count(e.what) ? 4 : trace::has_key(e.what) ? key_bytes : 0;
                check(static_cast<std::size_t>(end - p) >= n);
                std::memcpy(&e.key, p, n);
                if (trace::has_key(e.what)) e.key ^= flip;
                p += n;
                calls.push_back(e);
            }
        }
    }
    return r;
}

} // namespace profile
