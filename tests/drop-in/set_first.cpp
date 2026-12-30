// <unordered_set> before everything else. Our header needs <functional>, which has <unordered_map> in it.
#include <unordered_set>
#include <unordered_map>

int main() {
    std::unordered_set<int> s{1, 2, 2};
    std::unordered_multimap<int, int> m{{1, 1}, {1, 2}};
    return s.size() == 2 && m.count(1) == 2 ? 0 : 1;
}
