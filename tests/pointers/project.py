"""Tests tools/switch.py on small projects: that it switches, tries again without what
does not build, gives up when a test fails, and puts every file back as it was.

    project.py <element-pointers> [--compiler c++]
"""

import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path

SWITCH = Path(__file__).resolve().parents[2] / "tools" / "switch.py"
p = argparse.ArgumentParser()
p.add_argument("tool", type=Path)
p.add_argument("--compiler", default="c++")
o = p.parse_args()
by_name = Path(o.compiler).name # Builds without CMake are only seen if they call the compiler like this.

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

    def __init__(self, folder, name, files={}, **changed):
        self.name, self.folder, self.work = name, folder / name, folder / f"{name}-vibes"
        self.folder.mkdir()
        for f, text in {**FILES, **changed, **files}.items():
            (self.folder / f).parent.mkdir(exist_ok=True)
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

    def run(self, *args, cmake=True, start=(SWITCH,), **env):
        r = subprocess.run([sys.executable, *start, self.folder, "--tool", o.tool, *args, *(["--", f"-DCMAKE_CXX_COMPILER={self.compiler}"] if cmake else [])], capture_output=True, text=True, env={**os.environ, **env})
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


MORE_TESTS = """add_test(NAME bad COMMAND ${CMAKE_COMMAND} -E false)
add_test(NAME slow COMMAND ${CMAKE_COMMAND} -E sleep 30)
set_tests_properties(slow PROPERTIES TIMEOUT 4)
add_test(NAME off COMMAND small)
set_tests_properties(off PROPERTIES DISABLED TRUE)
"""


def tests_fail_before(tmp):
    s = small(tmp, "fail_before", **{"CMakeLists.txt": CMAKE + MORE_TESTS})
    at_once = "import sys; sys.path.insert(0, sys.argv.pop(1)); import switch; switch.plain.quiet = 2; switch.main()" # Not after a minute.
    s.expect("fails", s.run(start=("-B", "-c", at_once, SWITCH.parent)) == 0 and "vibes::" in s.text("names.hpp"))
    s.expect("does not warn", re.search(r"    1 of 4 tests pass, 1 skipped\n    WARNING: These 2 tests fail without our library too, so they say nothing about the switch:\n +bad\n +slow \(stopped after 4 seconds\)\n +The output of CTest", s.output))
    s.expect("does not say which test runs", len(re.findall(r"Still testing after \d seconds, 3 of 4 tests are done. Running now: slow \(for \d seconds?, stopped after 4 seconds\)", s.output)) == 1)
    s.expect("does not say it again after the switch", "    1 of 4 tests pass, 2 skipped\n    Skipped, because it hit the time limit before the switch: slow\n    One of them failed before the switch too" in s.output.split("Testing the switched")[1])
    s.undo()


def all_tests_hang(tmp):
    s = small(tmp, "hang", **{"CMakeLists.txt": CMAKE.replace("COMMAND small", "COMMAND ${CMAKE_COMMAND} -E sleep 30") + "set_tests_properties(small PROPERTIES TIMEOUT 1)\n"})
    s.expect("fails", s.run() == 0 and "vibes::" in s.text("names.hpp"))
    s.expect("runs it again", "No tests were found" in (s.work / "switched-test.log").read_text())
    s.expect("does not say why it is skipped", "    0 of 1 tests pass, 1 skipped\n    Skipped, because it hit the time limit before the switch: small\n    WARNING: No test passed before" in s.output)
    s.undo()


def no_test_passes(tmp):
    s = small(tmp, "none_passes", **{"CMakeLists.txt": CMAKE.replace("COMMAND small", "COMMAND missing")})
    s.expect("fails", s.run() == 0)
    s.expect("does not warn", re.search(r"0 of 1 tests pass\n    WARNING: This test fails without our library too, so it says nothing about the switch:\n +small \(could not start\)\n +No other test passes", s.output))
    s.expect("does not warn at the end", "WARNING: No test passed before the switch either" in s.output)
    s.undo()
    s.expect("does not warn about a command", s.run("--test", "false") == 0 and "WARNING: This test command fails without our library too, so it says nothing about the switch: false" in s.output and "WARNING: This test command also failed" in s.output)
    s.undo()


def fails_once(tmp):
    once = "import os, sys; f = sys.argv[1]; n = os.path.exists(f) and len(open(f).read()); open(f, 'a').write('x'); sys.exit(n == 1)"
    s = small(tmp, "once", **{"CMakeLists.txt": CMAKE + f'add_test(NAME shaky COMMAND {sys.executable} -c "{once}" {tmp}/shaky.txt)\n'})
    s.expect("fails", s.run() == 0)
    s.expect("does not say that it passed later", "    1 of 2 tests pass\n    WARNING: Failed after the switch and passed at the second try, so run it a few more times: shaky\n" in s.output and "failed before" not in s.output)


def test_that_breaks(tmp, name, before, files={}, more=""):
    """A project with a test that ends as before says, and crashes once the files are switched."""
    test = f'add_test(NAME part COMMAND sh -c [==[if grep -q vibes:: "{tmp}/{name}/names.hpp"; then kill -SEGV $$; fi; {before}]==])\n'
    return small(tmp, name, files={k: v.replace("PART", test) for k, v in files.items()}, **{"CMakeLists.txt": CMAKE + more.replace("PART", test)})


def skipped_before(tmp):
    s = test_that_breaks(tmp, "skipped", "exit 77", more="PARTset_tests_properties(part PROPERTIES SKIP_RETURN_CODE 77)\n")
    s.expect("keeps it", s.run() != 0 and "Tests that passed before fail now" in s.output and "part (skipped before)" in s.output)


def fails_in_another_way(tmp):
    s = test_that_breaks(tmp, "another_way", "exit 1", more="PART")
    s.expect("fails", s.run() == 0)
    s.expect("does not warn", "WARNING: These failed before too, but now they end in another way, which can be because of the switch:\n        part (crashes)" in s.output)


def same_name_twice(tmp):
    folders = "add_subdirectory(a)\nadd_subdirectory(b)\n"
    s = test_that_breaks(tmp, "twice", "exit 0", {"a/CMakeLists.txt": "PART", "b/CMakeLists.txt": "add_test(NAME part COMMAND ${CMAKE_COMMAND} -E sleep 1)\n"}, folders)
    s.expect("keeps it", s.run() != 0 and "Tests that passed before fail now" in s.output and "part (test 2)" in s.output)
    s = test_that_breaks(tmp, "one_hangs", "exit 0", {"a/CMakeLists.txt": "PART", "b/CMakeLists.txt": "add_test(NAME part COMMAND ${CMAKE_COMMAND} -E sleep 30)\nset_tests_properties(part PROPERTIES TIMEOUT 1)\n"}, folders)
    s.expect("keeps it", s.run() != 0 and "part (test 2)" in s.output)


def rejected_by_clang(tmp):
    """GCC takes a vector of an incomplete type as C++20, and Clang does not."""
    if "clang" in by_name:
        return
    text = FILES["main.cpp"].replace("int main", "#include <vector>\nstruct part;\nstruct shape { std::vector<part> parts = {}; };\nstruct part { int id; };\nint main")
    s = small(tmp, "rejected", **{"main.cpp": text})
    s.expect("fails", s.run() == 0)
    s.expect("gives up on a file that only GCC accepts", "vibes::fastmap<" in s.text("names.hpp") and "cannot compile" not in s.output and "not fully checked" not in s.output)
    s = small(tmp, "newer_code", **{"main.cpp": text.replace("return", "#if __cplusplus > 201703L\n    std::string& first = n.all[0]; n.all[99]; first = \"\";\n    n.all.erase(99);\n#endif\n    return")})
    s.expect("fails with code for C++20", s.run() == 0)
    s.expect("misses code that is only there as C++20", "vibes::fastmap<" not in s.text("names.hpp"))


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


def stopped(tmp):
    # While the switched version is built, and while it is tested, with Ctrl-C and with
    # kill, which only this script gets. What it started has to stop too.
    for name, how, slow in ("stopped_build", os.kill, 'if(CMAKE_BINARY_DIR MATCHES "/switched$")\n  add_custom_target(slow ALL COMMAND sh ${CMAKE_SOURCE_DIR}/slow.sh)\nendif()\n'), ("stopped_test", os.killpg, 'if(CMAKE_BINARY_DIR MATCHES "/switched$")\n  add_test(NAME slow COMMAND sh ${CMAKE_SOURCE_DIR}/slow.sh)\nendif()\n'):
        s = small(tmp, name, **{"CMakeLists.txt": CMAKE + slow, "slow.sh": "touch started\nsleep 2\ntouch late\n"})
        r = subprocess.Popen([sys.executable, SWITCH, s.folder, "--tool", o.tool, "--", f"-DCMAKE_CXX_COMPILER={s.compiler}"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, start_new_session=True)
        while r.poll() is None and not (s.work / "switched" / "started").exists():
            time.sleep(0.05)
        s.expect("is not switched yet", s.state() != s.before)
        how(r.pid, signal.SIGTERM if how == os.kill else signal.SIGINT)
        s.output = r.communicate()[0]
        s.expect("does not bring back the same files", r.returncode != 0 and "the original files are back" in s.output and s.state() == s.before)
        time.sleep(3)
        s.expect("does not stop the build or the test", not (s.work / "switched" / "late").exists())


def first_stop_is_lost(tmp):
    # Python drops an exception in a destructor, also the one of Ctrl-C.
    code = """import os, signal, sys, time
sys.path.insert(0, sys.argv[1])
import switch
for s in signal.SIGINT, signal.SIGTERM, signal.SIGHUP:
    signal.signal(s, switch.stop)
class lost:
    def __del__(self): os.kill(os.getpid(), signal.SIGINT); time.sleep(0.01)
lost()
print("goes on", flush=True)
time.sleep(1.1)
try:
    os.kill(os.getpid(), signal.SIGINT)
    time.sleep(1)
except KeyboardInterrupt:
    try:
        os.kill(os.getpid(), signal.SIGTERM)
        time.sleep(0.1)
        switch.call(["true"], preexec_fn=lambda: os.kill(os.getppid(), signal.SIGHUP)) # While it starts a command.
        print("stops once")
    except KeyboardInterrupt:
        print("stops twice")
"""
    r = subprocess.run([sys.executable, "-B", "-c", code, SWITCH.parent], capture_output=True, text=True)
    if r.stdout != "goes on\nstops once\n":
        wrong.append(f"first_stop_is_lost: the second does not stop it, or two at once count twice\n{r.stdout}{r.stderr}")


def cmake_fails_afterwards(tmp):
    s = small(tmp, "cmake_fails", **{"CMakeLists.txt": CMAKE + 'file(READ other.cpp text)\nif(text MATCHES "vibes::")\n  message(FATAL_ERROR "Not like this.")\nendif()\n'})
    s.expect("does not fail", s.run() != 0 and "Not like this" in s.output)
    s.expect("does not bring back the same files", s.state() == s.before)


def not_committed(tmp):
    s = small(tmp, "not_committed")
    (s.folder / "main.cpp").write_text(FILES["main.cpp"] + "// Mine.\n")
    now = s.state()
    s.expect("does not refuse", s.run() != 0 and "main.cpp" in s.output and s.state() == now)


def back_with_git(tmp):
    s = small(tmp, "back_with_git")
    s.expect("fails", s.run() == 0)
    s.git("checkout", ".")
    s.expect("undo fails", s.run("--undo", cmake=False) == 0 and s.state() == s.before)
    s.expect("does not switch again", s.run() == 0 and "vibes::fastset<" in s.text("other.cpp"))
    s.git("checkout", ".")
    s.expect("does not switch again without an undo", s.run() == 0 and "vibes::fastset<" in s.text("other.cpp"))
    s.undo()


def some_cannot_be_written(tmp):
    s = small(tmp, "not_written")
    s.expect("fails", s.run() == 0)
    # A folder in place of a file cannot be written, not even by root.
    (s.folder / "names.hpp").unlink()
    (s.folder / "names.hpp").mkdir()
    s.expect("does not go on with the other files", s.run("--undo", cmake=False) != 0 and s.text("other.cpp").encode() == s.before["other.cpp"][0])
    s.expect("does not say which", "names.hpp" in s.output and "Traceback" not in s.output)
    (s.folder / "names.hpp").rmdir()
    s.undo()


def folder_deleted(tmp):
    s = small(tmp, "folder_deleted", **{"CMakeLists.txt": CMAKE + "include_directories(sub)\n", "main.cpp": '#include "deep.hpp"\n' + FILES["main.cpp"], "other.cpp": FILES["other.cpp"]}, files={"sub/deep.hpp": "#include <set>\ninline std::set<int> deep;\n"})
    (s.folder / "sub/deep.hpp").chmod(0o755) # Has to come back too.
    s.commit()
    s.before = s.state()
    s.expect("fails", s.run() == 0 and "vibes::" in s.text("sub/deep.hpp"))
    shutil.rmtree(s.folder / "sub")
    s.undo()


def folder_in_use(tmp):
    s = small(tmp, "folder_in_use")
    for name in ("bin", "before"):
        (s.work / name).mkdir(parents=True)
        (s.work / name / "mine").write_text("mine")
    s.expect("uses a folder with other files", s.run() != 0 and "did not make" in s.output and s.state() == s.before)
    (s.work / "state.json").write_text('{"files": {}}') # Not ours either.
    s.expect("uses a folder with another state.json", s.run() != 0 and "did not make" in s.output)
    s.expect("undoes from it", s.run("--undo", cmake=False) == 0 and "Nothing to undo" in s.output)
    s.expect("deletes files", all((s.work / n / "mine").exists() for n in ("bin", "before")))
    s.expect("uses a folder around the project", s.run("--work", tmp) != 0 and "contains the project" in s.output)
    t = small(tmp, "folder_of_another")
    t.expect("fails", t.run("--stable-only") == 0)
    s.expect("uses the folder of another project", s.run("--work", t.work) != 0 and "another project" in s.output)
    t.undo()


def compiled_files(tmp):
    # The Makefile does not know that main.o needs names.hpp.
    make = "CXX = c++\nall: small\nsmall: main.o other.o\n\t$(CXX) $^ -o $@\n%.o: %.cpp\n\t$(CXX) -std=c++14 -c $< -o $@\nclean:\n\trm -f small *.o\n"
    s = small(tmp, "compiled_files", **{"Makefile": make, ".gitignore": "small\n*.o\n"})
    how = ("--build", f"make CXX={by_name}", "--test", "./small")
    s.expect("fails", s.run(*how, "--clean", "make clean", cmake=False) == 0 and (s.folder / "main.o").exists())
    s.undo() # Without the command, which it has to remember.
    s.expect("leaves compiled files", not (s.folder / "main.o").exists())
    s.run(*how, cmake=False)
    s.run("--undo", cmake=False)
    s.expect("does not say that compiled files stay", "still those of the switched version" in s.output)


def without_cmake(tmp):
    s = small(tmp, "without_cmake", **{".gitignore": "small\n"})
    build = f"{by_name} -std=c++14 -c main.cpp -o ../a.o && {by_name} -std=c++14 -c other.cpp -o ../b.o && {by_name} ../a.o ../b.o -o ../small"
    s.expect("fails", s.run("--build", build, "--test", "../small", cmake=False) == 0)
    s.expect("does not switch both files", "vibes::fastmap<" in s.text("names.hpp") and "vibes::fastset<" in s.text("other.cpp"))
    s.undo()


# A map with many calls in a class, and a set with too few calls to matter. Which type is
# faster is fixed, because a busy computer can measure anything: VIBES_REPLAY_TIMES has the
# results of the replay, and the program itself waits when WAITS holds. The switching tool
# does not see that, because it does not define REAL.
HOT = """#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <thread>
struct table { std::map<unsigned, unsigned> hot; };
int main(int n, char**) {
#ifdef REAL
    if (std::is_same<decltype(table::hot), std::map<unsigned, unsigned>>::value == WAITS) std::this_thread::sleep_for(std::chrono::milliseconds(400));
#endif
    table t;
    auto& hot = t.hot;
    std::set<int> cold;
    unsigned x = 1, sum = 0;
    const auto next = [&] { x ^= x << 13, x ^= x >> 17, x ^= x << 5; return x; };
    for (int i = 0; i < 2000 / n; ++i) hot[next()] = 1;
    for (int i = 0; i < 20000 / n; ++i) if (const auto it = hot.lower_bound(next()); it != hot.end()) sum += it->first;
    for (int i = 0; i < 9; ++i) cold.insert(i);
    for (const auto& e : hot) sum = sum * 31 + e.first;
    std::printf("%u %zu\\n", sum, cold.size());
}
"""


TREES = "std=90,vibes=60,fast=50,"


def profile_pays_off(tmp):
    s = small(tmp, "profile", **{"main.cpp": HOT.replace("WAITS", "true")})
    if s.run("--profile", "{build}/small", VIBES_REPLAY_TIMES=TREES + "uniform<>=30,dense<>=46,quantiles<fit>=20") or "Nothing changes" in s.output:
        return s.expect("fails", False)
    s.expect("does not name the map", 'vibes::tuned_map<"table::hot", unsigned, unsigned> hot' in s.text("main.cpp"))
    s.expect("is not compiled with the choice", all(bool(re.search(rb"4dist\d", (s.work / which / "small").read_bytes())) == (which == "switched") for which in ("recording", "switched"))) # In the names of functions.
    s.expect("gives the set a choice", "vibes::fastset<int> cold" in s.text("main.cpp"))
    s.expect("does not say so", "main.cpp:6: table::hot: vibes::distmap with vibes::dist::quantiles<keys_of_table__hot>, 4.50 times the speed of std" in s.output and "CHANGED" not in s.output)
    s.undo()


def profile_is_slower(tmp):
    s = small(tmp, "profile_slower", **{"main.cpp": HOT.replace("WAITS", "false")})
    s.expect("does not fail", s.run("--profile", "{build}/small", VIBES_REPLAY_TIMES=TREES + "uniform<>=30") != 0 and "vibes::distmap with vibes::dist::uniform<>, 3.00 times" in s.output)
    s.expect("does not bring back the same files", s.state() == s.before and "The profile does not pay off" in s.output)


def profile_does_not_pay_off(tmp):
    s = small(tmp, "profile_without_gain", **{"main.cpp": HOT.replace("WAITS", "false")})
    few = " 1" * 40 # Arguments, for a run with few calls.
    for what, command, times in ("few calls", "{build}/small" + few, TREES + "uniform<>=1"), ("a tree that is almost as fast", "{build}/small", TREES + "uniform<>=46"):
        s.expect(f"fails with {what}", s.run("--profile", command, VIBES_REPLAY_TIMES=times) == 0)
        s.expect(f"changes something with {what}", s.state() == s.before and "Nothing changes" in s.output)
    s.expect("does not fail with a wrong command", s.run("--profile", "{build}/small && test -z $VIBES_TRACE") != 0 and s.state() == s.before and "while recording" in s.output)


def profile(tmp):
    # One after the other, because the first one builds tools/profile.
    profile_pays_off(tmp)
    profile_is_slower(tmp)
    profile_does_not_pay_off(tmp)


tests = [profile, plain, windows_lines, stable_only, one_file_does_not_build, fast_does_not_build, nothing_builds, a_test_fails, tests_fail_before, all_tests_hang, no_test_passes, fails_once, skipped_before, fails_in_another_way, same_name_twice, rejected_by_clang, edited_afterwards, interrupted, stopped, first_stop_is_lost, cmake_fails_afterwards, not_committed, without_cmake, back_with_git, some_cannot_be_written, folder_deleted, folder_in_use, compiled_files]
with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(cpu_count()) as pool:
    list(pool.map(lambda t: t(Path(tmp).resolve()), tests))
print("\n".join(wrong) or f"All {len(tests)} projects end up as expected.")
sys.exit(bool(wrong))
