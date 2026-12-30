#!/usr/bin/env python3
"""Switches a C++ project from std's containers and sorts to this library, without edits by hand.

    switch.py PROJECT [-- CMake options]     build, test, switch, build and test again
    switch.py PROJECT --profile COMMAND      choose from a recording of this command (pogo++)
    switch.py PROJECT --undo                 put the original files back

It builds the project as it is and runs its tests. Then it lets tools/pointers change the
source files in place, builds again and runs the same tests. If the new version does not
build, or a test fails that passed before, the original files come back. Builds, logs and
the original files are kept in a folder next to the project, PROJECT-vibes.

CMake projects need nothing else. For other build systems, say how to build and test:

    switch.py PROJECT --build "make -j8" --clean "make clean" --test "make check"

With --profile, it first builds a version that records what the command does with its sets
and maps of numbers. tools/profile replays that on every type. Only if one that is made for
the recorded keys is faster, and the command then really takes less time, does the project
stay changed.
"""

import argparse
import contextlib
import hashlib
import json
import os
import platform
import re
import shlex
import shutil
import signal
import subprocess
import sys
import threading
import time
import traceback
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORES = os.cpu_count() or 1
SOURCES = {".c", ".cc", ".cpp", ".cxx", ".c++", ".C", ".cp", ".CPP"}
MADE_BY = "stl-vibes/tools/switch.py"
TEST_LIMIT = 25 * 60 # Seconds for each test, unless the project says another limit.
ENDED = re.compile(r"Test\s+#(\d+): (.+?) \.*\s*(Passed|\*\*\*(?:Not Run(?: \(Disabled\))?|\w+))") # In what CTest prints.
CACHE = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "stl-vibes"
BUILDS = ROOT / "build" if os.access(ROOT, os.W_OK) else CACHE / hashlib.sha256(str(ROOT).encode()).hexdigest()[:16]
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


def ways_to_stop():
    """Ctrl-C, kill, and closing the terminal, unless the caller ignores them, as nohup does."""
    return [s for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP) if signal.getsignal(s) != signal.SIG_IGN]


class stopping:
    starting = late = False
    last = -1.0


def stop(*_):
    """A command that is just being started has to be known first, or nobody could stop it.
    Signals that come together, as when a terminal closes, count as one. A later one counts
    again, because Python drops the exception if it happens to run a destructor."""
    if time.monotonic() - stopping.last > 1:
        stopping.last = time.monotonic()
        if not stopping.starting:
            raise KeyboardInterrupt
        stopping.late = True


@contextlib.contextmanager
def not_stopped():
    """Nothing can stop what is done in here halfway."""
    stops = {s: signal.signal(s, signal.SIG_IGN) for s in ways_to_stop()}
    try:
        yield
    finally:
        for s, was in stops.items():
            signal.signal(s, was)


def call(command, **more):
    """Runs a command and returns its exit code and output. If this script is stopped, so is
    all that the command started. A make that goes on would write files after the undo."""
    r = None
    try:
        stopping.starting = True
        r = subprocess.Popen(command, stdin=subprocess.DEVNULL, start_new_session=True, **more)
        stopping.starting = False
        if stopping.late:
            raise KeyboardInterrupt
        output = r.communicate()[0]
        return r.returncode, output
    except BaseException:
        stopping.last = time.monotonic()
        stopping.starting = stopping.late = False
        if r:
            with not_stopped(), contextlib.suppress(ProcessLookupError): # Until none is left.
                for i in range(100):
                    os.killpg(r.pid, signal.SIGTERM if i == 0 else 0 if i < 50 else signal.SIGKILL)
                    r.poll()
                    time.sleep(0.1)
        stopping.last = time.monotonic() # Time to get to the undo, if somebody keeps pressing Ctrl-C.
        raise


class plain:
    """How the script tells what it does. tools/stl-vibes has another one."""

    quiet = 60 # Seconds until something is said about tests that still run.

    def plan(self, count):
        self.at, self.count = 0, count

    def step(self, text):
        self.at += 1
        self.say(f"{self.at}/{self.count} {text}")

    def part(self, text):
        """The second half of a step."""

    def first(self, text, indent=""):
        """Something that is only needed once."""
        self.say(indent + text)

    def again(self):
        """The step did not work, and comes once more."""
        self.at -= 1

    def failed(self):
        """The step did not work, and there is no other."""

    def say(self, text):
        print(text, flush=True)

    def warn(self, text):
        """The step worked, but the user has to know something."""
        self.say("    WARNING: " + text.replace("\n", "\n    "))

    def testing(self, seconds, running, done, count):
        """Comes about once a second while tests run. running has the name, the seconds and
        the limit of each. The first two have no count if it is one command for all tests."""
        if seconds >= self.quiet:
            self.quiet = seconds + 5 * 60
            print("    " + still_testing(seconds, running, done, count), flush=True)

    def nothing(self, p):
        self.say("    Nothing to switch.")

    def switched(self, p, files, places, used):
        """The end, when all went well."""
        o = p.o
        say(f"\nSwitched {len(files)} file{'' if len(files) == 1 else 's'}. The reasons for each container are in {p.work / 'switch.log'}.")
        if o.profile:
            say("These types come from the recording:\n" + "\n".join(f"    {places.get(n, '?')}: {n}" for n in used))
        choices = f" and -include {p.work / 'choices.hpp'}" if o.profile else ""
        docker = os.environ.get("VIBES_IN_DOCKER") # Its paths mean nothing outside.
        if p.other or docker:
            say(f"Compile it as C++20 with -I{'<stl-vibes>' if docker else ROOT}/include{choices}.")
        else:
            say(f"The new build is in {p.work / 'switched'}. For your own build, compile as C++20 with our headers{choices}, for example:\n    cmake -B build -DCMAKE_CXX_COMPILER_LAUNCHER={p.work / 'launcher'}")
        undo = "the same docker command" if docker else shlex.join(["python3", sys.argv[0], str(o.project), *(["--work", str(o.work)] if o.work else [])])
        say(f"To undo: {undo} --undo")


shown = plain()


def minutes(seconds):
    n, unit = (round(seconds), "second") if seconds < 60 else (round(seconds / 60), "minute")
    return f"{n} {unit}{'' if n == 1 else 's'}"


def how_ended(end, limit=None):
    return f"stopped after {minutes(limit)}" if end == "Timeout" and limit else "crashes" if end.startswith("Exception") else "could not start" if end == "Not Run" else ""


def still_testing(seconds, running, done, count):
    if not count:
        return f"Still testing after {minutes(seconds)}, with {running[0][0]}. It has no time limit here, so if it hangs, stop it with Ctrl-C."
    names = [f"{name} (for {minutes(t)}, " + (f"stopped after {minutes(limit)})" if limit else "no time limit)") for name, t, limit in running]
    more = f" and {len(names) - 3} more" if len(names) > 3 else ""
    return f"Still testing after {minutes(seconds)}, {done} of {count} tests are done." + (f" Running now: {', '.join(names[:3])}{more}." if names else "")


def say(text):
    shown.say(text)


def step(text):
    shown.step(text)


def log_end(path, lines=25):
    text = path.read_text(errors="replace").splitlines()
    errors = [i for i, l in enumerate(text) if re.search(r"\berror\b|Error \d", l)]
    first = max(0, errors[0] - 2) if errors else max(0, len(text) - lines)
    return "\n".join("    " + l[:220] for l in text[first : first + lines])


def clang_folder():
    """The newest Clang with development files, where Ubuntu and Debian put them."""
    found = [(int(m[1]), p) for p in Path("/usr/lib").glob("llvm-*") if (m := re.fullmatch(r"llvm-(\d+)", p.name)) and (p / "lib/cmake/clang").exists()]
    return max(found)[1] if found else None


def choice(name, key, distribution):
    """The C++ that gives the containers with this name their distribution."""
    line = f'template<> struct vibes::choice<"{name}"> {{ using distribution = {distribution}; }};\n'
    # As in tools/profile. Before version 18, Clang has no floating-point template arguments. It keeps the tree.
    if key.startswith("f") and re.fullmatch(r"vibes::dist::(uniform|dense)<.+>", distribution):
        return f"#if !defined(__clang__) || __clang_major__ >= 18\n{line}#endif\n"
    return line


class project:
    def __init__(self, o):
        self.o = o
        self.source = o.project.resolve()
        self.work = (o.work or self.source.with_name(self.source.name + "-vibes")).resolve()
        self.state_file = self.work / "state.json"
        self.used = self.work / "launcher-used"
        self.started = False
        self.snapshot = False # Whether to keep a copy of the built original, if the build is in the project.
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
        self.started = True

    def run(self, name, command, cwd=None, env=None, shell=False, watch=None):
        """Runs a command with its output in a log, and tells whether it worked. watch is
        called about once a second with the log."""
        log = self.work / f"{name}.log"
        shown = command if shell else shlex.join(map(str, command))
        with log.open("w") as f:
            f.write(f"$ {shown}\n")
            f.flush()
            over = threading.Event()

            def look():
                while not over.wait(1):
                    watch(log)

            looks = threading.Thread(target=look, daemon=True)
            if watch:
                looks.start()
            try:
                code, _ = call(command, cwd=cwd, env=env, shell=shell, stdout=f, stderr=subprocess.STDOUT)
            finally:
                over.set()
                if watch:
                    looks.join(5)
        return code == 0, log

    def write_wrapper(self, *extra):
        """The script that every compiler call goes through."""
        more = [f"-I{ROOT / 'include'}", "-Wno-error", *(["-march=native"] if self.o.native else []), *extra]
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
        built = BUILDS / "pointers"
        tool = built / "element-pointers"
        if not tool.exists() or tool.stat().st_mtime < max(f.stat().st_mtime for f in (ROOT / "tools" / "pointers").iterdir()):
            shown.first("Building the switching tool")
            where = [f"-DCMAKE_PREFIX_PATH={clang}"] if (clang := clang_folder()) else []
            ok, log = self.run("tool", ["cmake", "-S", ROOT / "tools" / "pointers", "-B", built, "-DCMAKE_BUILD_TYPE=Release", *where])
            if not ok:
                raise failed(f"The tool needs Clang's development files. On Ubuntu and Debian:\n    apt install clang-<version> libclang-<version>-dev llvm-<version>-dev\nwith version 18 or later. See {log}.")
            ok, log = self.run("tool", ["cmake", "--build", built, "--parallel", str(CORES), "--target", "element-pointers"])
            if not ok:
                raise failed(f"Could not build the tool:\n{log_end(log)}")
        return tool

    def profiler(self, commands):
        """The compiled tools/profile. It has to replay with the processor options of the
        project, because the fastest type depends on them."""
        if self.o.profiler:
            return self.o.profiler.resolve()
        used = [a[7:] for e in json.loads((commands / "compile_commands.json").read_text()) for a in e["arguments"] if a.startswith("-march=")]
        arch = "native" if self.o.native else used[-1] if used else {"arm64": "armv8-a", "aarch64": "armv8-a"}.get(platform.machine(), "x86-64")
        built = BUILDS / f"profile-{arch}"
        if not (built / "profile").exists():
            shown.first(f"Building the tool that compares the types, for {arch}. This takes a few minutes, but only the first time", "    ")
        ok, log = self.run("profiler", ["cmake", "-S", ROOT / "tools" / "profile", "-B", built, "-DCMAKE_BUILD_TYPE=Release", f"-DVIBES_ARCH={arch}"])
        if ok:
            ok, log = self.run("profiler", ["cmake", "--build", built, "--parallel", str(self.o.jobs)])
        if not ok:
            raise failed(f"Could not build tools/profile:\n{log_end(log)}")
        return built / "profile"

    # ------------------------------------------------------ building and testing

    def renamed(self, text, to):
        """text, which is str or bytes, with another path for the project's folder. It can have
        two names in there, if somebody got to it through a link."""
        names = {str(self.source), os.path.abspath(self.o.project)}
        if os.path.isabs(here := os.environ.get("PWD", "")) and os.path.realpath(here) == os.getcwd():
            names.add(os.path.normpath(os.path.join(here, self.o.project)))
        names = "|".join(re.escape(n) for n in sorted(names, key=len, reverse=True))
        # With a project in /src, $(top)/src is another folder, but -I/src is not.
        pattern = rf"(?:(?<![^\s\0=:;,'\"`(\[{{<>|&@])|(?<=-[ILBF])|(?<=-isystem))(?:{names})(?![\w.-])"
        if isinstance(text, bytes):
            return re.sub(os.fsencode(pattern), lambda _: os.fsencode(to), text)
        return re.sub(pattern, lambda _: str(to), text)

    def environment(self, which):
        """What makes a build or a test in the source folder use the wrappers."""
        return {**os.environ, "PATH": f"{self.work / 'bin'}:{os.environ['PATH']}", "VIBES_COMMANDS": str(self.work / f"{which}-commands")}

    def build(self, which):
        """Builds what is in the source folder now, in a folder of its own."""
        if self.other:
            env = self.environment(which)
            shutil.rmtree(env["VIBES_COMMANDS"], ignore_errors=True)
            if self.clean:
                self.run(f"{which}-clean", self.clean, cwd=self.source, env=env, shell=True)
            return self.run(f"{which}-build", self.o.build, cwd=self.source, env=env, shell=True)
        folder = self.work / which
        generator = ["-G", "Ninja"] if shutil.which("ninja") else []
        ok, log = self.run(f"{which}-configure", [
            "cmake", "-S", self.source, "-B", folder, *generator, "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
            f"-DCMAKE_CXX_COMPILER_LAUNCHER={self.work / 'launcher'}", "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF", *self.o.cmake])
        if not ok and which != "original":
            self.give_up(f"CMake could not configure the {which} version, {{back}}:\n{log_end(log)}\nThe whole log is {log}.")
        if not ok:
            raise failed(f"CMake could not configure the project:\n{log_end(log)}\nThe whole log is {log}. CMake options go after --.")
        targets = [x for t in self.o.target for x in ("--target", t)]
        return self.run(f"{which}-build", ["cmake", "--build", folder, "--parallel", str(self.o.jobs), *targets])

    def commands(self):
        """compile_commands.json for the tool, with the options that the wrapper adds."""
        entries = []
        if self.other:
            for f in sorted((self.work / "original-commands").glob("*")):
                cwd, *args = self.renamed(f.read_bytes(), self.source).decode(errors="surrogateescape").split("\0")[:-1]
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

    def has_tests(self, which):
        return bool(self.o.test) or not self.other and (self.work / which / "CTestTestfile.cmake").exists()

    def test(self, which, only=None, without=()):
        """The tests that pass and those that fail. Nothing if there are none. self.ended says
        how each one ended, in the words of CTest, and self.names what CTest calls it."""
        start = time.monotonic()
        shown.quiet = plain.quiet
        self.ended, self.names = {}, {}
        if self.o.test:
            def watch(log):
                t = time.monotonic() - start
                shown.testing(t, [(self.o.test, t, None)], 0, 0)

            ok, _ = self.run(f"{which}-test", self.o.test.replace("{build}", str(self.work / which)), cwd=self.source, shell=True, watch=watch,
                             env=self.environment(which) if self.other else None) # make check often compiles the tests.
            return {self.o.test: ok}
        if not self.has_tests(which):
            return {}
        folder = self.work / which
        names = lambda tests: "^(" + "|".join(re.escape(t) for t in tests) + ")$"
        pick = ["-R", names(only)] if only else ["-E", names(without)] if without else []
        self.limits = self.time_limits(folder)
        count, since = len(only or self.limits) - len(without), {}

        def watch(log):
            now, text = time.monotonic(), log.read_text(errors="replace")
            done = {m[2] for m in ENDED.finditer(text)}
            for t in re.findall(r"^ +Start +\d+: (.+)$", text, re.M):
                since.setdefault(t, now)
            running = [(t, now - s, self.limits.get(t, TEST_LIMIT)) for t, s in since.items() if t not in done]
            shown.testing(now - start, running, len(done), max(count, len(done)))

        _, log = self.run(f"{which}-test", ["ctest", "--test-dir", folder, "--parallel", str(self.o.jobs), "--timeout", str(TEST_LIMIT), *pick], watch=watch)
        found = [(m[1], m[2], m[3].strip("*")) for m in ENDED.finditer(log.read_text(errors="replace"))]
        same = Counter(name for _, name, _ in found) # Tests of two folders can have the same name.
        for number, name, end in found:
            t = name if same[name] == 1 else f"{name} (test {number})"
            self.ended[t], self.names[t] = end, name
        self.ended.update(dict.fromkeys(without, "Skipped"))
        return {t: end == "Passed" for t, end in self.ended.items()}

    def time_limits(self, folder):
        """How many seconds CTest gives each test. None is for no limit."""
        try:
            _, found = call(["ctest", "--test-dir", folder, "--show-only=json-v1"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            return {t["name"]: next((x["value"] or None for x in t.get("properties", []) if x["name"] == "TIMEOUT"), TEST_LIMIT) for t in json.loads(found)["tests"]}
        except (OSError, ValueError, KeyError, TypeError):
            return {}

    def tell_tests(self, tests):
        """Says how many tests pass. Returns those that fail, which leaves out the skipped ones."""
        skipped = [t for t, end in self.ended.items() if end in ("Skipped", "Not Run (Disabled)")]
        say(f"    {sum(tests.values())} of {len(tests)} tests pass" + (f", {len(skipped)} skipped" if skipped else ""))
        return [t for t, passed in tests.items() if not passed and t not in skipped]

    def failed_before(self, tests, failing):
        """The warning about tests that fail in the original."""
        if self.o.test:
            shown.warn(f"This test command fails without our library too, so it says nothing about the switch: {self.o.test}\nIts output is in {self.work / 'original-test.log'}.")
            return
        one, lines = len(failing) == 1, []
        for t in failing[:10]:
            end = self.ended[t]
            how = how_ended(end, self.limits.get(self.names[t], TEST_LIMIT))
            lines.append(f"    {t}" + (f" ({how})" if how else ""))
        if len(failing) > 10:
            lines.append(f"    and {len(failing) - 10} more")
        shown.warn(("This test fails" if one else f"These {len(failing)} tests fail") + f" without our library too, so {'it says' if one else 'they say'} nothing about the switch:\n" + "\n".join(lines)
                   + ("" if any(tests.values()) else "\nNo other test passes, so nothing will check the switched version.") + f"\nThe output of CTest is in {self.work / 'original-test.log'}.")

    def printed(self, which):
        """What the tests printed, without times."""
        text = (self.work / f"{which}-test.log").read_text(errors="replace").replace(str(self.work / which), "")
        return re.sub(r"\d+\.\d+ ?(s|sec|ms)\b", "", text.split("\n", 1)[1])

    def command(self, text, which):
        return text.replace("{build}", str(self.work / which) if not self.other else str(self.source))

    def record(self, which, profiler):
        """Runs --profile in the recording version. Returns what tools/profile found, by name."""
        trace, choices = self.work / "app.trace", self.work / "choices.json"
        trace.unlink(missing_ok=True)
        limit = os.environ.get("VIBES_TRACE_LIMIT", "1024") # MB
        env = {**os.environ, "VIBES_TRACE": str(trace), "VIBES_TRACE_LIMIT": limit}
        ok, log = self.run("record", self.command(self.o.profile, which), cwd=self.source, env=env, shell=True)
        if not ok:
            raise failed(f"This failed while recording: {self.o.profile}\n{log_end(log)}")
        if not trace.exists():
            return {}
        size = trace.stat().st_size
        if size > float(limit) * 2**20 * 0.99:
            say(f"    The recording is full after {limit} MB, so the rest of the run does not count. VIBES_TRACE_LIMIT changes that")
        ok, log = self.run("profile", [profiler, trace, "--json", choices])
        trace.unlink() # Often a gigabyte.
        if not ok:
            raise failed(f"tools/profile did not work:\n{log_end(log)}")
        found = json.loads(choices.read_text())
        sites, keys = {}, {}
        for s in found["sites"]: # Those with the most calls come first.
            keys.setdefault(s["site"], set()).add(s["key"])
            if not self.o.hash_tables: # One run can't prove that nobody needs the order.
                s.pop("if_order_is_never_needed", None)
            if s["pick"]:
                sites.setdefault(s["site"], s)
        sites = {n: s for n, s in sites.items() if len(keys[n]) == 1} # A choice is for one type of key.
        choices.write_text(json.dumps({**found, "sites": list(sites.values())}, indent=1))
        # Not with --header, which leaves out the containers in a class, such as a::b.
        text = "// Written by tools/switch.py from a recording. Include it first in every C++ file, with -include.\n#pragma once\n#include <vibes/tuned.hpp>\n\n"
        for i, (name, s) in enumerate(sites.items()):
            if s["distribution"]:
                table = re.search(r"struct (\w+)", s["definitions"])
                unique = lambda t: re.sub(rf"\b{table[1]}\b", f"{table[1]}_{i}", t) if table else t
                text += unique(s["definitions"]) + choice(name, s["key"], unique(s["distribution"]))
        (self.work / "choices.hpp").write_text(text)
        return sites

    def keep_original(self):
        """A copy of the project as it is, with what the build made, to compare with later."""
        try:
            self.copy_to(self.work / "original-tree")
        except OSError as e: # Many errors come as one.
            shutil.rmtree(self.work / "original-tree", ignore_errors=True)
            say(f"    Could not keep a copy of the original to time later: {str(e)[:200]}")

    def copy_to(self, copy):
        def skip(folder, names):
            paths = [Path(folder) / n for n in names]
            return [f.name for f in paths if f.name == ".git" or f == self.work or not (f.is_symlink() or f.is_file() or f.is_dir())]

        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(self.source, copy, symlinks=True, ignore=skip)

    def measure(self, which, once=False):
        """The best time of three runs of --run, or more if they are short, and a hash of what it printed."""
        command = self.command(self.o.run or self.o.profile, which)
        copy = self.work / "original-tree"
        cwd = copy if once and self.other and which == "original" else self.source # With once, the source is switched.
        times, output = [], None
        while not times or (not once and (len(times) < 3 or (sum(times) < 1 and len(times) < 50))):
            start = time.perf_counter()
            code, printed = call(command, shell=True, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            times.append(time.perf_counter() - start)
            if code:
                raise failed(f"This failed in the {which} version: {command}")
            output = hashlib.sha256(printed).hexdigest()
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

    def tool_options(self, commands, leave=(), stable=False, root=None):
        """root is a copy of the project."""
        leave = [*self.o.leave, *self.others(), *leave]
        if root:
            leave = [str(root / Path(f).relative_to(self.source)) if Path(f).is_relative_to(self.source) else f for f in leave]
        return ["-p", commands, f"--root={root or self.source}", f"--vibes={ROOT / 'include'}", *([] if root and root.is_relative_to(self.work) else [f"--leave={self.work}"]), f"--report={self.work / 'report.json'}",
                *(f"--leave={f}" for f in leave), *(f"--accept={n}" for n in self.o.accept), *(["--stable-only"] if stable or self.o.stable_only else [])]

    def switch(self, tool, commands, leave=(), stable=False, more=()):
        before = self.work / "before"
        shutil.rmtree(before, ignore_errors=True)
        command = [tool, "--apply", f"--backup={before}", *self.tool_options(commands, leave, stable), *more]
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
            files = {n: None for n in files if not unfinished(before / n, self.source / n)}
        return {n: sha for n, sha in files.items() if not same(before / n, self.source / n)} # git may have put them back.

    def undo(self):
        """Puts back every file that is still as the tool left it. Returns how many, those
        with other changes, and those that it could not write. Nothing can stop it halfway."""
        with not_stopped():
            return self.put_back()

    def put_back(self):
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
        if not self.other or not [*self.work.glob("switched*-build.log"), *self.work.glob("recording-build.log")]:
            return
        if not self.clean:
            say("The compiled files in the project are still those of the switched version. Delete them all before you build again, or give the command for it with --undo --clean.")
            return
        try:
            cleaned = self.run("undo-clean", self.clean, cwd=self.source, shell=True)[0]
        except KeyboardInterrupt: # The source files are back already.
            cleaned = False
        if cleaned:
            say(f"The compiled files of the switched version are gone too: {self.clean}")
        else:
            say(f"This failed or was stopped: {self.clean}\nThe compiled files in the project are still those of the switched version. Delete them all before you build again.")

    def give_up(self, why):
        """Undoes the switch and stops."""
        shown.failed()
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


def unfinished(copy, source):
    """Whether the tool was stopped while it copied this file. Then it had not changed it yet."""
    try:
        return len(a := copy.read_bytes()) < len(b := source.read_bytes()) and b.startswith(a)
    except OSError:
        return False


def summary(text):
    """The last lines of what the tool says: how many of each type."""
    return next((l for l in text.splitlines() if re.search(r"algorithm calls? replaced|left in std|, in \d+ files?\.$", l)), "")


def change(p, tool, commands, which, leave=(), more=()):
    """Switches the source files and builds them. What does not build goes back to std.
    Returns the changed files, what the tool said, and the files that it had to leave."""
    leave, stable = list(leave), False
    for attempt in range(5):
        files, text = p.switch(tool, commands, leave, stable, more)
        if not files:
            return files, text, leave
        say(f"    {summary(text)}")
        if unread := re.search(r"^(\d+) of \d+ files had errors", text, re.M):
            say(f"    Clang cannot compile {unread[1]} of the files. They stay as they are, and containers that they may use don't get a fast type")
        step(f"Building the {which} version")
        ok, log = p.build(which)
        if ok:
            return files, text, leave
        # Clang accepted these files, but this compiler does not. Leave them as they are.
        output = log.read_text(errors="replace")
        broken = sorted(f for f in files if re.search(re.escape(f) + r":\d+", output))
        if attempt == 4 or stable or (which == "recording" and not broken):
            p.give_up(f"The {which} version does not build, {{back}}:\n{log_end(log)}\nThe whole log is {log}.")
        _, changed, errors = p.undo()
        if changed or errors:
            p.give_up(f"The {which} version does not build, {{back}}.")
        if broken and attempt < 3:
            leave += broken
            say(f"    It does not build. Trying again without {', '.join(broken[:5])}")
        else:
            leave, stable = [], True
            say("    It does not build. Trying again with only the types that follow the standard")
        shown.again()


def named(p, files):
    """Where the changed files name a container for tools/profile: {name: "file:line"}."""
    r = {}
    for f in files:
        now, before = ((d / f).read_text(errors="replace").splitlines() for d in (p.source, p.work / "before"))
        for i, l in enumerate(now, 1): # Added lines are #includes at the top.
            r |= {n: f"{f}:{i - len(now) + len(before)}" for n in re.findall(r'\bvibes::tuned_(?:map|set)<"([^"]+)"', l)}
    return r


def choose(p, tool, commands):
    """pogo++: records what the program does with its sets and maps of numbers, and puts
    the original files back. Returns the types that pay off as {name: what profile found},
    where each container is, and the files that did not build."""
    profiler = p.profiler(commands)
    p.write_wrapper("-DVIBES_RECORD")
    files, _, leave = change(p, tool, commands, "recording", more=["--tuned"])
    places = named(p, files)
    if not places:
        p.undo()
        say("    No set or map of numbers can be changed, so there is nothing to record.")
        return {}, {}, leave
    step(f"Recording {p.o.profile}")
    try:
        found = p.record("recording", profiler)
    except failed as e:
        p.give_up(f"{e}\nThe project is not switched, {{back}}.")
    _, changed, errors = p.undo()
    if changed or errors:
        p.give_up("The files changed while the program was recorded, {back}.")
    say(f"    {len(places)} sets and maps of numbers, {len(found)} of them used enough to compare types")
    better = {}
    for name, s in found.items():
        hashed = s.get("if_order_is_never_needed")
        if s["pick"].startswith("vibes::dist") or hashed:
            better[name] = s
            pick = f"{s['pick']} with {s['distribution']}" if s["distribution"] else s["pick"]
            say(f"    {places.get(name, '?')}: {name}: {hashed['pick'] if hashed else pick}, {(hashed or s)['speed_over_std']:.2f} times the speed of std in the replay")
    return better, places, leave


def result(name, text):
    """What the tool says about the container that has this name in the recording."""
    plain = name.split("#")[0]
    for m in re.finditer(r"^\S+: (.+?): std::\S+ (stays|becomes \S+)\n((?:    .*\n)*)", text, re.M):
        if re.sub(r"[^\w:]", "_", m[1]) == plain:
            yield m[2], "; ".join(l.strip() for l in m[3].splitlines())


def switch(p):
    o = p.o
    if p.still_switched():
        raise failed("This project is already switched. Undo that first, with --undo.")
    if not p.other and not (p.source / "CMakeLists.txt").exists():
        raise failed("No CMakeLists.txt here. For another build system, give the commands with --build, --clean and --test.")
    if o.profile and o.stable_only:
        raise failed("--profile picks types whose elements move, so it does not go with --stable-only.")
    if o.profile and p.other and not o.clean:
        raise failed("--profile builds the project three times with different options, so it needs --clean too.")
    if changes := p.tracked_changes():
        raise failed("These files have changes that are not committed, so commit or stash them first:\n" + "\n".join("    " + c for c in changes[:10]))
    p.own_folder()
    tool = p.tool()
    p.write_wrapper()
    shown.plan(7 if o.profile else 4)

    step("Building the original, as C++20")
    ok, log = p.build("original")
    if not ok:
        raise failed(f"The project does not build as C++20, even before the switch:\n{log_end(log)}\nThe whole log is {log}.")
    if timed := o.run or o.profile:
        p.command(timed, "original") # It may not exist.
    if not p.other and not p.used.exists():
        raise failed("The project does not use the compiler launcher that CMake was given. Does it set CMAKE_CXX_COMPILER_LAUNCHER itself, for example for ccache? Turn that off with an option after --, and remove " + str(p.work) + ".")
    if p.has_tests("original"):
        shown.part("Testing the original")
    tests = p.test("original")
    was, names = p.ended, p.names
    # Not if another test has the same name, because CTest can only leave out both.
    hung = [t for t, end in was.items() if end == "Timeout" and names[t] == t]
    if tests:
        if failing := p.tell_tests(tests):
            p.failed_before(tests, failing)
        old = p.printed("original")
    if timed:
        shown.part(f"Timing {timed}")
    before = p.measure("original") if timed else None
    if p.snapshot and p.other:
        p.keep_original()

    commands, count = p.commands()
    step(f"Checking every container in {count} source file{'' if count == 1 else 's'} and switching. This can take two to four times as long as the build")
    leave, more, places, used = [], [], {}, []
    if o.profile:
        better, places, leave = choose(p, tool, commands)
        if not better:
            p.clean_up()
            say("\nNothing changes, because no type that is made for the recorded keys is faster than a tree. Without --profile, this switches to the library's ordinary types.")
            return True
        p.write_wrapper("-include", str(p.work / "choices.hpp"))
        more = [f"--measured={p.work / 'choices.json'}"]
        step("Switching to the types that were fastest")
    files, text, _ = change(p, tool, commands, "switched", leave, more)
    if not files:
        shown.nothing(p)
        if o.profile:
            p.clean_up()
        return True
    if o.profile:
        now = named(p, files)
        used = [n for n in better if n in now or any("unordered" in type for type, _ in result(n, text))]
        for n in better:
            if n not in used:
                say(f"    {places.get(n, '?')}: {n} does not get its type: {next((why for _, why in result(n, text) if why), 'the tool gives no reason')}")
        if not used:
            p.give_up("None of the types that were faster can be used, {back}.")

    step("Testing the switched version")
    after = p.test("switched", without=hung) # They would only take as long again.
    ended = p.ended

    def is_worse(t, passes, ends):
        """A test that is skipped, for example without a network, does not fail. It may say so again, but not fail now."""
        return not passes.get(t) and (tests[t] or was.get(t) == "Skipped" and ends.get(t) != "Skipped")

    worse, shaky = [t for t in tests if is_worse(t, after, ended)], []
    if worse and not o.test:
        again = p.test("switched", list(dict.fromkeys(names[t] for t in worse))) # Some tests fail now and then.
        still = [t for t in worse if is_worse(t, again, p.ended)]
        shaky, worse = [t for t in worse if t not in still], still
    if worse:
        which = ":\n" + "\n".join("    " + t + (" (skipped before)" if was.get(t) == "Skipped" else "") for t in worse[:10]) + f"\nSee {p.work / 'switched-test.log'}."
        if o.keep:
            raise failed("These tests passed before and fail now" + which)
        p.give_up("Tests that passed before fail now, {back}" + which)
    if tests:
        p.ended = ended # Of all tests, not only those that ran again.
        failing = p.tell_tests(after)
        if hung:
            say(f"    Skipped, because {'it' if len(hung) == 1 else 'they'} hit the time limit before the switch: {', '.join(hung[:10])}" + (f" and {len(hung) - 10} more" if len(hung) > 10 else ""))
        if not any(tests.values()) and not o.test:
            shown.warn("No test passed before the switch either, so nothing has checked the switched version. Test it before you rely on it.")
        old_ones = [t for t in failing if t not in shaky]
        if not o.test:
            if old_ones and any(tests.values()):
                say(f"    {'One' if len(old_ones) == 1 else len(old_ones)} of them failed before the switch too")
            if other := [t for t in old_ones if ended[t] != was.get(t)]:
                shown.warn("These failed before too, but now they end in another way, which can be because of the switch:\n" + "\n".join(f"    {t} ({how_ended(ended[t]) or ended[t].lower()})" for t in other[:10]))
            if shaky:
                shown.warn(f"Failed after the switch and passed at the second try, so run {'it' if len(shaky) == 1 else 'them'} a few more times: {', '.join(shaky[:10])}")
        if o.test and not any(tests.values()):
            shown.warn("This test command also failed before the switch. It prints " + ("the same as before." if p.printed("switched") == old else f"something else now, so compare original-test.log and switched-test.log in {p.work}."))
    else:
        say("    The project has no tests that this can run. Test it before you rely on it.")
    if before:
        shown.part(f"Timing {timed}")
        try:
            now = p.measure("switched")
        except failed as e:
            if not o.profile or o.keep:
                raise
            p.give_up(f"{e}\nIt worked before the switch, {{back}}.")
        say(f"    {timed}: {before[0]:.2f} s before, {now[0]:.2f} s now ({before[0] / now[0]:.2f}x)" + ("" if before[1] == now[1] else ". What it prints has CHANGED"))
        if o.profile and now[0] >= before[0] and not o.keep:
            p.give_up("The profile does not pay off, because the program is not faster with it, {back}.")
        if not o.run:
            say("    That is the input it was recorded with. For a fair number, time it on another one with --run.")

    shown.switched(p, files, places, used)
    return True


def options():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("project", type=Path)
    a.add_argument("--undo", action="store_true", help="put the original files back")
    a.add_argument("--stable-only", action="store_true", help="only use types whose elements stay in place, as in std")
    a.add_argument("--leave", action="append", default=[], metavar="PATH", help="don't change this file or folder, such as a copy of another project")
    a.add_argument("--accept", action="append", default=[], metavar="NAME", help="let this container move its elements although that is not proven to be safe, after you checked it")
    a.add_argument("--target", action="append", default=[], help="build only this CMake target")
    a.add_argument("--native", action="store_true", help="compile both versions with -march=native. The library is fastest with AVX-512")
    a.add_argument("--run", metavar="COMMAND", help="also time this command before and after, and compare what it prints. {build} is the build folder")
    a.add_argument("--profile", metavar="COMMAND", help="pogo++: record this command, which runs the program on typical input, and choose the types that are fastest for it")
    a.add_argument("--hash-tables", action="store_true", help="with --profile, also use a hash table for a sorted container whose order the program never uses")
    a.add_argument("--build", metavar="COMMAND", help="how to build a project that does not use CMake")
    a.add_argument("--clean", metavar="COMMAND", help="how to clean it, so that everything is built again")
    a.add_argument("--test", metavar="COMMAND", help="how to test the project, if not with CTest")
    a.add_argument("--keep", action="store_true", help="keep the switched files if a test fails")
    a.add_argument("--work", type=Path, metavar="DIR", help="folder for builds and logs (default: PROJECT-vibes)")
    a.add_argument("--tool", type=Path, help="a compiled element-pointers")
    a.add_argument("--profiler", type=Path, help="a compiled tools/profile")
    a.add_argument("--jobs", "-j", type=int, default=CORES)
    return a


def main():
    args = sys.argv[1:]
    cmake = []
    if "--" in args:
        cmake = args[args.index("--") + 1 :]
        args = args[: args.index("--")]
    o = options().parse_args(args)
    o.cmake = cmake
    try:
        go(project(o))
    except failed as e:
        sys.exit(f"\n{e}")


def undo(p):
    state = p.state()
    if not state or state["files"] == {}:
        say("Nothing to undo.")
        return
    n, changed, errors = p.undo()
    say(f"{n} file{' is' if n == 1 else 's are'} as {'it was' if n == 1 else 'they were'}." if n or changed or errors else "Every file is already as it was.")
    p.clean_up()
    left = ""
    if changed:
        left += "These have changed since the switch, so they stay:\n" + "\n".join("    " + c for c in changed) + "\n"
    if errors:
        left += "These could not be put back. Run this again when they can be written:\n" + "\n".join("    " + e for e in errors) + "\n"
    if left:
        sys.exit(left + f"The originals are in {p.work / 'before'}.")


def go(p, act=None):
    """Does what the options say, and puts the files back if that fails or is stopped.
    act is done in place of switch()."""
    if not p.source.is_dir():
        sys.exit(f"{p.o.project} is not a folder.")
    if p.o.undo:
        return undo(p)
    for s in ways_to_stop():
        signal.signal(s, stop)
    try:
        return (act or switch)(p)
    except failed:
        raise
    except BaseException as e: # Ctrl-C, or something that nobody expected.
        stopping.last = time.monotonic()
        if not isinstance(e, KeyboardInterrupt):
            traceback.print_exc()
        if p.started:
            p.give_up("Stopped, {back}.")
        raise failed("Stopped. Nothing was changed.")


if __name__ == "__main__":
    main()
