"""Tests for tools/drop-in. Needs cmake, ninja, make and g++, and uses the compilers in
the CXX list too: CXX="g++-14 clang++" python3 tests/drop-in/run.py"""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = [sys.executable, str(HERE.parent.parent / "tools" / "drop-in" / "drop_in.py")]
WORK = Path(tempfile.mkdtemp(prefix="drop-in-test-"))
COMPILERS = os.environ.get("CXX", "g++").split()
OURS, STD = "ours 1 81 500", "std 1 81 500"
failed = 0


def run(*command, folder=WORK, **variables):
    environment = {**os.environ, "XDG_CACHE_HOME": str(WORK / "cache"), "CXX": COMPILERS[0], **variables}
    r = subprocess.run([str(c) for c in command], cwd=folder, env=environment, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    return r.returncode, r.stdout


def expect(name, result, code, *texts):
    global failed
    good = (result[0] == 0) == (code == 0) and all(t in result[1] for t in texts)
    failed += not good
    print("pass" if good else "FAIL", name, flush=True)
    if not good: print(f"  exit code {result[0]}, expected {texts}\n{result[1][-3000:]}")


def copy(name):
    shutil.copytree(HERE / "project", WORK / name)
    return WORK / name


def both(*steps):
    """Run the steps until one fails. The result of the last."""
    for s in steps:
        r = s()
        if r[0]: break
    return r


for cxx in COMPILERS:
    for flags in ([], ["--unordered"], ["--unordered", "--native"], ["--keep=map"], ["--keep=set"], ["--keep=map,set"]):
        name = f"uses-{cxx}{''.join(flags)}".replace(",", "-")
        expect(name, both(lambda: run(*TOOL, *flags, cxx, "-O1", *([] if "--native" in flags else ["-Wall", "-Wextra", "-Werror"]), HERE / "uses.cpp", "-o", name, CXX=cxx),
                          lambda: run(WORK / name)), 0)

    for flags, replaced in [([], 0), (["--priority-queue"], 1), (["--priority-queue", "--keep=priority_queue"], 0)]:
        expect(f"priority queue {flags}, {cxx}", both(
            lambda: run(*TOOL, *flags, cxx, f"-DREPLACED={replaced}", HERE / "priority.cpp", "-o", "priority", CXX=cxx),
            lambda: run(WORK / "priority")), 0)

    expect(f"unordered_set first, {cxx}", both(lambda: run(*TOOL, "--unordered", cxx, HERE / "set_first.cpp", "-o", "first", CXX=cxx), lambda: run(WORK / "first")), 0)

    p = copy(f"cmake-{cxx}")
    before = {f: f.read_bytes() for f in p.iterdir()}
    expect(f"CMake and Ninja, {cxx}", both(lambda: run(*TOOL, "cmake", "-S", p, "-B", p / "b", "-G", "Ninja", CXX=cxx),
                                          lambda: run("cmake", "--build", p / "b"), lambda: run(p / "b" / "app")), 0, OURS)
    if "avx512_vbmi2" in Path("/proc/cpuinfo").read_text():
        expect(f"std::sort is ours, {cxx}", run(p / "b" / "app", VIBES_SHIM="stats"), 0, "sort", "1000 elements", OURS)
    assert all(f.read_bytes() == b for f, b in before.items())

p = copy("ninja")
(p / "build.ninja").write_text("rule cc\n command = g++ -std=c++11 -fPIC -c $in -o $out\nrule ld\n command = g++ $in -o $out\n"
                               "build index.o: cc index.cpp\nbuild app.o: cc app.cpp\nbuild app: ld app.o index.o\n")
expect("Ninja alone", both(lambda: run(*TOOL, "ninja", folder=p), lambda: run(p / "app")), 0, OURS)
expect("nothing to do", run(*TOOL, "ninja", folder=copy("empty")), 1)

p = copy("make")
(p / "Makefile").write_text("app: app.o index.o\n\t$(CXX) $^ -o $@\n")
expect("Make", both(lambda: run(*TOOL, "make", folder=p), lambda: run(p / "app")), 0, OURS)
expect("link-time optimisation", both(lambda: run(*TOOL, "g++", "-O2", "-flto", "app.cpp", "index.cpp", "-o", "lto", folder=p), lambda: run(p / "lto")), 0, OURS)

# A library that was built without us must not meet the program's containers.
old, user = copy("old"), WORK / "user"
user.mkdir()
(user / "app.cpp").write_text((old / "app.cpp").read_text().replace('"index.hpp"', "<index.hpp>"))
(user / "member.cpp").write_text("#include <index.hpp>\nint main() { Index i; i.add(\"a\"); return i.words.size() != 1; }\n")
(user / "alone.cpp").write_text("#include <map>\nint main() { return std::map<int, int>{{1, 2}}.size() != 1; }\n")
expect("build a library without us", run("g++", "-shared", "-fPIC", "index.cpp", "-o", "libindex.so", folder=old), 0)
uses = ["-I", old, "-L", old, "-lindex", f"-Wl,-rpath,{old}"]
expect("a member with a container is refused", run(*TOOL, "g++", "member.cpp", *uses, "-o", "member", folder=user), 1, "could corrupt memory", "index.hpp")
expect("no program is left", (int((user / "member").exists()), ""), 0)
expect("a returned container does not link", run(*TOOL, "g++", "app.cpp", *uses, "-o", "app", folder=user), 1, "built without our containers")
expect("--keep makes it work", both(lambda: run(*TOOL, "--keep=map", "g++", "app.cpp", *uses, "-o", "app", folder=user), lambda: run(user / "app")), 0, STD)
expect("a library whose headers have none is fine", both(lambda: run(*TOOL, "g++", "alone.cpp", *uses, "-o", "alone", folder=user), lambda: run(user / "alone")), 0)

# The same library, reached in ways that are easy to miss.
(old / "short.hpp").write_text((old / "index.hpp").read_text().replace("struct Index", "using namespace std;\nstruct Index").replace("std::map", "map"))
(user / "short.cpp").write_text((user / "member.cpp").read_text().replace("index.hpp", "short.hpp"))
refused = "could corrupt memory"
expect("a relative header folder", run(*TOOL, "g++", "member.cpp", "-I", "../old", *uses[2:], "-o", "relative", folder=user), 1, refused)
expect("a header with using namespace std", run(*TOOL, "g++", "short.cpp", *uses, "-o", "short", folder=user), 1, refused)
expect("a library inside -Wl", run(*TOOL, "g++", "member.cpp", *uses[:4], "-Wl,-lindex", "-o", "linker", folder=user), 1, refused)
expect("an object without -o", both(lambda: run(*TOOL, "g++", "-c", "member.cpp", *uses[:2], folder=user), lambda: run(*TOOL, "g++", "member.o", *uses, "-o", "object", folder=user)), 1, refused)
fresh = {"XDG_CACHE_HOME": str(WORK / "cache-2")}  # Without what earlier tests left behind.
expect("compile an object to rename", run(*TOOL, "g++", "-c", "member.cpp", *uses[:2], "-o", "first.o", folder=user, **fresh), 0)
(user / "first.o").rename(user / "renamed.o")
expect("a renamed object", run(*TOOL, "g++", "renamed.o", *uses, "-o", "renamed", folder=user, **fresh), 1, "which headers they were built with")
if shutil.which("ccache"):
    ccache = {"CCACHE_DIR": str(WORK / "ccache"), "CXX": ""}
    build = ["ccache", "g++", "-c", "member.cpp", *uses[:2], "-o"]
    expect("ccache keeps options apart", both(lambda: run(*TOOL, *build, "1.o", folder=user, **ccache), lambda: run(*TOOL, "--keep=map", *build, "2.o", folder=user, **ccache),
                                             lambda: run(*TOOL, "--keep=map", "g++", "2.o", *uses, "-o", "cached", folder=user), lambda: run(user / "cached")), 0)

p = copy("mixed")
expect("an object built without us", both(lambda: run("g++", "-c", "index.cpp", folder=p), lambda: run(*TOOL, "g++", "app.cpp", "index.o", "-o", "app", folder=p)),
       1, "built without")
expect("AVX-512 in some files only", both(lambda: run(*TOOL, "g++", "-c", "index.cpp", "-march=x86-64-v4", folder=p),
                                           lambda: run(*TOOL, "g++", "-c", "app.cpp", "-march=x86-64", folder=p),
                                           lambda: run(*TOOL, "g++", "app.o", "index.o", "-o", "app", folder=p)), 1, "AVX-512")

# A priority queue can have different layouts with and without AVX2.
(p / "queue.cpp").write_text("#include <queue>\nstd::priority_queue<int> q;\n")
(p / "use.cpp").write_text("#include <queue>\nextern std::priority_queue<int> q;\nint main() { q.push(1); }\n")
queue = [*TOOL, "--priority-queue", "g++"]
expect("AVX2 in some files only", both(lambda: run(*queue, "-c", "queue.cpp", "-march=x86-64-v3", folder=p),
                                        lambda: run(*queue, "-c", "use.cpp", "-march=x86-64", folder=p),
                                        lambda: run(*queue, "queue.o", "use.o", "-o", "mixed", folder=p)), 1, "AVX2")

debug = ["-D_GLIBCXX_DEBUG", "-c"]
expect("priority queue in debug mode", both(lambda: run(*queue, *debug, "use.cpp", "-march=x86-64-v3", folder=p),
                                             lambda: run(*queue, "queue.o", "use.o", "-o", "mixed", folder=p)), 1, "_GLIBCXX_DEBUG")
expect("libstdc++'s debug mode keeps its containers", both(lambda: run(*TOOL, "g++", *debug, "index.cpp", "-o", "d1.o", folder=p), lambda: run(*TOOL, "g++", *debug, "app.cpp", "-o", "d2.o", folder=p),
                                                         lambda: run(*TOOL, "g++", "d1.o", "d2.o", "-o", "debug", folder=p), lambda: run(p / "debug")), 0, STD)

# Errors that say what to do.
(p / "merge.cpp").write_text("#include <map>\nint main() { std::map<int, int> a, b; a.merge(b); }\n")
(p / "incomplete.cpp").write_text("#include <set>\nstruct node { std::set<node> children; };\nint main() {}\n")
(p / "old.cpp").write_text("int main() { int requires = 0; return requires; }\n")
(p / "wrong.cpp").write_text("int main() { return x; }\n")
expect("merge", run(*TOOL, "g++", "merge.cpp", folder=p), 0)
expect("a set of an incomplete type", run(*TOOL, "g++", "incomplete.cpp", folder=p), 1, "--keep=set.")
expect("not C++20", run(*TOOL, "g++", "-std=c++17", "old.cpp", folder=p), 1, "not as C++20")
r = run(*TOOL, "g++", "wrong.cpp", folder=p)
expect("other errors are left alone", (r[0] if "stl-vibes" not in r[1] else 0, r[1]), 1)

shutil.rmtree(WORK)
sys.exit(f"{failed} failed" if failed else 0)
