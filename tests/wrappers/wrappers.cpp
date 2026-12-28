#include <vibes/any.hpp>
#include <vibes/function.hpp>
#include "../sequence/check.hpp"

#include <any>
#include <array>
#include <functional>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <vector>

// Counts live objects and heap allocations, and throws from copies on request.
int live = 0, throw_in = -1;
std::size_t allocations = 0;

[[gnu::noinline]] void* operator new(std::size_t n) {
    ++allocations;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* p) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete(void* p, std::size_t) noexcept { std::free(p); }

template<std::size_t Size, bool SafeMove = true>
struct tracked {
    int id;
    const tracked* self = this; // Finds an object that was moved as plain bytes.
    std::array<unsigned char, Size - 16> rest{};
    explicit tracked(int i) : id(i) { ++live; }
    tracked(const tracked& o) : id(o.id) {
        if (throw_in >= 0 && throw_in-- == 0) throw 7;
        ++live;
    }
    tracked(tracked&& o) noexcept(SafeMove) : id(std::exchange(o.id, -1)) { ++live; }
    ~tracked() { CHECK(self == this); --live; }
    int operator()(int x) const { CHECK(self == this); return id + x; }
};
using small = tracked<32>;
using large = tracked<40>;
using risky = tracked<24, false>;

struct alignas(32) aligned {
    int id;
    int operator()(int x) const { CHECK(reinterpret_cast<std::uintptr_t>(this) % 32 == 0); return id + x; }
};

// The same random steps on ours and on std's.
template<class Ours, class Std, class Make, class Same>
void steps(Make make, Same same) {
    std::mt19937 rng(3);
    std::vector<Ours> a(6);
    std::vector<Std> b(6);
    for (int step = 0; step < 60000; ++step) {
        const auto i = rng() % 6, j = rng() % 6;
        const int id = rng() % 1000;
        switch (rng() % 8) {
        case 0: case 1: make(rng() % 7, id, [&](auto v) { a[i] = v; b[i] = v; }); break;
        case 2: a[i] = a[j]; b[i] = b[j]; break;
        case 3: if (i != j) { a[i] = std::move(a[j]); b[i] = std::move(b[j]); a[j] = Ours(); b[j] = Std(); } break;
        case 4: swap(a[i], a[j]); swap(b[i], b[j]); break;
        case 5: a[i] = Ours(); b[i] = Std(); break;
        case 6: { Ours x(a[i]); Ours y(std::move(x)); a[j] = y; b[j] = b[i]; break; }
        case 7: { // A copy that throws leaves both as they were.
            throw_in = 0;
            bool ours = false, theirs = false;
            try { a[i] = a[j]; } catch (int) { ours = true; }
            throw_in = 0;
            try { b[i] = b[j]; } catch (int) { theirs = true; }
            throw_in = -1;
            CHECK(ours == theirs);
            break;
        }
        }
        CHECK(same(a[i], b[i]) && same(a[j], b[j]));
    }
}

void random_steps() {
    const auto make = [](unsigned kind, int id, auto use) {
        switch (kind) {
        case 0: use(small(id)); break;
        case 1: use(large(id)); break;
        case 2: use(risky(id)); break;
        case 3: use(aligned{id}); break;
        case 4: use([id](int x) { return id + x; }); break;
        case 5: use([p = std::make_shared<int>(id)](int x) { return *p + x; }); break;
        case 6: use([v = std::array<long, 4>{id}](int x) { return static_cast<int>(v[0] + v[3]) + x; }); break;
        }
    };
    steps<vibes::function<int(int)>, std::function<int(int)>>(make, [](auto& a, auto& b) {
        return a.target_type() == b.target_type() && bool(a) == bool(b) && (!a || a(5) == b(5));
    });
    CHECK(live == 0);
    steps<vibes::any, std::any>(make, [](auto& a, auto& b) {
        if (a.type() != b.type() || a.has_value() != b.has_value()) return false;
        if (auto* p = vibes::any_cast<small>(&a)) return p->id == std::any_cast<small>(&b)->id && p->self == p;
        if (auto* p = vibes::any_cast<large>(&a)) return p->id == std::any_cast<large>(&b)->id && p->self == p;
        if (auto* p = vibes::any_cast<risky>(&a)) return p->id == std::any_cast<risky>(&b)->id && p->self == p;
        return true;
    });
    CHECK(live == 0);
}

int twice(int x) { return 2 * x; }
struct widget { int v = 4; int get(int x) const { return v + x; } };

void functions() {
    vibes::function<int(int)> f;
    CHECK(!f && f == nullptr && !(nullptr != f) && f.target_type() == typeid(void));
    try { f(1); CHECK(false); } catch (const std::bad_function_call&) {}
    f = twice;
    CHECK(f(4) == 8 && *f.target<int (*)(int)>() == twice && !f.target<int>());
    f = static_cast<int (*)(int)>(nullptr);
    CHECK(!f);
    f = std::function<int(int)>();
    CHECK(!f);
    f = vibes::function<long(long)>();
    CHECK(!f);
    f = std::function<int(int)>(twice);
    CHECK(f(3) == 6);
    f = nullptr;
    CHECK(!f);
    vibes::function<int(const widget&, int)> member = &widget::get;
    CHECK(member(widget{}, 3) == 7);
    vibes::function<int(const widget&)> field = &widget::v;
    CHECK(field(widget{}) == 4);
    int count = 0;
    auto counter = [&count, n = 0]() mutable { count = ++n; };
    vibes::function<void()> r = std::ref(counter);
    r(); r(); counter();
    CHECK(count == 3);
    vibes::function<void()> drop = [] { return 5; };
    drop();
    vibes::function<std::unique_ptr<int>(std::unique_ptr<int>, std::string&, std::string)> moves =
        [](std::unique_ptr<int> p, std::string& s, std::string t) { s += t; ++*p; return p; };
    std::string text = "a";
    CHECK(*moves(std::make_unique<int>(1), text, "b") == 2 && text == "ab");
    vibes::function<int(int)> factorial = [&](int n) { return n ? n * factorial(n - 1) : 1; };
    CHECK(factorial(5) == 120);
    vibes::function from_pointer = twice;
    vibes::function from_lambda = [](double x) { return x / 2; };
    static_assert(std::is_same_v<decltype(from_pointer), vibes::function<int(int)>>);
    static_assert(std::is_same_v<decltype(from_lambda), vibes::function<double(double)>>);
    static_assert(!std::is_constructible_v<vibes::function<int(int)>, std::string>);
    static_assert(!std::is_constructible_v<vibes::function<void()>, decltype([p = std::unique_ptr<int>()] {})>);
    static_assert(std::is_nothrow_move_constructible_v<vibes::function<void()>> && sizeof(vibes::function<void()>) == 48);
    std::function<int(int)> back = factorial;
    CHECK(back(4) == 24);
}

constinit vibes::any global;

void anys() {
    CHECK(!global.has_value());
    vibes::any a;
    CHECK(!a.has_value() && a.type() == typeid(void) && !vibes::any_cast<int>(&a));
    a = 5;
    CHECK(vibes::any_cast<int>(a) == 5 && !vibes::any_cast<long>(&a));
    try { (void)vibes::any_cast<long>(a); CHECK(false); } catch (const std::bad_any_cast&) {}
    vibes::any_cast<int&>(a) = 6;
    CHECK(vibes::any_cast<const int&>(std::as_const(a)) == 6);
    a = "text";
    CHECK(a.type() == typeid(const char*));
    a = std::string("longer than a short string is");
    const std::string taken = vibes::any_cast<std::string&&>(std::move(a));
    CHECK(taken.size() == 29 && vibes::any_cast<std::string>(&a));
    CHECK(a.emplace<std::vector<int>>({1, 2, 3}).size() == 3 && vibes::any_cast<std::vector<int>&>(a)[2] == 3);
    auto b = vibes::make_any<std::vector<int>>(4, 9);
    CHECK(vibes::any_cast<std::vector<int>>(b).size() == 4);
    b = vibes::make_any<std::vector<int>>({1, 2});
    CHECK(vibes::any_cast<std::vector<int>>(b).size() == 2);
    vibes::any nested(std::in_place_type<vibes::any>, b);
    CHECK(nested.type() == typeid(vibes::any) && vibes::any_cast<vibes::any>(nested).type() == b.type());
    vibes::any outer(std::in_place_type<std::vector<vibes::any>>, 1, b);
    outer = std::move(vibes::any_cast<std::vector<vibes::any>&>(outer)[0]); // Part of what the assignment destroys.
    CHECK(vibes::any_cast<std::vector<int>>(outer).size() == 2);
    a.reset();
    CHECK(!a.has_value());
    static_assert(!std::is_constructible_v<vibes::any, std::unique_ptr<int>>);
    static_assert(std::is_nothrow_move_constructible_v<vibes::any> && sizeof(vibes::any) == 40);
}

void no_allocation() {
    auto p = std::make_shared<int>(1);
    long x = 1, y = 2, z = 3, w = 4;
    const auto before = allocations;
    vibes::function<long()> f = [&x, &y, &z, &w] { return x + y + z + w; };
    vibes::function<long()> g = [p] { return *p; };
    vibes::any a = std::string("short"), b = std::vector<int>();
    auto f2 = f;
    auto a2 = a;
    CHECK(f2() == 10 && g() == 1 && vibes::any_cast<std::string&>(a2) == "short");
    CHECK(allocations == before);
}

int main() {
    random_steps();
    functions();
    anys();
    no_allocation();
}
