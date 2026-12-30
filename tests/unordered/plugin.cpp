// A program shares hash tables with a plugin that it loads at run time. Each has its own copy of
// what a table without memory points at, so nothing may depend on that address.
// VIBES_PLUGIN is the path of the plugin, in the program only.
#include <vibes/fast_unordered.hpp>
#include <vibes/unordered.hpp>

#include <cstdio>
#include <string>
#include <utility>

struct tables {
    vibes::unordered_set<int> numbers;
    vibes::unordered_set<std::string> texts;
    vibes::unordered_map<int, std::string> names;
    vibes::fast_unordered_set<int> fast_numbers;
    vibes::fast_unordered_map<int, std::string> fast_names;
};
template<class F>
void each(tables& t, F f) { f(t.numbers), f(t.texts), f(t.names), f(t.fast_numbers), f(t.fast_names); }

template<class C>
void add(C& c, int i) {
    if constexpr (requires { typename C::mapped_type; }) c.try_emplace(i, std::to_string(i));
    else if constexpr (requires { c.insert(i); }) c.insert(i);
    else c.insert(std::to_string(i));
}
inline void fill(tables& t, int n) { each(t, [&](auto& c) { for (int i = 0; i < n; ++i) add(c, i); }); }
inline bool holds(tables& t, int n) {
    bool all = true;
    each(t, [&](auto& c) { all = all && c.size() == static_cast<std::size_t>(n); });
    return all;
}

struct functions {
    void (*fill)(tables&, int);
    void (*clear)(tables&);
    void (*take)(tables); // And destroy.
    void (*copy)(tables& to, const tables& from);
};

#ifdef VIBES_PLUGIN
#include <dlfcn.h>

int main() {
    void* plugin = dlopen(VIBES_PLUGIN, RTLD_NOW);
    if (!plugin) return std::puts(dlerror()), 1;
    const functions there = reinterpret_cast<functions (*)()>(dlsym(plugin, "get_functions"))();
    const functions here{fill, [](tables& t) { each(t, [](auto& c) { c.clear(); }); }, [](tables) {}, [](tables& to, const tables& from) { to = from; }};
    int wrong = 0;
    const auto check = [&](bool ok, const char* what, int n) { if (!ok) ++wrong, std::printf("%s, %d elements\n", what, n); };
    for (const auto& [a, b] : {std::pair{here, there}, std::pair{there, here}})
        for (int n : {0, 1, 3, 9, 100}) {
            tables t, u;
            a.fill(t, n);
            b.copy(u, t);
            check(holds(u, n), "copy", n);
            b.clear(t);
            check(holds(t, 0), "clear", n);
            a.fill(t, 50);
            check(holds(t, 50), "fill again", n);
            a.clear(u);
            b.fill(u, n);
            check(holds(u, n), "fill after clear", n);
            a.take(std::move(u));
            b.take(std::move(t));
            b.fill(t, 5);
            check(holds(t, 5), "fill after a move", n);
        }
    return wrong;
}
#else
extern "C" __attribute__((visibility("default"))) functions get_functions() {
    return {fill, [](tables& t) { each(t, [](auto& c) { c.clear(); }); }, [](tables) {}, [](tables& to, const tables& from) { to = from; }};
}
#endif
