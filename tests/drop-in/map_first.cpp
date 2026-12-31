// <functional> names std::unordered_map, and ours includes it while <unordered_map> is still being read.
#include <unordered_map>
#include <algorithm>
#include <functional>
#include <string>
std::string text = "one two three", word = "two";
int main() {
    std::unordered_map<int, int> m{{1, 2}};
#if __cplusplus >= 201703L
    if (std::search(text.begin(), text.end(), std::boyer_moore_searcher(word.begin(), word.end())) - text.begin() != 4) return 1;
#endif
    return m.at(1) != 2;
}
