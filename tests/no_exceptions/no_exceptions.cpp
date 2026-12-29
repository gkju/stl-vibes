// Everything must compile with -fno-exceptions. What would throw ends the program then.
#include "all.hpp"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::_Exit(1);
}

template<class C, class Make>
void try_out(const char* name, Make make) {
    C c;
    for (std::uint32_t i = 0; i < 5000; ++i) c.insert(make(i));
    check(c.size() == 5000, name);
    C copy(c);
    const C moved(std::move(copy));
    check(moved.size() == 5000, name);
    c.clear();
    check(c.empty() && !moved.empty(), name);
}

std::string text(std::uint32_t i) { return "a key too long to fit inside " + std::to_string(i); }

template<template<class...> class Set>
void try_set(const char* name) {
    try_out<Set<std::uint32_t>>(name, [](std::uint32_t i) { return i * 7; });
}
template<template<class...> class Set>
void try_text_set(const char* name) {
    try_set<Set>(name);
    try_out<Set<std::string>>(name, text);
}
template<template<class...> class Map>
void try_map(const char* name) {
    try_out<Map<std::uint32_t, std::uint32_t>>(name, [](std::uint32_t i) { return std::pair<const std::uint32_t, std::uint32_t>(i * 7, i); });
    Map<std::uint32_t, std::uint32_t> m;
    m.insert({1, 2});
    check(m.at(1) == 2, name);
}

struct job { std::uint32_t due; std::string name; };
template<class Queue, class Make>
void try_queue(const char* name, Make make) {
    Queue q;
    for (std::uint32_t i = 0; i < 5000; ++i) q.push(make(i));
    Queue copy(q);
    q.pop();
    check(q.size() == 4999 && copy.size() == 5000, name);
}

} // namespace

int main(int argc, char**) {
    if (argc > 1) {
        std::signal(SIGABRT, [](int) { std::_Exit(0); });
        vibes::unordered_map<int, int> m;
        m.at(1);
        return 1; // It should have ended there.
    }
    try_text_set<vibes::unordered_set>("unordered_set");
    try_text_set<vibes::fast_unordered_set>("fast_unordered_set");
    try_text_set<vibes::fastfast_unordered_set>("fastfast_unordered_set");
    try_text_set<vibes::set>("set");
    try_queue<vibes::priority_queue<std::uint32_t>>("priority_queue", [](std::uint32_t i) { return i * 7; });
    try_queue<vibes::priority_queue<job, std::vector<job>, vibes::by<&job::due>>>("priority_queue", [](std::uint32_t i) { return job{i * 7, text(i)}; });
    try_text_set<vibes::multiset>("multiset");
    try_text_set<vibes::fastset>("fastset");
    try_map<vibes::unordered_map>("unordered_map");
    try_map<vibes::fast_unordered_map>("fast_unordered_map");
    try_map<vibes::map>("map");
    try_out<vibes::uniform_set<std::uint32_t>>("uniform_set", [](std::uint32_t i) { return i * 7; });
    try_out<vibes::dense_set<std::uint32_t>>("dense_set", [](std::uint32_t i) { return i * 7; });

    vibes::unordered_set<std::string> s;
    s.reserve(100);
    s.rehash(1000);

    std::vector<std::uint32_t> v;
    for (std::uint32_t i = 0; i < 300000; ++i) v.push_back(i * 2654435761u);
    vibes::parallel_sort(v.begin(), v.end(), std::less<>{}, 2);
    check(std::is_sorted(v.begin(), v.end()), "parallel_sort");
    std::puts("ok");
}
