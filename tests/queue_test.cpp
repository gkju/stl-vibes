#include "queues.h"
#include <iostream>
#include <random>
#include <set>
#include <utility>
using namespace vibes;

static void require(bool test) {
    if (!test) throw std::runtime_error("queue disagrees with multiset");
}
template<class Q>
void fuzz(Q queue, unsigned seed) {
    std::mt19937 rng(seed);
    std::set<std::pair<Key, Id>> oracle;
    Key last = 0;
    auto extract = [&] {
        auto [key, id] = queue.pop();
        require(!oracle.empty() && key == oracle.begin()->first);
        require(oracle.erase({key, id}) == 1);
        last = key;
    };
    for (unsigned i = 0; i < 40000; ++i) {
        if (oracle.empty() || (oracle.size() < 384 && rng()%2)) {
            const Key delta[] = {0, 1, 63, 64, 65, 127, 4095, 4096,
                rng()%129, rng()%10000, Key(1) << 34};
            Key key = last + delta[rng()%std::size(delta)];
            queue.push({key, i});
            oracle.emplace(key, i);
        } else extract();
        require(queue.empty() == oracle.empty());
    }
    while (!oracle.empty()) extract();
    require(queue.empty());
}
int main() {
    // At 50 the older 70 has entered the window. New 100 is in a ring slot
    // numerically before 50. A ring-first policy incorrectly returns 100.
    Window w(64);
    w.push({70,1}); w.push({50,2});
    require(w.pop().key == 50);
    w.push({100,3});
    require(w.pop().key == 70);
    w.push({70,4});
    require(w.pop().key == 70);
    require(w.pop().key == 100);
    for (Id k : {64, 128, 4096, 262144}) fuzz(Window(k), k);
    fuzz(FourHeap{}, 971);
    fuzz(Radix{}, 1234);
    fuzz(Adaptive{}, 4242);
    std::cout << "queue ordering and payloads passed\n";
}
