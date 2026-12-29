#include "index.hpp"

void Index::add(const std::string& word) { ++words[word]; }

std::map<int, int> squares(int n) {
    std::map<int, int> m;
    for (int i = 0; i < n; ++i) m[i] = i * i;
    return m;
}
