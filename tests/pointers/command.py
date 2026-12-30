"""Tests the command stl-vibes on small projects.

    command.py <element-pointers> [--compiler c++]
"""

import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

COMMAND = Path(__file__).resolve().parents[2] / "tools" / "stl-vibes"
a = argparse.ArgumentParser()
a.add_argument("tool", type=Path)
a.add_argument("--compiler", default="c++")
o = a.parse_args()

MAIN = """#include <cstdio>
#include <map>
#include <set>
#include <string>
struct names {
    std::map<std::string, int> all;
    bool same(const char* a, const char* b) { return all[a] == all[b]; }
    std::map<int, int> count;
    int* last = nullptr;
    void keep(int k) { last = &count[k]; }
};
int main() {
    std::set<int> s{3, 1, 2};
    names n;
    n.keep(4);
    printf("%zu %d %d\\n", s.size(), n.same("a", "b"), ++*n.last);
}
"""
CMAKE = "cmake_minimum_required(VERSION 3.16)\nproject(small CXX)\nenable_testing()\nadd_executable(small main.cpp)\nadd_test(NAME small COMMAND small)\n"
MAKE = f"bin/small: main.cpp\n\tmkdir -p bin\n\t{Path(o.compiler).name} -o $@ main.cpp\ncheck: bin/small\n\tbin/small\nclean:\n\trm -rf bin\n"
wrong = []


def project(folder, name, build, text):
    here = folder / name
    here.mkdir()
    (here / "main.cpp").write_text(MAIN)
    (here / build).write_text(text)
    (here / ".gitignore").write_text("bin/\n")
    for c in (["init", "-q"], ["add", "-A"], ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "x"]):
        subprocess.run(["git", "-C", here, *c], check=True)

    def run(code, *arguments, says=(), after=()):
        """after comes behind the options, as what follows -- has to."""
        tool = ["--tool", o.tool.resolve()] if arguments[0] in ("check", "switch", "pogo") else []
        r = subprocess.run([sys.executable, COMMAND, *arguments, *tool, *after], cwd=here, capture_output=True, text=True, env={**os.environ, "CXX": shutil.which(o.compiler)})
        text = r.stdout + r.stderr
        shown = f"{name}: stl-vibes {' '.join(map(str, [*arguments, *after]))}"
        if r.returncode != code:
            wrong.append(f"{shown}: exit code {r.returncode}\n{text}")
        for s in says:
            if not re.search(s, text):
                wrong.append(f"{shown} does not say {s!r}\n{text}")
        if "\033" in text or "\r" in text:
            wrong.append(f"{shown}: colours, but this is not a terminal")
        if "Traceback" in text:
            wrong.append(f"{shown}\n{text}")
        return text

    return here, run


def expect(ok, what):
    if not ok:
        wrong.append(what)


def automake(folder):
    """What Automake does too: check compiles a test, and make -n check fails before the first
    build. The Makefile has full paths and uses a file beside the project."""
    here, run = project(folder, "automake", "Makefile", f"""include ../common.mk
bin/small: main.cpp names.hpp
\tmkdir -p bin
\t$(CXX) $(O) -o {folder}/automake/bin/small -I{folder}/automake main.cpp
check:
\t$(MAKE) -f more.mk bin/test
\tbin/test
clean:
\trm -rf {folder}/automake/bin
""".replace("$(CXX)", Path(o.compiler).name))
    (folder / "common.mk").write_text("O = -O1\n")
    (here / "more.mk").write_text(f"bin/test: bin/small\n\t{Path(o.compiler).name} -o bin/test test.cpp\n")
    (here / "names.hpp").write_text("#include <set>\nstruct names { std::set<int> found; };\n")
    (here / "main.cpp").write_text('#include "names.hpp"\nint main() { names n; return n.found.size(); }\n')
    (here / "test.cpp").write_text('#include "names.hpp"\nint main() { names n; n.found.insert(1); return n.found.size() != 1; }\n')
    for c in (["add", "-A"], ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "y"]):
        subprocess.run(["git", "-C", here, *c], check=True)
    own = here / "bin" / "own"
    own.parent.mkdir()
    own.write_text("not from the build")
    run(0, "check", says=["make clean, make -j\\d+, make check", "Can switch 1 of 1"])
    expect(own.exists() and len(list(own.parent.iterdir())) == 1, "check built in the project's folder")
    expect(not list(folder.glob("automake-vibes-copy-*")), "check left its copy")
    link = folder / "link"
    link.symlink_to(here)
    run(0, "switch", link, says=["1 of 1 tests pass(.|\\n)*in 2 source files(.|\\n)*Switched 1 of 1(.|\\n)*undo"])
    run(0, "undo", link, says=["1 file is as it was"])
    run(0, "switch", "--leave", "names.hpp", says=["Switched 0 of 1", "Nothing to switch"])


def cmake(folder):
    here, run = project(folder, "cmake", "CMakeLists.txt", CMAKE)
    summary = [r"3 of 3 containers", r"1 fast +1 fastset", r"2 standard +2 map", r"A reference is kept in last. Not proven to be safe\n +names::count +main.cpp:8", r"Two lookups with \[\] in one expression\n +names::all +main.cpp:6"]
    run(1, "why", says=["Run stl-vibes check"])
    run(1, "time", after=["--", "small"], says=["not switched"])
    run(0, "undo", says=["Nothing to undo"])
    run(0, "check", says=["Can switch", *summary, "Nothing was changed"])
    expect((here / "main.cpp").read_text() == MAIN, "check changed the source")
    expect("vibes::fastset<int> s" in (folder / "cmake-vibes" / "check.patch").read_text(), "check wrote no patch")
    code = r"7 \| bool same\(.*\n +\| +\^~+ +\^~+\n"
    run(0, "why", "all", says=["gets vibes::map, not vibes::fastmap", code, "may insert, which can move the elements"])
    run(0, "why", "count", says=["kept in last", "--accept names::count"])
    run(0, "switch", says=["Test the switched version +1 of 1 tests pass", "Switched", *summary])
    expect("vibes::fastset<int> s" in (here / "main.cpp").read_text(), "switch did not change the source")
    run(1, "switch", says=["already switched. Undo that first, with stl-vibes undo"])
    run(1, "check", says=["switched already"])
    run(0, "why", "main.cpp:6", says=[code]) # The original, though the source has more lines now.
    run(0, "why", "s", says=["vibes::fastset: every pointer"])
    run(1, "why", "nam", says=["No container is called nam. Did you mean one of these\\?\n +names::all"])
    run(0, "time", after=["--", "./small"], says=[r"before, .* now", "Both print the same"])
    run(1, "time", after=["--", "large"], says=["not a program that this project builds", r"\{build\}/small"])
    run(2, "time", after=["--", "'small"], says=["quote is still open"])
    run(0, "undo", says=["1 file is as it was"])
    expect((here / "main.cpp").read_text() == MAIN, "undo did not bring the source back")
    run(0, "switch", "--accept", "names::count", "--accept", "names::all", says=["2 fast", "--accept names::all has no effect"])
    run(0, "undo")
    run(0, "check", "-p", folder / "cmake-vibes" / "original", says=summary)
    (here / "main.cpp").write_text("// \u017c\n\f\n" + MAIN.replace("{ return all[a]", "{ /* \u017c\u00f3\u0142\u0107 */ return all[a]"))
    run(0, "why", "all", says=[code, "It has changed since"])
    run(0, "check", "-p", folder / "cmake-vibes" / "original")
    text = run(0, "why", "all", says=[r" 9 \| bool same"])
    line, marks = re.search(r"  9 (\| bool.*)\n +(\|.*)", text).groups()
    expect(line.index("all[a]") == marks.index("^"), f"why marks the wrong place\n{text}")
    subprocess.run(["git", "-C", here, "checkout", "-q", "."], check=True)


def tests_fail(folder):
    here, run = project(folder, "tests_fail", "CMakeLists.txt", CMAKE.replace("COMMAND small", "COMMAND missing"))
    line = r" +0 of 1 tests pass .*\s+"
    text = lambda words: words.replace(" ", r"\s+")
    run(0, "switch", says=["! Test the original" + line + text("This test fails without our library too, so it says nothing about the switch: small .could not start. No other test passes"),
                           "! Test the switched version" + line + text("No test passed before the switch either"), "Switched 3 of 3"])
    run(0, "undo")
    run(0, "switch", "--test", "false", says=["! Test the original" + line + text("This test command fails without our library too, so it says nothing about the switch: false"),
                                              "! Test the switched version" + line + text("This test command also failed before the switch. It prints the same as before")])


def make(folder):
    here, run = project(folder, "make", "Makefile", MAKE)
    own = here / "bin" / "own"
    own.parent.mkdir()
    own.write_text("not from the build")
    run(0, "check", says=["Can switch 3 of 3", "Copy the project"])
    expect(own.exists() and len(list(own.parent.iterdir())) == 1, "check built in the project's folder")
    run(0, "why", "all", says=["reference to an element"])
    run(0, "switch", says=[r"make  make clean, make -j\d+, make check", "Switched 3 of 3"])
    uses = lambda folder: "vibes::" in subprocess.run(["nm", "-C", folder / "bin" / "small"], capture_output=True, text=True).stdout
    expect(uses(here) and not uses(folder / "make-vibes" / "original-tree"), "time compares a version with itself")
    for program in ("bin/small", "{build}/bin/small", here / "bin" / "small"):
        run(0, "time", after=["--", program], says=["Both print the same"])
    (folder / "make-vibes" / "original-tree" / "start").write_text(f"exec {here}/bin/small\n")
    run(1, "time", after=["--", "./start"], says=["uses files of the switched version"])
    run(0, "undo", says=["1 file is as it was", "compiled files of the switched version are gone too"])
    (here / "Makefile").write_text(MAKE.replace("clean:", "clear:"))
    run(1, "check", says=["no target clean"])
    run(0, "check", "--clean", "make clear", says=["Can switch 3 of 3"])
    (here / "Makefile").unlink()
    run(1, "check", says=["no CMakeLists.txt, Makefile or build.ninja"])
    run(1, "swich", says=["Did you mean switch"])
    run(2, "pogo", says=["which program"])
    run(0, "--help", says=["doctor"])
    run(0, "--version", says=["stl-vibes"])


with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor() as pool:
    for f in [pool.submit(test, Path(t)) for test in (cmake, make, automake, tests_fail)]:
        f.result()
if wrong:
    sys.exit("\n\n".join(wrong))
print("stl-vibes does what is expected.")
