#include "index.hpp"

#include <algorithm>
#include <cstdio>
#include <typeinfo>
#include <vector>

int main() {
    Index index;
    for (const char* w : {"b", "a", "b"}) index.add(w);
    std::vector<int> v(1000);
    for (int i = 0; i < 1000; ++i) v[i] = i * 7919 % 1000;
    std::sort(v.begin(), v.end());
    const bool ours = std::string(typeid(index.words).name()).find("vibes") != std::string::npos;
    std::printf("%s %d %d %d\n", ours ? "ours" : "std", index.words.begin()->second, squares(10).at(9), v[500]);
}
