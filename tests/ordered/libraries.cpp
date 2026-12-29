// Global containers in one file or library, and extract() and merge() in another. The containers
// are filled before the program starts, by code that doesn't know about the others.
// Built several times: VIBES_PIECE is 1 for the containers, 2 for the handles and 3 for main().
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include <cstdio>
#include <string>
#include <utility>

#if defined(__GNUC__)
#define SEEN __attribute__((visibility("default")))
#else
#define SEEN
#endif

struct SEEN point { // The element types have to be visible to all libraries.
    int x;
    friend bool operator<(const point& a, const point& b) { return a.x < b.x; }
};

// Both files have types of these names, and only one of them uses node handles.
namespace {
struct local {
    int x;
    friend bool operator<(const local& a, const local& b) { return a.x < b.x; }
};
int count_local(bool handles) {
    struct inner { int x; };
    static vibes::set<local> all = {{1}, {2}};
    vibes::map<int, inner> more;
    more[1].x = 5;
#if VIBES_PIECE == 2
    if (handles) return all.extract(local{1}).value().x + more.extract(1).mapped().x + static_cast<int>(all.size());
#endif
    return static_cast<int>(all.size() + more.size()) + handles;
}
}

extern SEEN vibes::set<int> numbers;
extern SEEN vibes::multiset<point> points;
extern SEEN vibes::map<std::string, int> ages;
extern SEEN vibes::unordered_map<int, std::string> names;
SEEN int move_elements();
SEEN int count_elsewhere();

#if VIBES_PIECE == 1
vibes::set<int> numbers = {1, 2, 3};
vibes::multiset<point> points = {{1}, {1}, {2}};
vibes::map<std::string, int> ages = {{"Ada", 36}, {"Kurt", 71}};
vibes::unordered_map<int, std::string> names = {{1, "one"}, {2, "two"}};
int count_elsewhere() { return count_local(false); }
#elif VIBES_PIECE == 2
int move_elements() {
    int wrong = 0;
    const auto check = [&](bool ok, const char* what) { if (!ok) { ++wrong; std::printf("%s\n", what); } };

    const int* two = &*numbers.find(2);
    auto n = numbers.extract(2);
    check(&n.value() == two, "set: extract moved the element");
    n.value() = 9;
    numbers.insert(std::move(n));
    check(&*numbers.find(9) == two && !numbers.contains(2), "set: insert moved the element");

    vibes::multiset<point> more;
    more.insert({7});
    const point* seven = &*more.begin();
    points.merge(more);
    check(points.size() == 4 && more.empty() && &*points.rbegin() == seven, "multiset: merge");

    auto age = ages.extract("Ada");
    age.key() = "Grace";
    ages.insert(std::move(age));
    check(ages.at("Grace") == 36 && ages.size() == 2, "map: a new key");

    const std::string* text = &names.at(1);
    auto name = names.extract(1);
    name.key() = 5;
    names.insert(std::move(name));
    check(&names.at(5) == text && *text == "one", "unordered_map: a new key");
    check(count_local(true) == 7 && count_elsewhere() == 3, "types that are local to a file");
    return wrong;
}
#else
int main() { return move_elements() + (count_local(false) != 3); }
#endif
