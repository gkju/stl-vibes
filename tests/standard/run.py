#!/usr/bin/env python3
"""Run the tests of libc++ and libstdc++ against our containers and algorithms.

    python3 tests/standard/fetch.py                       download the tests, once
    python3 tests/standard/run.py libstdcxx --cxx g++     run a suite

Each test is copied, `std::map` and so on becomes `vibes::map`, and the copy is compiled and run.
A test that fails is run again unchanged, against the standard library that the compiler uses.
If that fails too, the test says nothing about us. See README.md.
"""
import argparse
import csv
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "stl-vibes" / "standard-tests"

CONTAINERS = ["set", "map", "multiset", "multimap", "unordered_set", "unordered_map"]
# Tests of these are counted as missing. Where a test of another container also uses one, it stays that of std.
MISSING = {"unordered_multiset": r"unord\.multiset|unordered_multiset", "unordered_multimap": r"unord\.multimap|unordered_multimap"}
# Names of the headers below that a test may mean in another way: std::move(x) and std::swap(a, b) are from <utility>.
SHARED = {"move", "swap", "iter_swap"}

FOLDERS = {
    "libcxx": {
        "containers": ["containers/associative", "containers/unord", "containers/container.node"],
        "algorithms": ["algorithms", "numerics/numeric.ops", "utilities/memory/specialized.algorithms"],
    },
    "libstdcxx": {
        "containers": ["23_containers/" + c for c in (*CONTAINERS, *MISSING)] + ["23_containers/node_handle"],
        "algorithms": ["25_algorithms", "20_util/specialized_algorithms", "26_numerics/pstl"] + ["26_numerics/" + n for n in (
            "accumulate adjacent_difference exclusive_scan gcd inclusive_scan inner_product iota lcm midpoint "
            "partial_sum reduce transform_exclusive_scan transform_inclusive_scan transform_reduce").split()],
    },
}


def algorithm_names():
    with open(ROOT / "conformance" / "api.csv", newline="") as f:
        rows = [r for r in csv.DictReader(f) if r["kind"] == "function" and not r["removed_in"]]
    names = {r["name"] for r in rows if r["header"] in ("algorithm", "numeric") and "operator" not in r["name"]}
    names |= {r["name"] for r in rows if r["header"] == "memory" and re.match(r"(ranges::)?(uninitialized_|destroy|construct_at)", r["name"])}
    plain = {n for n in names if "::" not in n} - SHARED
    ranges = {n[len("ranges::"):] for n in names if n.startswith("ranges::")}
    return plain, ranges


def alternatives(names):
    return "(" + "|".join(sorted(names, key=lambda n: (-len(n), n))) + ")"


class Rewriter:
    """Puts our names in place of those of std."""

    def __init__(self, part):
        self.part = part
        if part == "containers":
            self.free, self.ranges = set(CONTAINERS) | {"erase_if"}, set()
        else:
            self.free, self.ranges = algorithm_names()

    def __call__(self, text, path=None):
        free = self.free
        if self.part == "algorithms" and path and path.parent.name in ("move", "alg.move"):
            free = free | {"move"}
        text = re.sub(r"(?<![\w:])(?:::)?std::" + alternatives(free) + r"\b(?!::)", r"vibes::\1", text)
        if self.part == "containers":
            text = re.sub(r"(?<![\w:])(?:::)?std::pmr::" + alternatives(CONTAINERS) + r"\b", r"vibes::pmr::\1", text)
        if self.ranges:
            text = re.sub(r"(?<![\w:])(?:::)?std::ranges::" + alternatives(self.ranges) + r"\b(?!::)", r"vibes::ranges::\1", text)
            if re.search(r"namespace\s+ranges\s*=\s*(::)?std::ranges", text):
                text = re.sub(r"(?<![\w:])ranges::" + alternatives(self.ranges) + r"\b(?!::)", r"vibes::ranges::\1", text)
        if re.search(r"using\s+namespace\s+std\s*;", text):
            if self.part == "containers":
                text = re.sub(r"(?<![\w:.>\"/])" + alternatives(CONTAINERS) + r"(?=\s*<)(?!\s*<<)", r"vibes::\1", text)
                text = re.sub(r"(?<![\w:.>])erase_if(?=\s*\()", "vibes::erase_if", text)
            else:
                # A call, not a declaration such as "void copy()".
                text = re.sub(r"(?<![\w:.>&*])(?<!void )(?<!bool )(?<!int )" + alternatives(free) + r"(?=\s*\()", r"vibes::\1", text)
        return text


# -------------------------------------------------------- what a test asks for

def truth(text, features):
    """Whether a condition such as `c++20 && !gcc` of libc++'s tests holds."""
    def one(m):
        word = m.group(0)
        if word in ("&&", "||", "!", "(", ")"):
            return {"&&": " and ", "||": " or ", "!": " not "}.get(word, word)
        pattern = "".join(p if i % 2 else re.escape(p) for i, p in enumerate(re.split(r"\{\{(.*?)\}\}", word)))
        return str(any(re.fullmatch(pattern, f) for f in features))
    return eval(re.sub(r"&&|\|\||[!()]|(?:\{\{.*?\}\}|[^\s&|!()])+", one, text), {"__builtins__": {}})


def split_commas(text):
    return [t.strip() for t in re.split(r",(?![^{]*\}\})", text) if t.strip()]


class Libcxx:
    def __init__(self, folder, options):
        self.top, self.options = folder / "libcxx" / "test" / "std", options
        self.support = folder / "libcxx" / "test" / "support"
        gcc = options.is_gcc
        std = int(options.std)
        self.features = {f"c++{std}", "stdlib=" + options.host, "gcc" if gcc else "clang", f"{'gcc' if gcc else 'clang'}-{options.major}",
                         "has-unix-headers", "linux", "long_tests", "gcc-style-warnings", "target=x86_64-unknown-linux-gnu"}
        self.features |= {f"std-at-least-c++{s}" for s in (3, 11, 14, 17, 20, 23, 26) if s <= std}
        self.features |= {"stdlib=llvm-libc++", "stdlib=libc++"} if options.host == "libc++" else set()
        self.features.add("has-fconstexpr-ops-limit" if gcc else "has-fconstexpr-steps")

    def tests(self, folders):
        return sorted(p for f in folders for p in (self.top / f).rglob("*.cpp"))

    def describe(self, path, text):
        """Returns the kind of the test and its flags, or why it can't be used."""
        name = path.name
        if name.endswith(".verify.cpp"):
            return None, "Checks the wording of an error message of libc++"
        if name.endswith(".sh.cpp"):
            return None, "A script for libc++'s own build"
        flags = []
        for m in re.finditer(r"^// *(REQUIRES|UNSUPPORTED|XFAIL|ADDITIONAL_COMPILE_FLAGS(?:\((.*?)\))?): *(.*)$", text, re.M):
            what, only, rest = m.group(1), m.group(2), m.group(3)
            if what == "REQUIRES" and not all(truth(t, self.features) for t in split_commas(rest)):
                return None, "Needs " + rest
            if what in ("UNSUPPORTED", "XFAIL") and any(truth(t, self.features) for t in split_commas(rest)):
                return None, "Marked by libc++ as not for " + next(t for t in split_commas(rest) if truth(t, self.features))
            if what.startswith("ADDITIONAL") and (only is None or only in self.features):
                flags += rest.split()
        kind = "reject" if name.endswith(".compile.fail.cpp") else "compile" if name.endswith(".compile.pass.cpp") else "run"
        return kind, flags

    def base_flags(self, copies):
        return [f"-std=c++{self.options.std}", "-D_LIBCPP_DISABLE_AVAILABILITY"], [copies / "support"]


class Libstdcxx:
    def __init__(self, folder, options):
        self.top, self.options = folder / "libstdc++-v3" / "testsuite", options
        self.support = self.top / "util"

    def tests(self, folders):
        return sorted(p for f in folders if (self.top / f).exists() for p in (self.top / f).rglob("*.cc"))

    def describe(self, path, text):
        std = int(self.options.std)
        def applies(target):
            for only in re.findall(r"c\+\+(\d+)_only", target):
                if int(only) != std:
                    return False
            return all(int(n) <= std or int(n) == 98 for n in re.findall(r"(?<!! )(?<!!)c\+\+(\d+)\b(?!_)", target))
        do = re.search(r"dg-do (\w+)(.*)", text)
        kind, rest = (do.group(1), do.group(2)) if do else ("compile", "")
        if kind == "preprocess":
            return None, "Only checks macros of libstdc++"
        if "xfail" in rest:
            return None, "Meant to abort, to check the assertions of libstdc++"
        own = re.search(r"-std=(?:gnu|c)\+\+(\d\w)", text)
        if own and int({"0x": 11, "1y": 14, "1z": 17, "2a": 20, "2b": 23, "2c": 26}.get(own.group(1), own.group(1))) not in (std, 20):
            return None, "Only for C++" + own.group(1)
        if not applies(rest):
            return None, "For another version of C++:" + rest.rstrip(" }").rstrip()
        if re.search(r"dg-(error|warning|bogus)", text):
            return None, "Checks the wording of an error message of libstdc++"
        for need, why in (("debug-mode", "Needs the debug mode of libstdc++"), ("parallel-mode", "Needs the parallel mode of libstdc++"),
                          ("effective-target ia32", "Only for 32 bits"), ("c-std", "")):
            if why and "dg-require-" + need in text:
                return None, why
        if re.search(r"_GLIBCXX_(DEBUG|ASSERTIONS|PARALLEL|CONCEPT_CHECKS)", "".join(re.findall(r"dg-(?:additional-)?options.*|#\s*(?:define|undef).*", text))):
            return None, "Checks a special mode of libstdc++"
        flags = []
        for m in re.finditer(r'dg-(?:additional-)?options "(.*?)"(.*)', text):
            if applies(m.group(2)) and "simulator" not in m.group(2):
                flags += [f for f in m.group(1).split() if not f.startswith("-std") and f != "-ltbb"]
        return "compile" if kind == "compile" else "run", flags

    def base_flags(self, copies):
        return [f"-std=gnu++{self.options.std}", "-D_GLIBCXX_ASSERT"], [copies / "support"]


# ------------------------------------------------------------------- running

class Runner:
    def __init__(self, options):
        self.options = options
        self.work = Path(tempfile.mkdtemp(prefix="stl-vibes-standard-", dir=options.work))
        self.suite = (Libcxx if options.suite == "libcxx" else Libstdcxx)(options.tests, options)
        self.setups = {}
        for part in options.parts:
            for ours in (True, False):
                self.setups[part, ours] = self.prepare(part, ours)

    def compiler(self):
        flags = ["-stdlib=libc++"] if self.options.host == "libc++" else ["-stdlib=libstdc++"] if not self.options.is_gcc else []
        return [self.options.cxx, *flags, *self.options.flags.split()]

    def prepare(self, part, ours):
        """Copy the helpers of the suite, and write one header with our containers or algorithms."""
        copies = self.work / f"{part}-{'ours' if ours else 'std'}"
        rewrite = Rewriter(part) if ours else (lambda text, path=None: text)
        for p in self.suite.support.rglob("*"):
            if p.is_file():
                to = copies / "support" / p.relative_to(self.suite.support)
                to.parent.mkdir(parents=True, exist_ok=True)
                try:
                    to.write_text(rewrite(p.read_text(encoding="utf-8")), encoding="utf-8")
                except UnicodeDecodeError:
                    shutil.copy(p, to)
        headers = ["set", "map", "unordered"] if part == "containers" else ["algorithm", "numeric", "memory"]
        first = copies / "first.hpp"
        first.write_text("".join(f'#include "{ROOT}/include/vibes/{h}.hpp"\n' for h in headers) if ours else "", encoding="utf-8")
        shutil.copy(first, copies / "first-again.hpp")
        flags, folders = self.suite.base_flags(copies)
        command = [*self.compiler(), *flags, *(f"-I{f}" for f in folders)]
        if ours:
            pch = copies / ("first.hpp.gch" if self.options.is_gcc else "first.pch")
            subprocess.run([*command, "-w", "-x", "c++-header", str(first), "-o", str(pch)], check=True)
        extra = []
        if self.options.suite == "libstdcxx":
            for name in ("testsuite_hooks.cc", "testsuite_allocator.cc"):
                out = copies / (name + ".o")
                subprocess.run([*command, "-w", "-c", str(copies / "support" / name), "-o", str(out)], check=True)
                extra.append(str(out))
        return {"copies": copies, "command": command, "first": first, "rewrite": rewrite, "link": extra}

    def attempt(self, path, part, ours, kind, flags):
        """Compile and run one test. Returns the outcome and what was printed."""
        setup = self.setups[part, ours]
        text = path.read_text(encoding="utf-8", errors="surrogateescape")
        out = setup["rewrite"](text, path)
        if ours and "vibes::" not in out:
            near = "".join(setup["rewrite"](h.read_text(errors="replace"), h) for h in path.parent.glob("*.h") if h.name in text)
            if "vibes::" not in near:
                return "elsewhere", "Doesn't use anything of ours"
        # Tests include helpers next to them, so the folders are copied as they are.
        rel = path.relative_to(self.suite.top)
        copy = setup["copies"] / "tests" / rel
        copy.parent.mkdir(parents=True, exist_ok=True)
        up = path.parent
        while up != self.suite.top.parent:
            for h in up.glob("*.h"):
                to = setup["copies"] / "tests" / h.relative_to(self.suite.top)
                if not to.exists():
                    to.parent.mkdir(parents=True, exist_ok=True)
                    part_of = to.with_name(f"{to.name}.{hashlib.md5(str(copy).encode()).hexdigest()}")
                    part_of.write_text(setup["rewrite"](h.read_text(encoding="utf-8"), h), encoding="utf-8")
                    part_of.replace(to)
            up = up.parent
        copy.write_text(out, encoding="utf-8", errors="surrogateescape")
        first = []
        if ours:
            plain = self.options.is_gcc or flags
            first = ["-include", str(setup["first"])] if plain else ["-include-pch", str(setup["first"].with_name("first.pch"))]
        program = copy.with_name(copy.name + ".out")
        command = [*setup["command"], *first, *flags, "-w", str(copy)]
        command += ["-fsyntax-only"] if kind in ("compile", "reject") else [*setup["link"], "-o", str(program), *self.options.link.split()]
        try:
            built = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=self.options.timeout)
            if ours and "internal compiler error" in built.stderr: # GCC's precompiled headers cause some.
                again = [str(setup["copies"] / "first-again.hpp") if a == str(setup["first"]) else a for a in command]
                built = subprocess.run(again, capture_output=True, text=True, errors="replace", timeout=self.options.timeout)
        except subprocess.TimeoutExpired:
            return "compile", "Compiling took too long"
        if kind == "reject":
            return ("pass", "") if built.returncode else ("compile", "Should not compile")
        if built.returncode:
            return "compile", built.stderr
        if kind == "compile":
            return "pass", ""
        folder = copy.with_name(copy.name + ".dir")
        folder.mkdir(exist_ok=True)
        try:
            ran = subprocess.run([str(program)], capture_output=True, text=True, errors="replace", timeout=self.options.timeout, cwd=folder)
        except subprocess.TimeoutExpired:
            return "run", "Running took too long"
        finally:
            program.unlink(missing_ok=True)
        return ("pass", "") if ran.returncode == 0 else ("run", f"Exit code {ran.returncode}\n{ran.stdout}{ran.stderr}")

    def one(self, job):
        path, part = job
        text = path.read_text(encoding="utf-8", errors="surrogateescape")
        name = str(path.relative_to(self.suite.top))
        for c, folder in MISSING.items():
            if re.search(folder, str(path.parent.relative_to(self.suite.top))):
                return {"test": name, "result": "missing", "why": f"We have no {c}"}
        kind, flags = self.suite.describe(path, text)
        if kind is None:
            return {"test": name, "result": "skip", "why": flags}
        result, why = self.attempt(path, part, True, kind, flags)
        if result == "elsewhere":
            return {"test": name, "result": "skip", "why": why}
        if result == "pass":
            return {"test": name, "result": "pass", "why": ""}
        if self.options.compare:
            std, std_why = self.attempt(path, part, False, kind, flags)
            if std != "pass":
                return {"test": name, "result": "host", "why": std_why, "ours": why}
        return {"test": name, "result": "fail", "stage": result, "why": why}


def first_error(text):
    for line in text.splitlines():
        m = re.search(r"(?:error: |Assertion |: undefined reference)(.*)", line)
        if m:
            return m.group(0)[:200]
    return " ".join(text.split())[:200]


def expected():
    with open(HERE / "known.csv", newline="") as f:
        return [(r["suite"], re.compile(r["test"]), r["reason"]) for r in csv.DictReader(f)]


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("suite", choices=["libcxx", "libstdcxx"])
    p.add_argument("--tests", type=Path, help="Folder with the suite. By default the one that fetch.py made")
    p.add_argument("--cxx", default="g++")
    p.add_argument("--host", choices=["libstdc++", "libc++"], default="libstdc++", help="The standard library to compile with")
    p.add_argument("--std", default="23")
    p.add_argument("--parts", nargs="+", choices=["containers", "algorithms"], default=["containers", "algorithms"])
    p.add_argument("--filter", default="", help="Only tests whose path matches this regular expression")
    p.add_argument("--flags", default="-O2 -march=native")
    p.add_argument("--link", default="-ltbb", help="Flags for linking. The parallel algorithms of libstdc++ need TBB")
    p.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    p.add_argument("--timeout", type=int, default=300)
    p.add_argument("--no-compare", dest="compare", action="store_false", help="Don't run a failing test against std")
    p.add_argument("--json", type=Path, help="Write every result to this file")
    p.add_argument("--work", type=Path, help="Where to make the temporary folder")
    p.add_argument("--keep", action="store_true", help="Keep the copies of the tests")
    p.add_argument("--known", action="store_true", help="Fail only for tests that known.csv does not list")
    options = p.parse_args()
    options.tests = options.tests or CACHE / {"libcxx": "llvm", "libstdcxx": "gcc"}[options.suite]
    if not options.tests.exists():
        sys.exit(f"{options.tests} does not exist. Run fetch.py first")
    version = subprocess.run([options.cxx, "--version"], capture_output=True, text=True, check=True).stdout
    options.is_gcc = "clang" not in version
    options.major = subprocess.run([options.cxx, "-dumpversion"], capture_output=True, text=True).stdout.split(".")[0].strip()

    runner = Runner(options)
    jobs = [(t, part) for part in options.parts for t in runner.suite.tests(FOLDERS[options.suite][part])
            if re.search(options.filter, str(t.relative_to(runner.suite.top)))]
    results = []
    with ThreadPoolExecutor(options.jobs) as pool:
        for r in pool.map(runner.one, jobs):
            results.append(r)
            if r["result"] == "fail":
                print(f"FAIL {r['test']} ({r['stage']})\n     {first_error(r['why'])}", flush=True)
    count = Counter(r["result"] for r in results)
    print(f"\n{options.suite}, C++{options.std}, {version.splitlines()[0]}, {options.host}: {count['pass']} pass, {count['fail']} fail, "
          f"{count['missing']} for types we don't have, {count['host']} fail with std too, {count['skip']} skipped")
    if options.json:
        options.json.write_text(json.dumps({"suite": options.suite, "std": options.std, "compiler": version.splitlines()[0],
                                            "host": options.host, "results": results}, indent=1))
    if options.keep:
        print("Copies:", runner.work)
    else:
        shutil.rmtree(runner.work)
    failed = [r["test"] for r in results if r["result"] == "fail"]
    if options.known:
        known = [e for e in expected() if e[0] == options.suite]
        failed = [t for t in failed if not any(e[1].search(t) for e in known)]
        print(f"{len(failed)} failures that known.csv does not list", *failed, sep="\n  ")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
