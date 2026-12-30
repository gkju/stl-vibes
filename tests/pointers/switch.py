"""Lets the tool rewrite programs, then compiles and runs them before and after.

    switch.py <element-pointers> [--compiler c++] [--sanitize] [--cases | --classic]

By itself it takes switch.cpp and ranges.cpp, and compares the result with their comments. With --cases
it takes every program in cases.cpp, and builds them so that a pointer that should not
have been kept always fails. With --classic it takes the programs in bench/classic,
written with std.
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from together import outputs

here = Path(__file__).resolve().parent
root = here.parent.parent
p = argparse.ArgumentParser()
p.add_argument("tool")
p.add_argument("--compiler", default="c++")
p.add_argument("--classic", action="store_true")
p.add_argument("--cases", action="store_true")
p.add_argument("--sanitize", action="store_true")
args = p.parse_args()
library = root / "include"
flags = ["-std=c++20", f"-I{library}"]
wrong = []


def run(*command, **more):
    r = subprocess.run([str(c) for c in command], capture_output=True, text=True, **more)
    if r.returncode:
        sys.exit(f"{' '.join(map(str, command))}\n{r.stdout}{r.stderr}")
    return r


def output(source, *arguments):
    program = source.with_suffix("")
    run(args.compiler, *flags, "-O1", "-w", *(["-fsanitize=address,undefined", "-fno-sanitize-recover=all"] if args.sanitize else []), source, "-o", program)
    return run(program, *arguments).stdout


def switch(folder, name, *options):
    """A folder with the program, changed in place."""
    return run(args.tool, "--apply", f"--root={folder}", *options, folder / name, "--", *flags).stderr


def measured(tmp):
    """Types from a recording: a hash table only where no code sees the order."""
    sites = {"seen": "fast_unordered_set", "team::numbers": "fast_unordered_set", "s": "unordered_set"}
    hashed = lambda name: {"pick": f"vibes::{name}", "header": "", "speed_over_std": 5}
    known = [{"site": k, "pick": "vibes::fastset", "if_order_is_never_needed": hashed(v)} for k, v in sites.items()]
    choices = tmp / "choices.json"
    choices.write_text(json.dumps({"version": 1, "sites": known}), encoding="utf-8")
    folder = tmp / "measured"
    folder.mkdir()
    shutil.copy(here / "switch.cpp", folder)
    report = switch(folder, "switch.cpp", f"--measured={choices}")
    text = (folder / "switch.cpp").read_text(encoding="utf-8")
    for expected in ("vibes::fast_unordered_set<int> seen;", "vibes::fastset<int> numbers;", "vibes::fastset<int> s;"):
        if expected not in text:
            wrong.append(f"--measured: no {expected}\n{report}")
    if report.count("was faster in the recording, but its order is used at switch.cpp:") != 2:
        wrong.append(f"--measured: the two suggestions are missing\n{report}")
    return output(folder / "switch.cpp")


def ranges(tmp):
    """Calls of std::ranges algorithms."""
    folder = tmp / "ranges"
    folder.mkdir()
    source = Path(shutil.copy(here / "ranges.cpp", folder))
    before = output(source)
    lines = source.read_text(encoding="utf-8").splitlines()
    report = switch(folder, "ranges.cpp")
    text = source.read_text(encoding="utf-8")
    after = [l for l in text.splitlines() if not l.startswith("#include <vibes/")]
    for n, (old, new) in enumerate(zip(lines, after, strict=True), 1):
        if (old != new) != ("// ours" in old) or ("// ours" in old and re.search(r"(?<!vibes::)\branges::(?!less|greater)", new)):
            wrong.append(f"ranges.cpp:{n}: {new.strip()}\n{report}")
    if output(source) != before:
        wrong.append("ranges.cpp: the program prints something else")
    # Without std's overloads inside of ours, only the calls that ours handles still compile.
    strict = shutil.copytree(library, tmp / "strict")
    header = strict / "vibes/detail/ranges_algorithm.hpp"
    start = "public:\n    using std::remove_cvref_t<decltype(Standard)>::operator();\n"
    whole = header.read_text(encoding="utf-8")
    if start not in whole:
        wrong.append("ranges.cpp: ranges_algorithm.hpp has changed, so nothing shows whose code runs")
    header.write_text(whole.replace(start, "public:\n"), encoding="utf-8")
    source.write_text(text.replace("sort_any(words), ", ""), encoding="utf-8")
    run(args.compiler, "-std=c++20", f"-I{strict}", "-w", "-fsyntax-only", source)


def small(tmp):
    ranges(tmp)
    before = output(Path(shutil.copy(here / "switch.cpp", tmp)))
    if measured(tmp) != before:
        wrong.append("--measured: the program prints something else")
    lines = (here / "switch.cpp").read_text(encoding="utf-8").splitlines()
    for number, options in enumerate(([], ["--pick"], ["--stable-only"])):
        folder = tmp / str(number)
        folder.mkdir()
        shutil.copy(here / "switch.cpp", folder)
        patch = run(args.tool, "--rewrite", f"--root={folder}", *options, folder / "switch.cpp", "--", *flags).stdout
        report = switch(folder, "switch.cpp", *options)
        text = (folder / "switch.cpp").read_text(encoding="utf-8")
        other = tmp / f"patched{number}"
        other.mkdir()
        shutil.copy(here / "switch.cpp", other)
        run("patch", "-p1", input=patch, cwd=other)
        if (other / "switch.cpp").read_text(encoding="utf-8") != text:
            wrong.append(f"{options}: --rewrite and --apply differ")
        after = [l for l in text.splitlines() if not l.startswith("#include <vibes/")]
        for n, (old, new) in enumerate(zip(lines, after, strict=True), 1):
            if m := re.search(r"// becomes: ([\w|]+)(?: (\w+))?(?:, (\w+))?", old):
                got = re.findall(r"(std|vibes)::((?:\w*map|\w*set)\b)", new.split("//")[0])
                want = [m[3] if m[3] and options == ["--pick"] else m[1], *([m[2]] if m[2] else [])]
                if options == ["--stable-only"]:
                    want = [w.replace("fast_", "").removeprefix("fast") for w in want]
                for w, (space, name) in zip(want, got, strict=True):
                    if (name if space == "vibes" else "std") not in w.split("|"):
                        wrong.append(f"switch.cpp:{n} {options}: expected {w}, got {space}::{name}\n{report}")
            elif m := re.search(r"// (std|vibes)::(sort|count)$", old):
                if f"{m[0][3:]}(" not in new:
                    wrong.append(f"switch.cpp:{n}: expected {m[0][3:]}")
        if output(folder / "switch.cpp") != before:
            wrong.append(f"{options}: the program prints something else")


def cases(tmp):
    start, *parts = re.split(r"^//# (\S+): (.*)\n", (here / "cases.cpp").read_text(encoding="utf-8"), flags=re.M)
    names = parts[::3]
    includes, helpers = start.split("using std::printf;")

    def one(name, answers, text):
        # Many go into one executable, so none has a real main().
        text = re.sub(r"\bint main\(\)", "int program(int = 1, char** = nullptr)", text)
        text = re.sub(r"\bint main\(int c, char\*\*\)", "int program(int c = 1, char** = nullptr)", text)
        text = f"{includes}namespace {name} {{\nusing std::printf;{helpers}{text.rstrip().removesuffix('}')}    return 0;\n}}\n}}\n"
        for side in ("before", "after"):
            (tmp / side / name).mkdir(parents=True)
            (tmp / side / name / "p.cpp").write_text(text, encoding="utf-8")
        report = switch(tmp / "after" / name, "p.cpp", *re.findall(r"--\S+", answers))
        if "does not compile as C++20" in report:
            wrong.append(report)
        for side in ("before", "after"): # The tool must not see what is in these functions.
            file = tmp / side / name / "p.cpp"
            text = file.read_text(encoding="utf-8")
            file.write_text(text + "".join(f"namespace {name} {{ {f} {{}} }}\n" for f in re.findall(r"^(void unseen\(.*\));", text, flags=re.M)), encoding="utf-8")

    with ThreadPoolExecutor() as pool:
        list(pool.map(one, names, parts[1::3], parts[2::3]))
    result = [outputs(tmp / side, [(n, f"{n}/p.cpp", f"{n}::program") for n in names], args.compiler, [f"-I{library}", *more]) for side, more in (("before", []), ("after", ["-DVIBES_CHECK_POINTERS"]))]
    for n in names:
        if result[0][n].startswith("failed") or result[0][n] != result[1][n]:
            wrong.append(f"{n}: prints {result[0][n]!r}, and after switching {result[1][n]!r}")


def classic(tmp):
    sizes = [l.split(",") for l in (root / "bench/classic/sizes.csv").read_text().splitlines()]
    column = {name: i for i, name in enumerate(sizes[0])}

    def one(row):
        name = row[0]
        done = []
        for side in ("before", "after"):
            folder = tmp / name / side
            folder.mkdir(parents=True)
            for f in (root / "bench/classic").glob("*.hpp"):
                shutil.copy(f, folder)
            text = (root / f"bench/classic/{name}.cpp").read_text(encoding="utf-8")
            (folder / f"{name}.cpp").write_text(text.replace("dsa::", "std::"), encoding="utf-8")
            report = switch(folder, f"{name}.cpp") if side == "after" else ""
            done.append(output(folder / f"{name}.cpp", *[a for k, a in zip(column, row) if k in ("small_n", "small_inputs")]))
        return name, done[0] == done[1], next(l for l in report.splitlines() if "replaced, in" in l), done[0]

    with ThreadPoolExecutor() as pool:
        for name, same, report, text in pool.map(one, sizes[1:]):
            print(f"{name:20} {'same' if same else 'DIFFERENT':10} {report}")
            if not same or not text:
                wrong.append(f"{name}: the program prints something else, or nothing")


with tempfile.TemporaryDirectory() as t:
    (classic if args.classic else cases if args.cases else small)(Path(t))
print("\n".join(wrong) or "Same output before and after.")
sys.exit(bool(wrong))
