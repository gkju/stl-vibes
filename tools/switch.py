#!/usr/bin/env python3
"""Switches a C++ project from std's containers and sorts to this library, without edits by hand.

    switch.py PROJECT [-- CMake options]     build, test, switch, build and test again
    switch.py PROJECT --undo                 put the original files back

It builds the project as it is and runs its tests. Then it lets tools/pointers change the
source files in place, builds again and runs the same tests. If the new version does not
build, or a test fails that passed before, the original files come back. Builds, logs and
the original files are kept in a folder next to the project, PROJECT-vibes.

CMake projects need nothing else. For other build systems, say how to build and test:

    switch.py PROJECT --build "make -j8" --clean "make clean" --test "make check"
"""

import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORES = os.cpu_count() or 1
SOURCES = {".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".cp", ".CPP"}
MADE_BY = "stl-vibes/tools/switch.py"
NAMES = ["c++", "g++", "clang++", *(f"g++-{n}" for n in range(11, 20)), *(f"clang++-{n}" for n in range(14, 30))]

# Runs the compiler with C++20 or later, our headers, and more options. In place of a
# compiler (@LOG@ set), it also writes down the command.
WRAPPER = """#!/bin/sh
n=$# std=
for a; do
    case $a in
        -std=c++98|-std=c++03|-std=c++0x|-std=c++11|-std=c++1y|-std=c++14|-std=c++1z|-std=c++17) set -- "$@" -std=c++20; std=1 ;;
        -std=gnu++98|-std=gnu++03|-std=gnu++0x|-std=gnu++11|-std=gnu++1y|-std=gnu++14|-std=gnu++1z|-std=gnu++17) set -- "$@" -std=gnu++20; std=1 ;;
        -std=*) set -- "$@" "$a"; std=1 ;;
        *) set -- "$@" "$a" ;;
    esac
done
shift $n
[ -n "$std" ] || set -- "$@" -std=gnu++20
"""


class failed(Exception):
    pass


def say(text):
    print(text, flush=True)


def log_end(path, lines=25):
    text = path.read_text(errors="replace").splitlines()
    errors = [i for i, l in enumerate(text) if re.search(r"\berror\b|Error \d", l)]
    first = max(0, errors[0] - 2) if errors else max(0, len(text) - lines)
    return "\n".join("    " + l[:220] for l in text[first : first + lines])


class project:
    def __init__(self, o):
        self.o = o
        self.source = o.project.resolve()
        self.work = (o.work or self.source.with_name(self.source.name + "-vibes")).resolve()
        self.state_file = self.work / "state.json"
        self.used = self.work / "launcher-used"
        self.other, self.clean = bool(o.build), o.clean
        if o.undo and (state := self.state()):
            self.other, self.clean = state["in_place"], o.clean or state["clean"]

    # ------------------------------------------------------------------ helpers

    def state(self):
        """What this script wrote down about the project, or None if it did not make the folder."""
        try:
            state = json.loads(self.state_file.read_text())
            return state if state["made_by"] == MADE_BY else None
        except (OSError, ValueError, KeyError, TypeError):
            return None

    def write_state(self, files):
        """files are the changed ones with their hashes, or None while they change."""
        new = self.state_file.with_name("state.json.new")
        new.write_text(json.dumps({"made_by": MADE_BY, "project": str(self.source), "clean": self.clean, "in_place": self.other, "files": files}, indent=1))
        new.replace(self.state_file)

    def own_folder(self):
        """Makes the work folder. Things in it get deleted, so it has to be ours."""
        if self.work == self.source or self.work in self.source.parents:
            raise failed(f"{self.work} contains the project. Choose another folder with --work.")
        if self.work.exists() and not self.work.is_dir():
            raise failed(f"{self.work} is not a folder. Choose another one with --work.")
        if self.work.exists() and any(self.work.iterdir()):
            state = self.state()
            if not state:
                raise failed(f"{self.work} has files that this script did not make. Choose an empty folder with --work.")
            if state["project"] != str(self.source):
                raise failed(f"{self.work} belongs to another project, {state['project']}. Choose another folder with --work.")
        self.work.mkdir(parents=True, exist_ok=True)
        self.write_state({})

    def run(self, name, command, cwd=None, env=None, shell=False):
        """Runs a command with its output in a log, and tells whether it worked."""
        log = self.work / f"{name}.log"
        shown = command if shell else shlex.join(map(str, command))
        with log.open("w") as f:
            f.write(f"$ {shown}\n")
            f.flush()
            code = subprocess.run(command, cwd=cwd, env=env, shell=shell, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL).returncode
        return code == 0, log

    def write_wrapper(self):
        """The script that every compiler call goes through."""
        more = [f"-I{ROOT / 'include'}", "-Wno-error", *(["-march=native"] if self.o.native else [])]
        end = "exec \"$@\" " + shlex.join(more) + "\n"
        launcher = self.work / "launcher"
        launcher.write_text(WRAPPER + f": > {shlex.quote(str(self.used))}\n" + end)
        launcher.chmod(0o755)
        if not self.other:
            return launcher
        shims = self.work / "bin"
        shutil.rmtree(shims, ignore_errors=True)
        shims.mkdir()
        for name in [*NAMES, *(C := ["cc", "gcc", "clang"])]:
            if real := shutil.which(name):
                shim = shims / name
                record = f'mkdir -p "$VIBES_COMMANDS" && printf \'%s\\0\' "$PWD" {shlex.quote(real)} "$@" > "$VIBES_COMMANDS/$$"\n'
                body, end = ("#!/bin/sh\n", "") if name in C else (WRAPPER, " " + shlex.join(more))
                shim.write_text(body + record + f"exec {shlex.quote(real)} \"$@\"{end}\n")
                shim.chmod(0o755)
        return launcher

    def tracked_changes(self):
        """C++ files with changes that git does not have yet."""
        r = subprocess.run(["git", "-C", self.source, "status", "--porcelain", "--untracked-files=no", "--ignore-submodules=all", "--", "."], capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"})
        if r.returncode and "not a git repository" not in r.stderr:
            raise failed(f"git could not say whether there are uncommitted changes:\n    {r.stderr.strip()}")
        return [l[3:] for l in r.stdout.splitlines()]

    def tool(self):
        """The compiled tools/pointers. Builds it if it is not there."""
        if self.o.tool:
            return self.o.tool.resolve()
        built = ROOT / "build" / "pointers"
        tool = built / "element-pointers"
        if not tool.exists() or tool.stat().st_mtime < max(f.stat().st_mtime for f in (ROOT / "tools" / "pointers").iterdir()):
            say("Building the switching tool")
            found = [(int(m[1]), p) for p in Path("/usr/lib").glob("llvm-*") if (m := re.fullmatch(r"llvm-(\d+)", p.name)) and (p / "lib/cmake/clang").exists()]
            where = [f"-DCMAKE_PREFIX_PATH={max(found)[1]}"] if found else []
            ok, log = self.run("tool", ["cmake", "-S", ROOT / "tools" / "pointers", "-B", built, "-DCMAKE_BUILD_TYPE=Release", *where])
            if not ok:
                raise failed(f"The tool needs Clang's development files. On Ubuntu and Debian:\n    apt install clang-<version> libclang-<version>-dev llvm-<version>-dev\nwith version 18 or later. See {log}.")
            ok, log = self.run("tool", ["cmake", "--build", built, "--parallel", str(CORES), "--target", "element-pointers"])
            if not ok:
                raise failed(f"Could not build the tool:\n{log_end(log)}")
        return tool

    # ------------------------------------------------------ building and testing

    def build(self, which):
        """Builds what is in the source folder now, in a folder of its own."""
        if self.other:
            env = {**os.environ, "PATH": f"{self.work / 'bin'}:{os.environ['PATH']}", "VIBES_COMMANDS": str(self.work / f"{which}-commands")}
            shutil.rmtree(env["VIBES_COMMANDS"], ignore_errors=True)
            if self.clean:
                self.run(f"{which}-clean", self.clean, cwd=self.source, env=env, shell=True)
            return self.run(f"{which}-build", self.o.build, cwd=self.source, env=env, shell=True)
        folder = self.work / which
        generator = ["-G", "Ninja"] if shutil.which("ninja") else []
        ok, log = self.run(f"{which}-configure", [
            "cmake", "-S", self.source, "-B", folder, *generator, "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
            f"-DCMAKE_CXX_COMPILER_LAUNCHER={self.work / 'launcher'}", "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF", *self.o.cmake])
        if not ok:
            raise failed(f"CMake could not configure the project:\n{log_end(log)}\nThe whole log is {log}. CMake options go after --.")
        targets = [x for t in self.o.target for x in ("--target", t)]
        return self.run(f"{which}-build", ["cmake", "--build", folder, "--parallel", str(self.o.jobs), *targets])

    def commands(self):
        """compile_commands.json for the tool, with the options that the wrapper adds."""
        entries = []
        if self.other:
            for f in sorted((self.work / "original-commands").glob("*")):
                cwd, *args = f.read_bytes().decode(errors="surrogateescape").split("\0")[:-1]
                for a in args[1:]:
                    if Path(a).suffix in SOURCES and (Path(cwd) / a).exists() and "-E" not in args and "-M" not in args and "-MM" not in args:
                        entries.append({"directory": cwd, "file": a, "arguments": [x for x in args if x == a or Path(x).suffix not in SOURCES]})
            if not entries:
                raise failed("The build did not call a C++ compiler by its name, such as g++ or c++. Does it use a full path? Try CXX=g++ in --build. If everything was built already, give a --clean command.")
        else:
            file = self.work / "original" / "compile_commands.json"
            if not file.exists():
                raise failed("CMake wrote no compile_commands.json. Install Ninja, or use a Makefile generator.")
            launcher = str(self.work / "launcher")
            for e in json.loads(file.read_text()):
                args = e.get("arguments") or shlex.split(e["command"])
                if args[0] == launcher: # Some versions of CMake write it down, some don't.
                    args = args[1:]
                if Path(e["file"]).suffix != ".c":
                    old = r"-std=(c|gnu)\+\+(98|03|0x|11|1y|14|1z|17)"
                    args = [re.sub(old, r"-std=\1++20", a) if re.fullmatch(old, a) else a for a in args]
                    if not any(a.startswith("-std=") for a in args):
                        args.append("-std=gnu++20")
                entries.append({"directory": e["directory"], "file": e["file"], "arguments": args})
        folder = self.work / "commands"
        folder.mkdir(exist_ok=True)
        (folder / "compile_commands.json").write_text(json.dumps(entries, indent=1))
        return folder, len({e["file"] for e in entries})

    def test(self, which, only=None):
        """The tests that pass and those that fail. Nothing if there are none."""
        if self.o.test:
            ok, _ = self.run(f"{which}-test", self.o.test.replace("{build}", str(self.work / which)), cwd=self.source, shell=True)
            return {self.o.test: ok}
        if self.other:
            return {}
        folder = self.work / which
        if not (folder / "CTestTestfile.cmake").exists():
            return {}
        pick = ["-R", "^(" + "|".join(re.escape(t) for t in only) + ")$"] if only else []
        _, log = self.run(f"{which}-test", ["ctest", "--test-dir", folder, "--parallel", str(self.o.jobs), "--timeout", "1500", *pick])
        return {m[1]: m[2] == "Passed" for m in re.finditer(r"Test\s+#\d+: (.+?) \.*\s*(Passed|\*\*\*\S+)", log.read_text(errors="replace"))}

    def printed(self, which):
        """What the tests printed, without times."""
        text = (self.work / f"{which}-test.log").read_text(errors="replace").replace(str(self.work / which), "")
        return re.sub(r"\d+\.\d+ ?(s|sec|ms)\b", "", text.split("\n", 1)[1])

    def measure(self, which):
        """The best time of three runs of --run, and a hash of what it printed."""
        command = self.o.run.replace("{build}", str(self.work / which) if not self.other else str(self.source))
        times, output = [], None
        for _ in range(3):
            start = time.perf_counter()
            r = subprocess.run(command, shell=True, cwd=self.source, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL)
            times.append(time.perf_counter() - start)
            if r.returncode:
                raise failed(f"This failed in the {which} version: {command}")
            output = hashlib.sha256(r.stdout).hexdigest()
        return min(times), output

    # ---------------------------------------------------------- the source files

    def others(self):
        """Folders that belong to other projects: git submodules and copies of test frameworks."""
        modules = self.source / ".gitmodules"
        r = re.findall(r"^\s*path\s*=\s*(.+?)\s*$", modules.read_text(errors="replace"), flags=re.M) if modules.exists() else []
        for folder, names, _ in os.walk(self.source):
            for n in [n for n in names if n == ".git" or re.fullmatch(r"(googletest|googlemock|gtest|gmock|catch2|doctest)([-_.\d].*)?", n, re.I)]:
                names.remove(n)
                if n != ".git":
                    r.append(str((Path(folder) / n).relative_to(self.source)))
        return r

    def switch(self, tool, commands, leave=(), stable=False):
        before = self.work / "before"
        shutil.rmtree(before, ignore_errors=True)
        command = [tool, "--apply", "-p", commands, f"--root={self.source}", f"--backup={before}", f"--vibes={ROOT / 'include'}", f"--leave={self.work}",
                   *(f"--leave={f}" for f in (*self.o.leave, *self.others(), *leave)), *(["--stable-only"] if stable or self.o.stable_only else [])]
        self.write_state(None) # For --undo, if this is interrupted.
        ok, log = self.run("switch", command)
        text = log.read_text(errors="replace")
        files = {}
        if before.exists():
            for f in sorted(p for p in before.rglob("*") if p.is_file()):
                name = str(f.relative_to(before))
                files[name] = hashlib.sha256((self.source / name).read_bytes()).hexdigest()
                shutil.copymode(self.source / name, before / name)
        self.write_state(files)
        if not files and not ok and not summary(text):
            raise failed(f"The tool did not work:\n{log_end(log)}")
        return files, text

    def still_switched(self):
        """The files that are not as they were, each with the hash that the tool left."""
        state = self.state()
        if not state:
            return {}
        before, files = self.work / "before", state["files"]
        if files is None: # The switch did not finish.
            files = {str(f.relative_to(before)): None for f in before.rglob("*") if f.is_file()}
        return {n: sha for n, sha in files.items() if not same(before / n, self.source / n)} # git may have put them back.

    def undo(self):
        """Puts back every file that is still as the tool left it. Returns how many, those
        with other changes, and those that it could not write."""
        files = self.still_switched()
        changed, errors = [], []
        for name, sha in files.items():
            now = self.source / name
            try:
                if sha and now.exists() and hashlib.sha256(now.read_bytes()).hexdigest() != sha:
                    changed.append(name)
                    continue
                now.parent.mkdir(parents=True, exist_ok=True)
                deleted = not now.exists()
                shutil.copyfile(self.work / "before" / name, now)
                if deleted and sha:
                    shutil.copymode(self.work / "before" / name, now)
            except OSError as e:
                errors.append(f"{name}: {e.strerror}")
        if self.state():
            self.write_state(self.still_switched())
        return len(files) - len(changed) - len(errors), changed, errors

    def clean_up(self):
        """After an undo. A build in the source folder left compiled files of the switched
        version there, and not every Makefile knows which of them use a changed header."""
        if not self.other or not list(self.work.glob("switched*-build.log")):
            return
        if not self.clean:
            say("The compiled files in the project are still those of the switched version. Delete them all before you build again, or give the command for it with --undo --clean.")
        elif self.run("undo-clean", self.clean, cwd=self.source, shell=True)[0]:
            say(f"The compiled files of the switched version are gone too: {self.clean}")
        else:
            say(f"This failed: {self.clean}\nThe compiled files in the project are still those of the switched version. Delete them all before you build again.")

    def give_up(self, why):
        """Undoes the switch and stops."""
        _, changed, errors = self.undo()
        left = [*(f"{c}: changed during the build" for c in changed), *errors]
        self.clean_up()
        back = "so the original files are back" if not left else f"but these files could not be put back. The originals are in {self.work / 'before'}:\n" + "\n".join("    " + l for l in left) + "\nThe others are back"
        raise failed(why.replace("{back}", back))


def same(a, b):
    try:
        return a.read_bytes() == b.read_bytes()
    except OSError:
        return False


def summary(text):
    """The last lines of what the tool says: how many of each type."""
    return next((l for l in text.splitlines() if re.search(r"algorithm calls? replaced|left in std|, in \d+ files?\.$", l)), "")


def switch(p):
    o = p.o
    if p.still_switched():
        raise failed("This project is already switched. Undo that first, with --undo.")
    if not p.other and not (p.source / "CMakeLists.txt").exists():
        raise failed("No CMakeLists.txt here. For another build system, give the commands with --build, --clean and --test.")
    if changes := p.tracked_changes():
        raise failed("These files have changes that are not committed, so commit or stash them first:\n" + "\n".join("    " + c for c in changes[:10]))
    p.own_folder()
    tool = p.tool()
    p.write_wrapper()

    say("1/4 Building the original, as C++20")
    ok, log = p.build("original")
    if not ok:
        raise failed(f"The project does not build as C++20, even before the switch:\n{log_end(log)}\nThe whole log is {log}.")
    if not p.other and not p.used.exists():
        raise failed("The project does not use the compiler launcher that CMake was given. Does it set CMAKE_CXX_COMPILER_LAUNCHER itself, for example for ccache? Turn that off with an option after --, and remove " + str(p.work) + ".")
    tests = p.test("original")
    if tests:
        say(f"    {sum(tests.values())} of {len(tests)} tests pass")
        old = p.printed("original")
    before = p.measure("original") if o.run else None

    commands, count = p.commands()
    say(f"2/4 Checking every container in {count} source files and switching. This can take two to four times as long as the build")
    leave, stable = [], False
    for attempt in range(5):
        files, text = p.switch(tool, commands, leave, stable)
        if not files:
            say("    Nothing to switch.")
            return True
        say(f"    {summary(text)}")
        if unread := re.search(r"^(\d+) of \d+ files had errors", text, re.M):
            say(f"    Clang cannot compile {unread[1]} of the files. They stay as they are, and containers that they may use don't get a fast type")

        say("3/4 Building the switched version")
        ok, log = p.build("switched")
        if ok:
            break
        # Clang accepted these files, but this compiler does not. Leave them as they are.
        output = log.read_text(errors="replace")
        broken = sorted(f for f in files if re.search(re.escape(f) + r":\d+", output))
        if attempt == 4 or stable:
            p.give_up(f"The switched version does not build, {{back}}:\n{log_end(log)}\nThe whole log is {log}.")
        _, changed, errors = p.undo()
        if changed or errors:
            p.give_up("The switched version does not build, {back}.")
        if broken and attempt < 3:
            leave += broken
            say(f"    It does not build. Trying again without {', '.join(broken[:5])}")
        else:
            leave, stable = [], True
            say("    It does not build. Trying again with only the types that follow the standard")

    say("4/4 Testing the switched version")
    after = p.test("switched", None)
    worse = [t for t, passed in tests.items() if passed and not after.get(t)]
    if worse and not o.test:
        again = p.test("switched", worse) # Some tests fail now and then.
        worse = [t for t in worse if not again.get(t)]
    if worse:
        which = ":\n" + "\n".join("    " + t for t in worse[:10]) + f"\nSee {p.work / 'switched-test.log'}."
        if o.keep:
            raise failed("These tests passed before and fail now" + which)
        p.give_up("Tests that passed before fail now, {back}" + which)
    if tests:
        say(f"    {sum(after.values())} of {len(after)} tests pass")
        if o.test and not any(tests.values()):
            say("    This test command also failed before the switch. It prints " + ("the same as before." if p.printed("switched") == old else f"something else now, so compare original-test.log and switched-test.log in {p.work}."))
    else:
        say("    The project has no tests that this can run. Test it before you rely on it.")
    if before:
        now = p.measure("switched")
        say(f"    {o.run}: {before[0]:.2f} s before, {now[0]:.2f} s now ({before[0] / now[0]:.2f}x)" + ("" if before[1] == now[1] else ". What it prints has CHANGED"))

    say(f"\nSwitched {len(files)} files. The reasons for each container are in {p.work / 'switch.log'}.")
    docker = os.environ.get("VIBES_IN_DOCKER") # Its paths mean nothing outside.
    if p.other or docker:
        say(f"Compile it as C++20 with -I{'<stl-vibes>' if docker else ROOT}/include.")
    else:
        say(f"The new build is in {p.work / 'switched'}. For your own build, compile as C++20 with our headers, for example:\n    cmake -B build -DCMAKE_CXX_COMPILER_LAUNCHER={p.work / 'launcher'}")
    undo = "the same docker command" if docker else shlex.join(["python3", sys.argv[0], str(o.project), *(["--work", str(o.work)] if o.work else [])])
    say(f"To undo: {undo} --undo")
    return True


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("project", type=Path)
    a.add_argument("--undo", action="store_true", help="put the original files back")
    a.add_argument("--stable-only", action="store_true", help="only use types whose elements stay in place, as in std")
    a.add_argument("--leave", action="append", default=[], metavar="PATH", help="don't change this file or folder, such as a copy of another project")
    a.add_argument("--target", action="append", default=[], help="build only this CMake target")
    a.add_argument("--native", action="store_true", help="compile both versions with -march=native. The library is fastest with AVX-512")
    a.add_argument("--run", metavar="COMMAND", help="also time this command before and after, and compare what it prints. {build} is the build folder")
    a.add_argument("--build", metavar="COMMAND", help="how to build a project that does not use CMake")
    a.add_argument("--clean", metavar="COMMAND", help="how to clean it, so that everything is built again")
    a.add_argument("--test", metavar="COMMAND", help="how to test the project, if not with CTest")
    a.add_argument("--keep", action="store_true", help="keep the switched files if a test fails")
    a.add_argument("--work", type=Path, metavar="DIR", help="folder for builds and logs (default: PROJECT-vibes)")
    a.add_argument("--tool", type=Path, help="a compiled element-pointers")
    a.add_argument("--jobs", "-j", type=int, default=CORES)
    args = sys.argv[1:]
    cmake = []
    if "--" in args:
        cmake = args[args.index("--") + 1 :]
        args = args[: args.index("--")]
    o = a.parse_args(args)
    o.cmake = cmake
    p = project(o)
    if not p.source.is_dir():
        sys.exit(f"{o.project} is not a folder.")
    try:
        if o.undo:
            state = p.state()
            if not state or state["files"] == {}:
                say("Nothing to undo.")
                return
            n, changed, errors = p.undo()
            say(f"{n} files are as they were." if n or changed or errors else "Every file is already as it was.")
            p.clean_up()
            left = ""
            if changed:
                left += "These have changed since the switch, so they stay:\n" + "\n".join("    " + c for c in changed) + "\n"
            if errors:
                left += "These could not be put back. Run this again when they can be written:\n" + "\n".join("    " + e for e in errors) + "\n"
            if left:
                sys.exit(left + f"The originals are in {p.work / 'before'}.")
            return
        switch(p)
    except failed as e:
        sys.exit(f"\n{e}")


if __name__ == "__main__":
    main()
