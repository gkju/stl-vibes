"""Runs the tool on programs whose right answers are known: one.cpp and two.cpp
with their `// expect:` comments, every program in cases.cpp, and two programs
in one compile_commands.json.

    check.py <element-pointers> [compiler flags]
"""

import json
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path

here = Path(__file__).resolve().parent
tool, *flags = sys.argv[1:]
# With options that only GCC knows, as they come from CMake.
flags = ["-std=c++20", "-fno-implicit-inline-templates", "-fmodules-ts", "-fmodule-mapper=x.modmap", "-fdeps-format=p1689r5", *flags]
wrong = []


def run(root, *args, errors=False):
    r = subprocess.run([tool, "--json", f"--root={root}", *map(str, args)], capture_output=True, text=True)
    if r.returncode != (2 if errors else 0):
        sys.exit(f"{args[0]}: {r.stderr}")
    return r.stdout


def check(name, wanted, got):
    if wanted != got:
        wrong.append(f"{name}: expected {wanted or 'nothing'}, got {got or 'nothing'}")


# one.cpp and two.cpp
wanted = {}
for path in [here / "shared.hpp", here / "one.cpp", here / "two.cpp"]:
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if m := re.search(r"// expect: (\w+)", line):
            wanted[f"{path.name}:{n}"] = m[1]
sources = [here / "one.cpp", here / "two.cpp"]
output = run(here, *sources, "--", *flags)
got = {}
rank = ["fast", "check", "stable"]
for c in json.loads(output):
    line = c["declared"].rsplit(":", 1)[0]
    got[line] = max(got.get(line, "fast"), c["verdict"], key=rank.index)
for k in sorted(wanted.keys() | got.keys()):
    check(k, wanted.get(k), got.get(k))
if output != run(here, *sources[::-1], "--", *flags):
    wrong.append("The output depends on the order of the files.")
answers = len(wanted)

# Keep a queue out of the choices, even next to an ordered container of the same key type.
with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp, "queues.cpp")
    source.write_text("#include <queue>\n#include <set>\n"
                      "int main() { std::priority_queue<int> q; std::set<int> s; q.push(1); s.insert(q.top()); }\n", encoding="utf-8")
    report = Path(tmp, "report.json")
    run(tmp, "--rewrite", "--pick", f"--report={report}", source, "--", *flags)
    found = {c["name"]: c for c in json.loads(report.read_text(encoding="utf-8"))["containers"]}
    check("Priority queue", "stable", found["q"]["verdict"])
    check("No automatic queue replacement", "std", found["q"]["becomes"])
    check("Set beside the queue", "fast", found["s"]["verdict"])
answers += 3

# cases.cpp
start, *cases = re.split(r"^//# (\S+): (.*)\n", (here / "cases.cpp").read_text(encoding="utf-8"), flags=re.M)
cases = list(zip(cases[::3], cases[1::3], cases[2::3]))
with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(cpu_count()) as pool:

    def case(c):
        file = Path(tmp, c[0] + ".cpp")
        file.write_text(start + c[2], encoding="utf-8")
        place = lambda x: [int(n) for n in x["declared"].split(":")[-2:]]
        return ", ".join(x["verdict"] for x in sorted(json.loads(run(tmp, file, "--", *flags)), key=place))

    for c, answer in zip(cases, pool.map(case, cases)):
        check(c[0], re.sub(r" ?--\S+", "", c[1]), answer)
answers += len(cases)

# Two programs whose files have the same names, and functions with the same names
# that do different things.
change = "for (int i = 0; i < 9; ++i) m[i] = i;"
use = "std::map<int, long> m; long& a = m[1]; grow(m); return static_cast<int>(a);"
files = {
    "quiet/main.cpp": "int main() { return 0; }",
    "quiet/util.cpp": "namespace { void grow(std::map<int, long>&) {} } int f() { " + use + " }",
    "busy/main.cpp": "static void grow(std::map<int, long>& m) { " + change + " } int main() { " + use + " }",
    "busy/util.cpp": "namespace { void grow(std::map<int, long>& m) { " + change + " } } int f() { " + use + " }",
}
with tempfile.TemporaryDirectory() as tmp:
    for name, text in files.items():
        Path(tmp, name).parent.mkdir(exist_ok=True)
        Path(tmp, name).write_text("#include <map>\n" + text + "\n", encoding="utf-8")
    commands = [{"directory": f"{tmp}/{Path(f).parent}", "file": Path(f).name, "arguments": ["c++", *flags, "-c", Path(f).name]} for f in files]
    Path(tmp, "compile_commands.json").write_text(json.dumps(commands), encoding="utf-8")
    got = {c["declared"].split(":")[0]: c["verdict"] for c in json.loads(run(tmp, "-p", tmp))}
    for name in list(files)[1:]:
        check(name, "fast" if name.startswith("quiet") else "stable", got.get(name))
answers += 3

# A program with a file that Clang rejects. What that file may use is not proven.
files = {
    "shared.hpp": "#include <map>\nstruct both { std::map<int, int> m; };\nextern both b;\n",
    "good.cpp": '#include "shared.hpp"\nboth b;\nvoid other();\nint main() { std::map<int, int> mine; mine[1] = 2; b.m[1] = 2; other(); }\n',
    "bad.cpp": '#include "shared.hpp"\nstruct holder { holder(int k) : m(), x(k) { int& a = b.m[k]; b.m[k + 1] = 2; m[a] = 3; } std::map<int, int> m; missing x; };\nvoid other() { holder h(1); }\n',
}
with tempfile.TemporaryDirectory() as tmp:
    for name, text in files.items():
        Path(tmp, name).write_text(text, encoding="utf-8")
    got = {c["name"]: c["verdict"] for c in json.loads(run(tmp, Path(tmp, "good.cpp"), Path(tmp, "bad.cpp"), "--", *flags, errors=True))}
    for name, answer in {"mine": "fast", "both::m": "check", "holder::m": "check"}.items():
        check(f"{name}, with a file that has errors", answer, got.get(name))
answers += 3

# Commands without -std, as CMake writes them if the compiler's default is what the project
# wants. These are read as C++20, but not C files, or files with a standard of their own.
files = {
    "new.cpp": ("c++", [], "#include <bit>\n#include <set>\nint main() { std::set<int> s; return std::endian::native == std::endian::big && s.empty(); }\n"),
    "old.cpp": ("c++", ["-std=c++17"], "#include <set>\n#if __cplusplus > 201703L\n#error\n#endif\nstd::set<int> old;\n"),
    "plain.c": ("cc", [], "int class(int new) { return new; }\n"),
    "forced.cpp": ("c++", ["-x", "c"], "int class(int new) { return new; }\n"),
    "really.c": ("/usr/bin/g++-16", [], "#include <bit>\n#include <set>\nstd::set<std::endian> really;\n"),
    "mode.c": ("clang", ["--driver-mode=g++"], "#include <bit>\n#include <set>\nstd::set<std::endian> mode;\n"),
    "none.cpp": ("c++", ["-x", "none"], "#include <bit>\n#include <set>\nstd::set<std::endian> none;\n"),
    "dashes.cpp": ("c++", [], "#include <bit>\n#include <set>\nstd::set<std::endian> dashes;\n"),
    "objective.m": ("clang", [], "int class(int new) { return new; }\n"),
}
with tempfile.TemporaryDirectory() as tmp:
    for name, (_, _, text) in files.items():
        Path(tmp, name).write_text(text, encoding="utf-8")
    commands = [{"directory": tmp, "file": f, "arguments": [compiler, *more, *(x for x in flags if not x.startswith("-std=")), "-c", *(["--"] if f == "dashes.cpp" else []), f]} for f, (compiler, more, _) in files.items()]
    Path(tmp, "compile_commands.json").write_text(json.dumps(commands), encoding="utf-8")
    got = {c["name"]: c["verdict"] for c in json.loads(run(tmp, "-p", tmp))}
    check("Commands without a standard", {"s": "fast", "old": "fast", "really": "fast", "mode": "fast", "none": "fast", "dashes": "fast"}, got)
    # A header is not in compile_commands.json. Clang's library then writes a command with a --.
    Path(tmp, "new.hpp").write_text("#include <bit>\n#include <set>\ninline bool f() { std::set<std::endian> inside; return inside.empty(); }\n", encoding="utf-8")
    got = {c["name"]: c["verdict"] for c in json.loads(run(tmp, "-p", tmp, Path(tmp, "new.hpp")))}
    check("A header without a command", {"inside": "fast"}, got)
answers += 7

# Clang rejects a vector of an incomplete type here as C++20, and GCC takes it. The program
# is still read as C++20, with the code that is only there then, or only means something else.
start = "#include <map>\n#include <vector>\nstruct part;\nstruct shape { std::vector<part> parts = {}; };\nstruct part { int id; };\n"
more = "template<class M> auto more(M& m, int) -> decltype(m.contains(1), void()) { m[2] = 1; }\ntemplate<class M> void more(M&, long) {}\n"
constant = "#include <type_traits>\ntemplate<class T> concept constant = requires { typename std::bool_constant<(T{}.size(), true)>; };\n"
use = "struct names { std::map<int, int> m; int f() { int& a = m[1]; %s return a; } };\nint main() { shape s; return names().f(); }\n"
for name, text, answer, fails in [
    ("nothing else", start + use % "", "fast", False),
    ("a change", start + use % "m[2] = 1;", "stable", False),
    ("a change as C++20", start + use % "\n#if __cplusplus > 201703L\n m[2] = 1;\n#endif\n", "stable", False),
    ("a change if there is contains()", start + more + use % "more(m, 0);", "stable", False),
    ("a change if vectors work in constant expressions", start + constant + use % "if constexpr (constant<std::vector<int>>) m[2] = 1;", "stable", False),
    ("a vector in a constant expression", start + "static_assert(std::vector<int>(3).size() == 3);\n" + use % "", "fast", False),
    ("a real error", start + use % "" + "int wrong = missing;\n", "check", True),
]:
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp, "main.cpp").write_text(text, encoding="utf-8")
        got = json.loads(run(tmp, Path(tmp, "main.cpp"), "--", *flags, errors=fails))
        check(f"An incomplete type, {name}", answer, got[0]["verdict"])
    answers += 1

# A switched program is C++20, whatever it was before.
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp, "main.cpp").write_text("#include <map>\n" + use.replace("shape s; ", "") % "\n#if __cplusplus > 201703L\n m[2] = 1;\n#endif\n", encoding="utf-8")
    run(tmp, "--rewrite", f"--report={tmp}/report.json", Path(tmp, "main.cpp"), "--", *(x for x in flags if not x.startswith("-std=")), "-std=c++17")
    check("Code for C++20 in a C++17 program", "stable", json.loads(Path(tmp, "report.json").read_text(encoding="utf-8"))["containers"][0]["verdict"])
answers += 1

# Long chains and deep nesting. Each of these took twice as long with every link once.
library = """
#include <map>
#include <string_view>
#include <utility>
#include <vector>
struct list { void* first; list& operator<<(int); list& add(int); list part(int) const; };
struct held { int* p; };
"""


def nest(expression, first, links=60):
    for _ in range(links):
        first = expression.format(first)
    return first


chains = {
    "same object, by operator": "list l; " + nest("{} << m.count(1)", "l") + ";",
    "same object, by name": "list l; list& k = " + nest("{}.add(1)", "l") + "; k.add(2);",
    "new objects": "list l = " + nest("{}.part(1)", "list()") + ";",
    "views": "std::string_view v = " + nest("{}.substr(1)", 'std::string_view("a")') + ";",
    "arguments": "auto a = " + nest("std::min({}, std::make_pair(p, 2))", "std::make_pair(p, 1)") + "; p = a.first;",
    "braces": "p = " + nest("held{{{}}}.p", "p") + ";",
    "braces of a container": "p = " + nest("std::vector<int*>{{{}}}[0]", "p") + ";",
}
with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(cpu_count()) as pool:
    Path(tmp, "library").mkdir()
    Path(tmp, "library", "library.hpp").write_text(library, encoding="utf-8")

    def chain(c):
        root = Path(tmp, c[0].replace(" ", "_"))
        root.mkdir()
        file = root / "chain.cpp"
        # p leads into n through the whole chain, and m has no pointer into it.
        file.write_text(f"#include <library.hpp>\nint main() {{ std::map<int, int> m, n; int* p = &n[1]; {c[1]} m[2] = 1; n[2] = 1; return *p; }}\n", encoding="utf-8")
        try:
            r = subprocess.run([tool, "--json", f"--root={root}", file, "--", *flags, "-isystem", f"{tmp}/library"], capture_output=True, text=True, timeout=100)
        except subprocess.TimeoutExpired:
            return "no answer in 100 seconds"
        return r.stderr if r.returncode else {x["name"]: x["verdict"] for x in json.loads(r.stdout)}

    for c, got in zip(chains, pool.map(chain, chains.items())):
        check(f"A long chain ({c})", {"m": "fast", "n": "stable"}, got)
answers += len(chains)

print("\n".join(wrong) or f"All {answers} answers are as expected.")
sys.exit(bool(wrong))
