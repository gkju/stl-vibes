#include <queue>
#include <vibes/priority_queue.hpp>
#include "../sequence/check.hpp"

static_assert(std::is_same_v<std::priority_queue<int>, vibes::priority_queue<int>> == bool(REPLACED));

int main() {
    std::queue<int> fifo;
    fifo.push(1);
    fifo.push(2);
    CHECK(fifo.front() == 1);

    std::priority_queue q(std::greater<int>{}, std::vector{3, 5, 1});
    q.pop();
    CHECK(q.top() == 3);
    std::priority_queue<int, std::deque<int>> other;
    other.push(1);
    other.push(4);
    CHECK(other.top() == 4);
}
