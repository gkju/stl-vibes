"""Writes random programs that keep pointers into maps and sets and change those
in many ways, lets the tool switch them, and runs them.

    random_programs.py <element-pointers> [--count N] [--seed N] [--cxx COMPILER] [--keep DIR]

No program breaks a rule of the standard. If one behaves differently with our
containers, the tool called a container safe that is not. The programs are built
with VIBES_CHECK_POINTERS and AddressSanitizer, so that using a pointer that
should not have been kept always fails.
"""

import argparse
import random
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path

from together import outputs

START = """
#include <algorithm>
#include <any>
#include <array>
#include <cstdio>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>
#ifndef RANDOM_PROGRAMS
#define RANDOM_PROGRAMS
struct item { long pad = 0; long n = 0; };
inline long sum = 0;
inline int ticks = 0;
inline int fresh() { return 100 + ticks++ % 60; }
inline bool sometimes() { return ticks++ % 3 != 0; }
inline std::string word(int k) { return "a key that is too long to fit " + std::to_string(k); }
inline bool stays(int k) { return k < 9; }
inline bool stays(const std::string& k) { return k.size() < word(10).size(); }
inline long worth(long x) { return x; }
inline long worth(const std::string& x) { return static_cast<long>(x.size()) + x.back(); }
#endif
"""

# Per kind of container: its type, what a pointer points to, ways to name an
# element with key {k} of {c}, and ways to change {c}. Keys below 9 are never erased.
KINDS = [
    dict(type="std::map<int, long>", to="long", key="{k}", iterators=True,
         get=["{c}[{k}]", "{c}.emplace({k}, {k}).first->second", "{c}.try_emplace({k}, {k}).first->second", "{c}.insert({{{k}, {k}}}).first->second"],
         change=["{c}[fresh()] = 1;", "{c}.emplace(fresh(), 2);", "{c}.erase(fresh());", "{c}.insert_or_assign(fresh(), 3);", "for (int i = 100; i < 130; ++i) {c}[i] = i;"]),
    dict(type="std::map<std::string, item>", to="long", key="word({k})", iterators=True,
         get=["{c}[word({k})].n", "{c}.try_emplace(word({k})).first->second.n"],
         change=["{c}[word(fresh())].n = 1;", "{c}.emplace(word(fresh()), item());", "{c}.erase(word(fresh()));", "for (int i = 100; i < 130; ++i) {c}[word(i)].n = i;"]),
    dict(type="std::set<std::string>", to="const std::string", key="word({k})", iterators=True,
         get=["*{c}.insert(word({k})).first", "*{c}.emplace(word({k})).first"],
         change=["{c}.insert(word(fresh()));", "{c}.erase(word(fresh()));", "for (int i = 100; i < 130; ++i) {c}.insert(word(i));"]),
    dict(type="std::unordered_map<int, long>", to="long", key="{k}", iterators=False,
         get=["{c}[{k}]", "{c}.emplace({k}, {k}).first->second", "(*{c}.try_emplace({k}, {k}).first).second"],
         change=["{c}[fresh()] = 1;", "{c}.emplace(fresh(), 2);", "{c}.erase(fresh());", "for (int i = 100; i < 160; ++i) {c}[i] = i;"]),
    # An insertion may end the iterators of std here, so no loops, but what they returned has to last.
    dict(type="std::unordered_set<long>", to="const long", key="{k}", iterators=False,
         get=["*{c}.insert({k}).first", "*{c}.emplace({k}).first"],
         change=["{c}.insert(fresh());", "{c}.erase(fresh());", "for (int i = 100; i < 160; ++i) {c}.insert(i);"]),
    dict(type="std::unordered_set<std::string>", to="const std::string", key="word({k})", iterators=False,
         get=["*{c}.insert(word({k})).first", "*{c}.emplace(word({k})).first"],
         change=["{c}.insert(word(fresh()));", "{c}.erase(word(fresh()));", "for (int i = 100; i < 160; ++i) {c}.insert(word(i));"]),
    dict(type="std::map<int, std::vector<long>>", to="long", key="{k}", iterators=True,
         get=["{c}.try_emplace({k}, 3, 7L).first->second[1]", "*{c}.try_emplace({k}, 3, 7L).first->second.begin()"],
         change=["{c}[fresh()].push_back(1);", "{c}.erase(fresh());", "for (int i = 100; i < 130; ++i) {c}[i].push_back(i);"]),
    # Containers in containers: when the outer one changes, the inner ones move.
    *(dict(type=f"std::{outer}<int, std::{inner}<int, long>>", to="long", key="{k}", iterators=outer == "map", inner=True,
           get=["{c}[{k}][1]", "{c}[{k}].emplace(1, 5).first->second"],
           change=["{c}[fresh()][2] = 1;", "{c}.erase(fresh());", "for (int i = 100; i < 140; ++i) {c}[i][1] = i;"]) for outer in ("map", "unordered_map") for inner in ("map", "unordered_map")),
]

# Things that keep a pointer: declaration, assignment from an element {e}, and
# an expression of the element.
KEEPERS = [
    ("{t}* {n} = &none;", "{n} = &{e};", "*{n}"),
    ("{t}* {n} = &none;", "{t}*& same = {n}; same = &{e};", "*{n}"),
    ("std::vector<{t}*> {n}{{&none}};", "{n}.push_back(&{e});", "*{n}.back()"),
    ("std::vector<{t}*> {n}{{&none}};", "{n}[0] = &{e};", "*{n}[0]"),
    ("std::list<{t}*> {n}{{&none}};", "{n}.insert({n}.end(), &{e});", "*{n}.back()"),
    ("{t}* {n}[2] = {{&none, &none}};", "{n}[ticks % 2] = &{e};", "*{n}[0]"),
    ("std::array<{t}*, 2> {n}{{&none, &none}};", "{n}.fill(&{e});", "*{n}[1]"),
    ("holder {n};", "{n}.p = &{e};", "*{n}.p"),
    ("holder {n};", "{n} = holder{{&{e}}};", "*{n}.p"),
    ("holder {n};", "{n}.set({e});", "{n}.get()"),
    ("holder {n};", "keep({n}, {e});", "{n}.get()"),
    ("holder {n};", "*{n}.where() = &{e};", "*{n}.p"),
    ("auto {n} = std::make_unique<holder>();", "{n}->p = &{e};", "{n}->get()"),
    ("std::pair<{t}*, int> {n}{{&none, 1}};", "{n} = {{&{e}, 2}};", "*{n}.first"),
    ("std::pair<{t}*, int> {n}{{&none, 1}};", "std::tie({n}.first, {n}.second) = std::make_pair(&{e}, 2);", "*{n}.first"),
    ("std::tuple<int, {t}*> {n}{{1, &none}};", "std::get<1>({n}) = &{e};", "*std::get<1>({n})"),
    ("std::optional<std::reference_wrapper<{t}>> {n}{{none}};", "{n} = {e};", "{n}->get()"),
    ("std::reference_wrapper<{t}> {n} = none;", "{n} = std::ref({e});", "{n}.get()"),
    ("std::function<{t}&()> {n} = []() -> {t}& {{ return none; }};", "{n} = [&x = {e}]() -> {t}& {{ return x; }};", "{n}()"),
    ("std::map<int, {t}*> {n}{{{{1, &none}}}};", "{n}[1] = &{e};", "*{n}.at(1)"),
    ("std::variant<int, {t}*> {n} = &none;", "{n} = &{e};", "*std::get<1>({n})"),
    ("std::any {n} = &none;", "{n} = &{e};", "*std::any_cast<{t}*>({n})"),
    ("const void* {n} = &none;", "{n} = &{e};", "*static_cast<const {t}*>({n})"),
    ("static {t}* {n}; {n} = &none;", "{n} = &{e};", "*{n}"),
    ("global = &none;", "global = &{e};", "*global"),
    ("holder::shared = &none;", "holder::shared = &{e};", "*holder::shared"),
    ("{t}* {n} = &none;", "[&] {{ {n} = &{e}; }}();", "*{n}"),
    ("{t}* {n} = &none;", "point({n}, {e});", "*{n}"),
    ("{t}* {n} = &none;", "std::swap({n}, *std::make_unique<{t}*>(&{e}));", "*{n}"),
    ("{t}* {n} = &none;", "std::exchange({n}, &{e});", "*{n}"),
    ("{t}* {n} = &none;", "{n} = sometimes() ? &{e} : {n};", "*{n}"),
    ("{t}* {n} = &none;", "{n} = std::addressof(through({e}));", "*{n}"),
    ("{t}* {n} = &none;", "try {{ {n} = &{e}; throw 1; }} catch (int) {{}}", "*{n}"),
]

# Ways to run a change {x} of {c}. {f} is a name that is free.
ROUTES = [
    "{x}",
    "{x}",
    "if (sometimes()) {{ {x} }}",
    "[&] {{ {x} }}();",
    "{{ auto& {f} = {c}; {y} }}",
    "{{ auto* {f} = &{c}; grow(*{f}); }}",
    "grow({c});",
    "grow_pointer(&{c});",
    "grow_void(&{c});",
    "grow_template({c});",
    "view{{{c}}}.grow();",
    "{{ view {f}{{{c}}}; {f}.grow(); }}",
    "{{ pointer_view {f}{{&{c}}}; {f}.grow(); }}",
    "{{ at_end {f}{{{c}}}; }}",
    "{{ std::function<void()> {f} = [&] {{ {x} }}; {f}(); }}",
    "{{ auto {f} = std::bind(grow, std::ref({c})); {f}(); }}",
    "std::invoke(grow, {c});",
    "table[ticks % 2]({c});",
    "{{ derived {f}; run({f}, {c}); }}",
    "{{ std::unique_ptr<base> {f} = std::make_unique<derived>(); {f}->grow({c}); }}",
    "{{ std::array {f}{{1, 2}}; std::for_each({f}.begin(), {f}.end(), [&](int) {{ {x} }}); }}",
    "{{ std::array {f}{{3, 1, 2}}; std::sort({f}.begin(), {f}.end(), [&](int one, int two) {{ {x} return one < two; }}); }}",
    "{{ std::vector<{m}*> {f}{{&{c}}}; for (auto* i : {f}) grow(*i); }}",
    "{{ std::pair<{m}*, int> {f}{{&{c}, 1}}; grow(*{f}.first); }}",
    "{{ std::reference_wrapper<{m}> {f} = {c}; grow({f}); }}",
    "{{ std::shared_ptr<int> {f}(new int, [&](int* gone) {{ delete gone; {x} }}); }}",
    "{{ {m} {f} = std::move({c}); {c} = std::move({f}); }}",
    "{{ {m} {f}; {f}.swap({c}); std::swap({f}, {c}); }}",
    "{{ std::vector<{m}> {f}(1); {f}[0].swap({c}); {f}.resize(40); {c}.swap({f}[0]); }}",
    "try {{ {x} throw 1; }} catch (int) {{}}",
]
SLOW_ROUTES = ["std::thread([&] {{ {x} }}).join();", "std::thread(grow, std::ref({c})).join();"]


class writer:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.kind = self.r.choice(KINDS)
        self.names = 0
        self.out = []

    def name(self, start):
        self.names += 1
        return f"{start}{self.names}"

    def element(self, c):
        return self.r.choice(self.kind["get"]).format(c=c, k=self.r.randrange(9))

    def change(self, c):
        r = self.r
        inner = r.choice(self.kind["change"])
        f = self.name("t")
        route = r.choice(ROUTES if r.random() < 0.97 else SLOW_ROUTES)
        return route.format(x=inner.format(c=c), y=inner.format(c=f), c=c, f=f, m=self.kind["type"])

    def use(self, e):
        return self.r.choice(["sum += worth({e});", "sum += worth({e});", "show({e});", "if (sometimes()) sum += worth({e});", "[&] {{ sum += worth({e}); }}();"]).format(e=e)

    # Statements that may use the containers and the variables that keep pointers.
    def block(self, containers, keepers, depth, n):
        r = self.r
        lines = []
        for _ in range(n):
            what = r.random()
            c = r.choice(containers)
            if what < 0.30:
                lines.append(self.change(c))
            elif what < 0.50 and keepers:
                name, k = r.choice(keepers)
                lines.append("{ " + k[1].format(n=name, e=self.element(c), t=self.kind["to"]) + " }")
            elif what < 0.70 and keepers:
                name, k = r.choice(keepers)
                lines.append(self.use(k[2].format(n=name, t=self.kind["to"])))
            elif what < 0.76 and keepers:
                name, k = r.choice(keepers)
                lines.append("{ " + k[1].format(n=name, e="none", t=self.kind["to"]) + " }")
            elif what < 0.82:
                lines.append(self.use(self.element(c)))
            elif depth < 3:
                lines += self.nested(containers, keepers, depth, c)
        return lines

    def nested(self, containers, keepers, depth, c):
        r = self.r
        inside = lambda more=(): ["    " + x for x in self.block(containers, [*keepers, *more], depth + 1, r.randrange(1, 4))]
        shape = r.randrange(9)
        n = self.name("x")
        if self.kind.get("inner") and r.random() < 0.5: # Walk through an inner one, which itself does not change.
            k = r.randrange(9)
            walk = r.choice([[f"for (auto& [a{n}, b{n}] : {c}[{k}]) {{", *inside(), f"    sum += a{n} + b{n};", "}"],
                             ["{", f"    auto {n} = {c}[{k}].begin();", *inside(), f"    sum += {n}->first;", "}"],
                             ["{", f"    auto& {n} = {c}[{k}];", *inside(), f"    for (const auto& [a, b] : {n}) sum += a + b;", "}"]])
            return ["{", f"    {c}[{k}][1];", *["    " + x for x in walk], "}"]
        if shape == 0:
            return [f"for (int {n} = 0; {n} < 3; ++{n}) {{", *inside(), "}"]
        if shape == 1:
            return ["if (sometimes()) {", *inside(), "} else {", *inside(), "}"]
        if shape in (2, 3):  # A reference
            reference = (n, ("", "", "{n}"))
            return ["{", f"    auto& {n} = {self.element(c)};", *[x for x in inside() if True], "    " + r.choice([self.use(n), "", self.change(c)]), "}"] if r.random() < 0.7 else \
                   ["{", f"    guard {n}({self.element(c)});", *inside(), "}"]
        if shape == 4 and self.kind["iterators"]:
            e = f"{n}->first" if "map" in self.kind["type"] else f"*{n}"
            find = f"{c}.find({self.kind['key'].format(k=r.randrange(9))})"
            return ["{", f"    auto {n} = {find};", *inside(), f"    if ({n} != {c}.end()) sum += worth({e});", "}"]
        if shape == 5 and self.kind["iterators"]:
            key = f"{n}.first" if "map" in self.kind["type"] else n
            change = ["    if (ticks > 900) break;", f"    if (stays({key})) {{ {self.change(c)} }}"] if r.random() < 0.6 else [] # Must not erase the one it is at.
            return [f"for (const auto& {n} : {c}) {{", "    sum += 1;", *change, "}"]
        if shape == 6:
            return ["[&] {", *inside(), "}();"]
        if shape == 7:
            return ["switch (ticks % 3) {", "case 0: {", *inside(), "    [[fallthrough]];", "}", "case 1: {", *inside(), "    break;", "}", "default: break;", "}"]
        return ["try {", *inside(), "    if (sometimes()) throw 1;", "} catch (int) {", *inside(), "}"]

    def program(self):
        r, kind = self.r, self.kind
        m, t = kind["type"], kind["to"]
        value = 'word(0)' if "string" in t else "5"
        out = [f"inline {t} none = {value};", f"inline {t}* global = &none;",
               f"struct holder {{\n    {t}* p = &none;\n    inline static {t}* shared = &none;\n    void set({t}& x) {{ p = &x; }}\n    {t}& get() const {{ return *p; }}\n    {t}** where() {{ return &p; }}\n}};",
               f"struct guard {{\n    {t}& r;\n    explicit guard({t}& x) : r(x) {{}}\n    ~guard() {{ sum += worth(r); }}\n}};",
               f"void keep(holder& h, {t}& x) {{ h.p = &x; }}", f"void point({t}*& p, {t}& x) {{ p = &x; }}", f"{t}& through({t}& x) {{ return x; }}", f"void show(const std::remove_const_t<{t}>& x) {{ sum += worth(x); }}",
               f"void grow({m}& c) {{ " + r.choice(kind["change"]).format(c="c") + " }", f"void rest({m}&) {{}}", f"void grow_pointer({m}* c) {{ grow(*c); }}", f"void grow_void(void* c) {{ grow(*static_cast<{m}*>(c)); }}",
               "template<class T> void grow_template(T& c) { " + r.choice(kind["change"]).format(c="c") + " }",
               f"struct view {{\n    {m}& c;\n    void grow() {{ " + r.choice(kind["change"]).format(c="c") + " }\n};",
               f"struct pointer_view {{\n    {m}* c;\n    void grow() {{ " + r.choice(kind["change"]).format(c="(*c)") + " }\n};",
               f"struct at_end {{\n    {m}& c;\n    ~at_end() {{ grow(c); }}\n}};", f"void (*const table[])({m}&) = {{grow, rest}};",
               f"struct base {{\n    virtual ~base() = default;\n    virtual void grow({m}&) {{}}\n}};", f"struct derived : base {{\n    void grow({m}& c) override {{ " + r.choice(kind["change"]).format(c="c") + " }\n};",
               f"void run(base& b, {m}& c) {{ b.grow(c); }}",
               f"struct owner {{\n    {m} c;\n    {t}* kept = &none;\n    {t}& get() {{ return {self.element('c')}; }}\n    void work() {{"]
        member = ("kept", ("", "{n} = &{e};", "*{n}"))
        out += ["        " + x for x in self.block(["c"], [member], 1, r.randrange(1, 5))] + ["    }", "};", f"inline {m} everywhere;", f"{m}& found() {{", f"    static {m} c;", "    return c;", "}"]
        # Helpers
        helpers = []
        for i in range(r.randrange(3)):
            k = r.choice(KEEPERS[:9])
            out.append(f"void helper{i}({m}& a, {m}& b, holder& h) {{")
            out += ["    " + x for x in [k[0].format(n="k", t=t), *self.block(["a", "b"], [("h", ("", "{n}.p = &{e};", "*{n}.p")), ("k", k)], 1, r.randrange(2, 5))]] + ["}"]
            helpers.append(f"helper{i}({{}}, {{}}, h);")
        # The program itself
        homes = [("{m} {n};", "{n}"), ("{m} {n};", "{n}"), ("owner {n};", "{n}.c"), ("auto {n} = std::make_unique<owner>();", "{n}->c"), ("std::vector<{m}> {n}(3);", "{n}[1]"), ("auto {n} = std::make_unique<{m}>();", "(*{n})"),
                 ("std::array<{m}, 2> {n};", "{n}[0]"), ("std::pair<int, {m}> {n};", "{n}.second"), ("everywhere.clear();", "everywhere"), ("found().clear();", "found()")]
        out += ["long run() {", "    sum = 0, ticks = 0, none = " + value + ";", "    global = holder::shared = &none;" ] if "const" not in t else ["long run() {", "    sum = 0, ticks = 0;"]
        body, containers, keepers = [], [], []
        for _ in range(r.choice([1, 1, 2])):
            n, (d, e) = self.name("c"), r.choice(homes)
            body.append(d.format(m=m, n=n))
            containers.append(e.format(n=n))
            if d.startswith("owner"):
                helpers.append(f"{n}.work();")
        for _ in range(r.choice([0, 1, 1, 2])):
            n, k = self.name("k"), r.choice(KEEPERS)
            body.append(k[0].format(n=n, t=t))
            keepers.append((n, k))
        body.append("holder h;")
        if helpers:
            keepers.append(("h", ("", "{n}.p = &{e};", "*{n}.p")))
        for _ in range(r.randrange(2, 5)):
            body += self.block(containers, keepers, 0, r.randrange(1, 4))
            if helpers and r.random() < 0.6:
                body.append(r.choice(helpers).format(r.choice(containers), r.choice(containers)))
        # Pointers in objects that outlive the containers are not used again.
        out += ["    " + x for x in body] + ["    (void)h;", "    return sum;", "}"]
        return "\n".join(self.needed(out)) + "\n"

    # Without the helpers that nothing uses, since the tool would have to judge them too.
    @staticmethod
    def needed(out):
        while True:
            text = "\n".join(out)
            gone = [x for x in out for m in [re.match(r"(?:void|struct|template<class T> void) (?:\(\*const )?(\w+)", x)] if m and x.rstrip().endswith(("}", "};")) and len(re.findall(rf"\b{m[1]}\b", text)) == len(re.findall(rf"\b{m[1]}\b", x))]
            if not gone:
                return out
            out = [x for x in out if x not in gone]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("tool")
    p.add_argument("--count", type=int, default=60)
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--cxx", default="c++")
    p.add_argument("--keep", type=Path)
    a = p.parse_args()
    include = Path(__file__).resolve().parents[2] / "include"
    tmp = a.keep or Path(tempfile.mkdtemp())
    shutil.rmtree(tmp, ignore_errors=True)
    seeds = range(a.seed, a.seed + a.count)

    def write(seed):
        text = START + f"namespace p{seed} {{\n" + writer(seed).program().replace("const const ", "const ") + f'}}\nvoid run{seed}() {{ std::printf("%ld", p{seed}::run()); }}\n'
        for d in ("std", "ours"):
            f = tmp / d / f"p{seed}" / "p.cpp"
            f.parent.mkdir(parents=True)
            f.write_text(text, encoding="utf-8")
        r = subprocess.run([a.tool, "--apply", f"--root={f.parent}", str(f), "--", "-std=c++20", f"-I{include}"], capture_output=True, text=True)
        changed = f.read_text(encoding="utf-8")
        return r.returncode and r.stderr or "", len(re.findall(r"vibes::fast", changed)), len(re.findall(r"std::(?:unordered_)?(?:map|set)<", text))

    with ThreadPoolExecutor(cpu_count()) as pool:
        switched = dict(zip(seeds, pool.map(write, seeds)))
        errors = [f"{s}: {e}" for s, (e, *_) in switched.items() if e]
        if errors:
            sys.exit("Nothing was compared, because this script wrote programs that do not compile:\n" + "\n".join(errors[:5]))

    results = {}
    for d, flags in (("std", []), ("ours", ["-DVIBES_CHECK_POINTERS"])):
        results[d] = outputs(tmp / d, [(s, f"p{s}/p.cpp", f"run{s}") for s in seeds], a.cxx, [f"-I{include}", *flags])
    broken = [s for s in seeds if not re.fullmatch(r"-?\d+", results["std"][s])]
    wrong = [s for s in seeds if s not in broken and results["std"][s] != results["ours"][s]]
    for s in broken:
        print(f"{s}: a mistake in this script, {results['std'][s]}")
    for s in wrong:
        print(f"{s}: {results['std'][s]} with std, {results['ours'][s]} after switching")
    fast = sum(1 for _, n, _ in switched.values() if n)
    print(f"{a.count} programs, {fast} with a fast type, {len(wrong)} wrong")
    if not a.keep:
        shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(bool(wrong or broken))


if __name__ == "__main__":
    main()
