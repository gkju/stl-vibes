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

print("\n".join(wrong) or f"All {answers} answers are as expected.")
sys.exit(bool(wrong))
