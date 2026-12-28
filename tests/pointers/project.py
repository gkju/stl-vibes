"""Tests tools/switch.py on small projects: that it switches, tries again without what
does not build, gives up when a test fails, and puts every file back as it was.

    project.py <element-pointers> [--compiler c++]
"""

import argparse
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path

SWITCH = Path(__file__).resolve().parents[2] / "tools" / "switch.py"
p = argparse.ArgumentParser()
p.add_argument("tool", type=Path)
p.add_argument("--compiler", default="c++")
o = p.parse_args()

CMAKE = """cmake_minimum_required(VERSION 3.16)
project(small CXX)
set(CMAKE_CXX_STANDARD 14)
enable_testing()
add_executable(small main.cpp other.cpp)
add_test(NAME small COMMAND small)
"""
# other() has a set of its own, so there is always a second file that can be switched.
FILES = {
    "CMakeLists.txt": CMAKE,
    "names.hpp": "#pragma once\n#include <map>\n#include <string>\nstruct names { std::map<int, std::string> all; };\nint other(int);\n",
    "main.cpp": '#include "names.hpp"\nint main() {\n    names n;\n    for (int i = 0; i < 99; ++i) n.all[i % 30] = "x";\n    return n.all.size() == 30 && other(50) == 50 ? 0 : 1;\n}\n',
    "other.cpp": '#include <set>\n#include "names.hpp"\nint other(int k) {\n    std::set<int> s;\n    for (int i = 0; i < k; ++i) s.insert(i);\n    return static_cast<int>(s.size());\n}\n',
}
wrong = []


class small:
    """A project in git, and what switch.py does with it."""

    def __init__(self, folder, name, **changed):
        self.name, self.folder, self.work = name, folder / name, folder / f"{name}-vibes"
        self.folder.mkdir()
        for f, text in {**FILES, **changed}.items():
            (self.folder / f).write_bytes(text.encode())
        (self.folder / "other.cpp").chmod(0o755) # Also has to stay.
        self.git("init", "-q")
        self.commit()
        self.before = self.state()
        # Defines REAL, which the switching tool does not see, because it reads the
        # commands and not this script. So code for REAL is what only one of them rejects.
        self.compiler = folder / f"{name}-c++"
        self.compiler.write_text(f'#!/bin/sh\nexec {shutil.which(o.compiler)} "$@" -DREAL\n')
        self.compiler.chmod(0o755)

    def git(self, *args):
        subprocess.run(["git", "-C", self.folder, "-c", "user.name=test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args], check=True, capture_output=True)

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-qm", "test")

    def state(self):
        return {str(f.relative_to(self.folder)): (f.read_bytes(), f.stat().st_mode) for f in self.folder.rglob("*") if f.is_file() and ".git" not in f.parts}

    def text(self, file):
        return (self.folder / file).read_text()

    def run(self, *args, cmake=True):
        r = subprocess.run([sys.executable, SWITCH, self.folder, "--tool", o.tool, *args, *(["--", f"-DCMAKE_CXX_COMPILER={self.compiler}"] if cmake else [])], capture_output=True, text=True)
        self.output = r.stdout + r.stderr
        return r.returncode

    def expect(self, what, ok):
        if not ok:
            wrong.append(f"{self.name}: {what}\n{self.output}")

    def undo(self):
        self.expect("--undo fails", self.run("--undo", cmake=False) == 0)
        self.expect("--undo does not bring back the same files", self.state() == self.before)


def plain(tmp):
    s = small(tmp, "plain")
    s.expect("fails", s.run() == 0)
    s.expect("does not switch both files", "vibes::fastmap<" in s.text("names.hpp") and "vibes::fastset<" in s.text("other.cpp"))
    s.expect("does not run the tests", s.output.count("1 of 1 tests pass") == 2)
    s.expect("changes more than the two files", {f for f, x in s.state().items() if x != s.before[f]} == {"names.hpp", "other.cpp"})
    s.expect("switches twice", s.run() != 0 and "already switched" in s.output)
    s.undo()
    s.run("--undo", cmake=False)
    s.expect("undoes twice", "Nothing to undo" in s.output)


def windows_lines(tmp):
    s = small(tmp, "windows_lines", **{f: t.replace("\n", "\r\n") for f, t in FILES.items() if f != "CMakeLists.txt"})
    s.expect("fails", s.run() == 0 and "vibes::fastset<" in s.text("other.cpp"))
    s.undo()


def stable_only(tmp):
    s = small(tmp, "stable_only")
    s.expect("fails", s.run("--stable-only") == 0)
    s.expect("uses other types", "vibes::map<" in s.text("names.hpp") and "vibes::set<" in s.text("other.cpp"))
    s.undo()


def one_file_does_not_build(tmp):
    s = small(tmp, "one_file", **{"other.cpp": FILES["other.cpp"].replace("return", "#ifdef REAL\n    static_assert(std::is_same<decltype(s), std::set<int>>::value, \"\");\n#endif\n    return")})
    s.expect("fails", s.run() == 0)
    s.expect("does not leave out that file only", "Trying again without other.cpp" in s.output and s.text("other.cpp").encode() == s.before["other.cpp"][0] and "vibes::fastmap<" in s.text("names.hpp"))
    s.undo()


def fast_does_not_build(tmp):
    # The file with the error does not change, so nothing says which file to leave out.
    s = small(tmp, "fast", **{"main.cpp": FILES["main.cpp"].replace("int main", "#ifdef REAL\nstatic_assert(std::is_reference<decltype(*names().all.begin())>::value, \"\");\n#endif\nint main")})
    s.expect("fails", s.run() == 0)
    s.expect("does not use the types that follow the standard", "vibes::map<" in s.text("names.hpp") and "vibes::set<" in s.text("other.cpp"))
    s.undo()


def nothing_builds(tmp):
    s = small(tmp, "nothing", **{"main.cpp": FILES["main.cpp"].replace("int main", "#ifdef REAL\nstatic_assert(std::is_same<decltype(names::all), std::map<int, std::string>>::value, \"\");\n#endif\nint main")})
    s.expect("does not fail", s.run() != 0 and "the original files are back" in s.output)
    s.expect("does not bring back the same files", s.state() == s.before)


def a_test_fails(tmp):
    s = small(tmp, "test_fails", **{"main.cpp": FILES["main.cpp"].replace("return", "#ifdef REAL\n    if (!std::is_reference<decltype(*n.all.begin())>::value) return 1;\n#endif\n    return")})
    s.expect("does not fail", s.run() != 0 and "fail now" in s.output)
    s.expect("does not bring back the same files", s.state() == s.before)
    s.expect("does not keep them with --keep", s.run("--keep") == 0 or s.state() != s.before)
    s.undo()


def edited_afterwards(tmp):
    s = small(tmp, "edited")
    s.expect("fails", s.run() == 0)
    mine = s.text("other.cpp") + "// Mine.\n"
    (s.folder / "other.cpp").write_text(mine)
    s.expect("does not say that a file stays", s.run("--undo", cmake=False) != 0 and "other.cpp" in s.output)
    s.expect("overwrites it, or keeps the others", s.text("other.cpp") == mine and s.text("names.hpp").encode() == s.before["names.hpp"][0])


def interrupted(tmp):
    s = small(tmp, "interrupted")
    s.expect("fails", s.run() == 0)
    state = s.work / "state.json"
    state.write_text(state.read_text().split('"files"')[0] + '"files": null}') # As while the files change.
    s.undo()


def not_committed(tmp):
    s = small(tmp, "not_committed")
    (s.folder / "main.cpp").write_text(FILES["main.cpp"] + "// Mine.\n")
    now = s.state()
    s.expect("does not refuse", s.run() != 0 and "main.cpp" in s.output and s.state() == now)


def without_cmake(tmp):
    s = small(tmp, "without_cmake", **{".gitignore": "small\n"})
    build = f"{o.compiler} -std=c++14 -c main.cpp -o ../a.o && {o.compiler} -std=c++14 -c other.cpp -o ../b.o && {o.compiler} ../a.o ../b.o -o ../small"
    s.expect("fails", s.run("--build", build, "--test", "../small", cmake=False) == 0)
    s.expect("does not switch both files", "vibes::fastmap<" in s.text("names.hpp") and "vibes::fastset<" in s.text("other.cpp"))
    s.undo()


tests = [plain, windows_lines, stable_only, one_file_does_not_build, fast_does_not_build, nothing_builds, a_test_fails, edited_afterwards, interrupted, not_committed, without_cmake]
with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(cpu_count()) as pool:
    list(pool.map(lambda t: t(Path(tmp).resolve()), tests))
print("\n".join(wrong) or f"All {len(tests)} projects end up as expected.")
sys.exit(bool(wrong))
