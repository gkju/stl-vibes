// A program without node handles loads a plugin that uses them. The containers that the program
// filled before share blocks between their elements, so extract() and merge() must refuse, and
// leave everything as it was. Containers that start after that work.
// VIBES_PLUGIN is the path of the plugin, in the program only.
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include <cstdio>
#include <stdexcept>
#include <string>

struct containers {
    vibes::set<char> set{'a', 'b', 'c'};
    vibes::map<int, std::string> map{{1, "a"}, {2, "b"}, {3, "c"}};
    vibes::unordered_set<char> table{'a', 'b', 'c'};
};

#ifdef VIBES_PLUGIN
#include <dlfcn.h>

int main() {
    containers c;
    const std::string* two = &c.map.at(2);
    void* plugin = dlopen(VIBES_PLUGIN, RTLD_NOW);
    if (!plugin) return std::puts(dlerror()), 1;
    int wrong = reinterpret_cast<int (*)(containers&)>(dlsym(plugin, "use_nodes"))(c);
    if (c.set.size() != 1 || !c.set.contains('d') || c.table.size() != 1 || !c.table.contains('d')) ++wrong, std::puts("The set is wrong");
    if (c.map.size() != 3 || &c.map.at(2) != two || *two != "b") ++wrong, std::puts("The map has changed");
    return wrong;
}
#else
template<class C>
int try_all(C& shared, C own, const typename C::key_type& key) {
    const auto size = shared.size();
    int refused = 0;
    try { (void)shared.extract(key); } catch (const std::logic_error&) { ++refused; }
    try { own.merge(shared); } catch (const std::logic_error&) { ++refused; }
    try { shared.merge(own); } catch (const std::logic_error&) { ++refused; }
    if (refused == 3 && shared.size() == size && own.size() == 1) return 0;
    std::printf("%d of 3 refused\n", refused);
    return 1;
}
template<class C>
int start_again(C& shared, C own) {
    shared.clear();
    shared.merge(own);
    if (shared.size() == 1 && own.empty()) return 0;
    std::puts("Doesn't work after clear()");
    return 1;
}
extern "C" __attribute__((visibility("default"))) int use_nodes(containers& c) {
    return try_all(c.set, {'d'}, 'b') + try_all(c.map, {{4, "d"}}, 2) + try_all(c.table, {'d'}, 'b') +
           start_again(c.set, {'d'}) + start_again(c.table, {'d'});
}
#endif
