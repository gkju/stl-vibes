#pragma once
// Disjoint sets, from KACTL content/data-structures/UnionFind.h (CC0).
#include <utility>
#include <vector>
struct UnionFind {
    std::vector<int> e;
    explicit UnionFind(int n) : e(n, -1) {}
    int find(int x) { return e[x] < 0 ? x : e[x] = find(e[x]); }
    bool join(int a, int b) {
        a = find(a), b = find(b);
        if (a == b) return false;
        if (e[a] > e[b]) std::swap(a, b);
        e[a] += e[b]; e[b] = a;
        return true;
    }
};
