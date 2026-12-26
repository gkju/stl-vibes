// Deterministic inputs: gen <dir>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>
template<class T> void save(const std::string& p, const T& v) {
    auto f = std::fopen(p.c_str(), "wb"); std::fwrite(v.data(), sizeof(v[0]), v.size(), f); std::fclose(f);
}
int main(int, char** argv) {
    const std::string dir = std::string(argv[1]) + "/"; std::mt19937_64 rng(1979);
    { // log lines: client, method, path of varied length, status, bytes
        std::string s; const char* m[] = {"GET", "GET", "GET", "POST", "PUT"}; const int codes[] = {200, 200, 200, 200, 304, 404, 500};
        while (s.size() < 48u << 20) {
            s += "10." + std::to_string(rng() % 256) + "." + std::to_string(rng() % 256) + "." + std::to_string(rng() % 256) + " " + m[rng() % 5] + " /";
            for (auto n = 10 + rng() % 90; n; --n) s += char('a' + rng() % 26);
            s += " " + std::to_string(codes[rng() % 7]) + " " + std::to_string(rng() % 100000) + "\n";
        }
        save(dir + "log.txt", s);
    }
    { // text with repeats, for the match finder
        std::vector<std::string> words; for (int i = 0; i < 4000; ++i) { std::string w; for (auto n = 2 + rng() % 9; n; --n) w += char('a' + rng() % 26); words.push_back(w); }
        std::string s; while (s.size() < 6u << 20) {
            if (s.size() > 5000 && rng() % 40 == 0) { auto at = rng() % (s.size() - 1000); s += s.substr(at, 40 + rng() % 400); }
            else { auto r = rng() % 4000; s += words[r * r / 4000] + " "; }
        }
        save(dir + "text.txt", s);
    }
    std::vector<std::uint32_t> col(8u << 20); for (auto& x : col) x = rng() % 1000000; save(dir + "column.bin", col);
    std::vector<std::int32_t> ids(3u << 20); for (auto& x : ids) x = std::int32_t(rng() % 1000000); save(dir + "ids.bin", ids);
}
