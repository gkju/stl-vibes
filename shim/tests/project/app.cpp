#include <algorithm>
#include <vector>

extern "C" int offset(void);
void rank(std::vector<int>& v);
long total(std::vector<int> v);

int main() {
    std::vector<int> v;
    for (int i = 0; i < 1000; ++i) v.push_back(i * 7 % 1000 + offset());
    rank(v);
    return std::is_sorted(v.begin(), v.end()) && total(v) == 500500 ? 0 : 1;
}
