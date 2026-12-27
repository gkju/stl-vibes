// LZW compression, with the dictionary keyed by (code of the prefix, next byte). Uses unordered_map.
// Written from the description at https://en.wikipedia.org/wiki/Lempel%E2%80%93Ziv%E2%80%93Welch
#include "classic.hpp"

std::string make(classic::Rng& rng, int n) {
    std::string s;
    for (const auto& w : classic::text(rng, n / 7 + 1)) s += w + ' ';
    return s;
}

std::vector<int> solve(const std::string& s) {
    dsa::unordered_map<std::uint32_t, int> dictionary;
    std::vector<int> out;
    int code = -1, next = 256; // Codes below 256 are the single bytes.
    for (unsigned char c : s) {
        if (code < 0) { code = c; continue; }
        const auto key = std::uint32_t(code) << 8 | c;
        const auto it = dictionary.find(key);
        if (it != dictionary.end()) code = (*it).second;
        else {
            out.push_back(code);
            dictionary.emplace(key, next++);
            code = c;
        }
    }
    if (code >= 0) out.push_back(code);
    return out;
}
CLASSIC_MAIN
