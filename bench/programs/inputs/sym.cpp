// Prints results of the expressions in SymEngine's benchmarks, to compare builds.
#include <symengine/expression.h>
#include <symengine/basic.h>
#include <symengine/add.h>
#include <symengine/pow.h>
#include <symengine/functions.h>
#include <symengine/derivative.h>
#include <symengine/series_generic.h>
#include <symengine/polys/uexprpoly.h>
#include <iostream>
#include <functional>
using namespace SymEngine;
static void show(const char* n, const RCP<const Basic>& b) { const auto s = b->__str__(); std::cout << n << ' ' << s.size() << ' ' << std::hash<std::string>{}(s) << '\n'; }
int main() {
    auto x = symbol("x"), y = symbol("y"), z = symbol("z"), w = symbol("w");
    auto e = pow(add(add(add(x, y), z), w), integer(9)); auto f = expand(mul(e, add(e, w))); show("expand2", f);
    show("diff", expand(f->diff(x))); map_basic_basic m; m[x] = add(y, integer(3)); show("subs", expand(f->subs(m)));
    show("expand7", expand(pow(add(add(pow(x, integer(3)), sin(y)), pow(sqrt(integer(2)), integer(1))), integer(12))));
    auto s = series(mul(sin(x), cos(x)), x, 60); std::cout << s->get_degree() << '\n'; for (auto& p : UnivariateSeries::series(mul(sin(x), cos(x)), "x", 60)->as_dict()) show("series", p.second);
}
