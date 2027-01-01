#!/usr/bin/env python3
"""Stands in for a C++ compiler. drop_in.py puts scripts that start this file in a folder at
the front of PATH, with a settings.json next to them.

Compiling: puts our headers in front of the standard library's, raises the language
version to C++20 and runs the real compiler. Linking: first checks that everything in
the program agrees on what std::map is, then adds the kernels for the algorithms."""
import hashlib, json, os, re, shlex, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent

SOURCES = {".cc", ".cp", ".cpp", ".cxx", ".c++", ".C", ".CPP", ".cppm", ".ixx", ".c", ".ii",
           ".h", ".hh", ".H", ".hp", ".hpp", ".hxx", ".h++", ".tcc"}  # What g++ and clang++ compile as C++.
LIBRARIES = re.compile(r"\.(o|obj|a|so|so\.[\d.]+)$")
TAKE_A_VALUE = {"-o", "-I", "-L", "-x", "-include", "-imacros", "-isystem", "-iquote", "-idirafter", "-iprefix",
                "-iwithprefix", "-iwithprefixbefore", "-isysroot", "-imultilib", "-MF", "-MT", "-MQ", "-D", "-U", "-T", "-u", "-z", "-e",
                "-A", "-B", "-l", "-Xlinker", "-Xassembler", "-Xpreprocessor", "-Xclang", "-Xarch_host",
                "-arch", "-target", "-gcc-toolchain", "--param", "--sysroot", "-aux-info", "-dumpbase", "-dumpbase-ext",
                "-dumpdir", "-wrapper", "-specs", "-mllvm", "-include-pch", "-framework", "-rpath", "-install_name"}
OLD_STANDARD = re.compile(r"-{1,2}std=(c|gnu)\+\+(98|03|0x|11|1y|14|1z|17)$")
CPP20 = re.compile(r"-{1,2}std=(c|gnu)\+\+")

# Linker names that only appear in code built with the containers of libstdc++.
STANDARD = {"map": r"_Rb_tree|St3map|St8multimap", "set": r"_Rb_tree|St3set|St8multiset",
            "unordered": r"_Prime_rehash_policy|_HashtableI|St13unordered_(map|set)"}
NAMES = {"map": r"(?:multi)?map", "set": r"(?:multi)?set", "unordered": r"unordered_(?:map|set)"}
MARK = "__vibes_drop_in_"


def fail(text):
    sys.exit("stl-vibes: " + text)


def expand(arguments):
    """The arguments with the contents of @files in their place."""
    out = []
    for a in arguments:
        if a.startswith("@") and os.path.isfile(a[1:]):
            out += expand(shlex.split(Path(a[1:]).read_text(errors="replace")))
        else:
            out.append(a)
    return out


class Command:
    """What a compiler command line asks for."""

    def __init__(self, arguments):
        self.inputs, self.output, self.folders, self.libraries = [], None, [], []
        self.language, self.standard = None, None
        self.has_sources = False
        flags = self.flags = set()
        i = 0
        while i < len(arguments):
            a = arguments[i]
            value = None
            if a in TAKE_A_VALUE and i + 1 < len(arguments):
                i += 1
                value = arguments[i]
            elif a[:2] in ("-L", "-l", "-x", "-o") and len(a) > 2:
                a, value = a[:2], a[2:]
            i += 1
            if a == "-o": self.output = value
            elif a == "-L": self.folders.append(value)
            elif a == "-l": self.libraries.append(value)
            elif a == "-x": self.language = None if value == "none" else value
            elif value is not None: pass
            elif a.startswith("-") and a != "-":
                flags.add(a)
                if CPP20.match(a): self.standard = a
                if a.startswith("-Wl,"):  # Libraries can hide in here.
                    for part in a.split(",")[1:]:
                        if part[:2] == "-l" and len(part) > 2: self.libraries.append(part[2:])
                        elif part[:2] == "-L" and len(part) > 2: self.folders.append(part[2:])
                        elif LIBRARIES.search(part) and os.path.isfile(part): self.inputs.append(part)
            else:
                self.inputs.append(a)
                if self.language: self.has_sources |= self.language.startswith("c++")
                else: self.has_sources |= Path(a).suffix in SOURCES
        self.links = bool(self.inputs) and not flags & {"-c", "-S", "-E", "-M", "-MM", "-fsyntax-only", "-r"} \
            and not (self.language or "").endswith("header") \
            and not all(Path(a).suffix in SOURCES and Path(a).suffix.lower().startswith(".h") for a in self.inputs)
        self.other_library = bool(flags & {"-nostdinc++", "-nostdinc", "-stdlib=libc++", "-ffreestanding"})


def extra_flags(command, settings, keep=None):
    keep = settings["keep"] if keep is None else keep
    flags = []
    if command.standard is None: flags.append("-std=gnu++20")
    elif old := OLD_STANDARD.match(command.standard): flags.append(f"-std={old[1]}++20")
    if settings["native"]: flags.append("-march=native")
    if any(f.startswith("-flto") for f in command.flags): flags.append("-ffat-lto-objects")  # For the link check.
    if set(keep) != set(NAMES):
        flags += ["-isystem", str(HERE / "include")]
        flags += [f"-DVIBES_KEEP_{name.upper()}" for name in keep]
        if settings.get("priority_queue") and "priority_queue" not in keep: flags.append("-DVIBES_USE_PRIORITY_QUEUE")
    if settings["kernels"]: flags += ["-isystem", str(ROOT / "shim" / "include")]
    return flags + ["-isystem", str(ROOT / "include")]


# ------------------------------------------------- headers from outside the project

def is_inside(path, folders):
    return any(path == f or path.startswith(f.rstrip("/") + "/") for f in folders)


def compiler_folders(real, settings_folder):
    """The standard library's own header folders, asked once for each compiler."""
    cache = settings_folder / ("folders-" + hashlib.sha256(real.encode()).hexdigest()[:16])
    if not cache.exists():
        text = subprocess.run([real, "-E", "-v", "-x", "c++", "/dev/null"], capture_output=True, text=True).stderr
        found = [os.path.realpath(line.strip()) for line in text.splitlines() if re.match(r" /\S*(/c\+\+/|/lib/gcc|/clang/)", line)]
        write(cache, json.dumps(found))
    return json.loads(cache.read_text())


def write(path, text):
    """Whole or not at all, as many compilers run at the same time."""
    with tempfile.NamedTemporaryFile("w", dir=path.parent, delete=False) as f:
        f.write(text)
    os.replace(f.name, path)


def note_headers(listing, command, settings, folder, real):
    """Remember which headers from outside the project mention a container that we replace."""
    # Names may be relative, as with -I ../include, and may have a "target:" in front.
    seen = {w for w in re.split(r"(?<!\\)[\s]+", listing) if os.path.isfile(w)} if listing else set()
    own = settings["project"] + [os.getcwd(), str(ROOT)] + compiler_folders(real, folder)
    names = "|".join(NAMES[n] for n in NAMES if n not in settings["keep"])
    # With std:: in front, or without after "using namespace std".
    pattern = re.compile(rf"\bstd\s*::\s*({names})\b|(?<![\w:.>])({names})\s*<")
    found = []
    for name in {os.path.realpath(h) for h in seen}:
        if is_inside(name, own): continue
        try: text = Path(name).read_text(errors="replace")
        except OSError: continue
        text = re.sub(r"//[^\n]*|/\*.*?\*/", " ", text, flags=re.S)
        if pattern.search(text): found.append(name)
    if command.output: outputs = [command.output]
    elif "-c" in command.flags: outputs = [Path(i).stem + ".o" for i in command.inputs]
    else: outputs = ["a.out"]
    for out in map(os.path.abspath, outputs):
        write(folder / "headers" / hashlib.sha256(out.encode()).hexdigest()[:24], json.dumps({"object": out, "headers": sorted(found)}))


# ------------------------------------------------------------------ the link check

def symbols(path):
    """The symbols of each object in a file: {object: text}."""
    flags = ["-D"] if ".so" in Path(path).name else ["-A"]
    text = subprocess.run(["nm", *flags, path], capture_output=True, text=True, errors="replace").stdout
    if flags == ["-D"]: return {path: text}
    objects = {}
    for line in text.splitlines():
        where, _, rest = line.rpartition(":")
        objects.setdefault(where, []).append(rest)
    return {where: "\n".join(lines) for where, lines in objects.items()}


def find_libraries(command, real):
    """The files behind -l options. libstdc++ itself is fine."""
    for name in command.libraries:
        if name in ("stdc++", "m", "c", "pthread", "dl", "rt", "gcc", "gcc_s", "atomic"): continue
        kinds = [".a"] if "-static" in command.flags else [".so", ".a"]
        names = [name[1:]] if name.startswith(":") else [f"lib{name}{k}" for k in kinds]
        found = next((os.path.join(f, n) for f in command.folders for n in names if os.path.isfile(os.path.join(f, n))), None)
        for n in names:
            if found: break
            path = subprocess.run([real, f"-print-file-name={n}"], capture_output=True, text=True).stdout.strip()
            if os.path.isabs(path) and os.path.isfile(path): found = path
        if found: yield found


def check_link(command, settings, folder, real):
    replaced = [n for n in NAMES if n not in settings["keep"]]
    if not replaced: return
    standard = re.compile("|".join(STANDARD[n] for n in replaced))
    marks, foreign, ours = {}, [], []
    files = [a for a in command.inputs if LIBRARIES.search(a) and os.path.isfile(a)] + list(find_libraries(command, real))
    for path in files:
        name = re.sub(r"^lib|\.(o|a|so[\d.]*)$", "", Path(path).name)
        if name in settings["trust"]: continue
        for where, text in symbols(path).items():
            found = {m for m in ("plain", "avx2", "avx512", "debug") if MARK + m in text}
            for m in found: marks.setdefault(m, where or path)
            if found and ".so" not in Path(path).name: ours.append((path, where))
            if not found and standard.search(text):
                foreign.append((path, where))
                break
    if set(marks) == {"debug"}: return  # Nothing was replaced.
    if "debug" in marks and len(marks) > 1:
        fail("some files of this program are compiled with _GLIBCXX_DEBUG, which has containers of its own, and some are not:\n"
             + "".join(f"    {m}: {w}\n" for m, w in marks.items()))
    if len(marks) > 1:
        fail("files use different instruction sets (plain, AVX2, AVX-512) and our containers may differ between them:\n"
             + "".join(f"    {m}: {w}\n" for m, w in marks.items())
             + "Keep std's containers with --keep=map,set,unordered,priority_queue.")
    if not foreign: return
    inside = [w or p for p, w in foreign if is_inside(os.path.realpath(p), settings["project"] + [os.getcwd()])]
    if inside:
        fail("this was built without our containers, so it could disagree with the rest about the container types:\n"
             + "".join(f"    {w}\n" for w in inside[:10])
             + "Rebuild it through the same command. If it never exchanges containers with the rest, add --trust=NAME.")
    headers, known = set(), set()
    for note in (folder / "headers").iterdir():
        try: note = json.loads(note.read_text())
        except (OSError, ValueError): continue
        if os.path.exists(note["object"]):
            headers.update(note["headers"])
            known.add(note["object"])
    # An object that was renamed, or that came out of ccache, has no note.
    names = {Path(k).name for k in known}
    unknown = [p + (f" ({m})" if m else "") for p, m in ((p, re.sub(r"^.*:", "", w.removeprefix(p))) for p, w in ours)
               if (Path(m).name not in names if m else os.path.abspath(p) not in known)]
    if unknown and not headers:
        fail("this program links with a library that uses std's containers, and these files don't say which headers they were built with:\n"
             + "".join(f"    {u}\n" for u in unknown[:10]) + "  The libraries:\n" + "".join(f"    {p}\n" for p in sorted({p for p, _ in foreign})[:10])
             + "They may come from ccache, or have been renamed. Build again with CCACHE_DISABLE=1, or add --trust=NAME, as in --trust=foo for "
               "libfoo.so, if your program doesn't exchange containers with it.")
    if headers:
        shown = sorted(headers)
        fail("this program may exchange std containers with a library that was built without ours. That could corrupt memory, "
             "so it isn't linked.\n  Libraries that use std's containers:\n"
             + "".join(f"    {p}\n" for p in sorted({p for p, _ in foreign})[:10])
             + "  Headers from outside the project that name them:\n" + "".join(f"    {h}\n" for h in shown[:10])
             + (f"    and {len(shown) - 10} more\n" if len(shown) > 10 else "")
             + "Build the library from source through the same command, or keep std's containers with --keep=map,set. "
               "If the headers don't belong to that library, add --trust=NAME, as in --trust=foo for libfoo.so.")


# ------------------------------------------------------------------- after an error

def explain(real, arguments, command, settings):
    """Say whose fault an error is. Configure checks are meant to fail, so not for those."""
    if re.search(r"CMakeTmp|CMakeScratch|conftest", os.getcwd() + " " + " ".join(arguments)): return
    plain = [a for i, a in enumerate(arguments) if a != "-o" and (i == 0 or arguments[i - 1] != "-o") and not a.startswith("-M")
             and (i == 0 or arguments[i - 1] not in ("-MF", "-MT", "-MQ"))] + ["-fsyntax-only"]

    def works(flags):
        return subprocess.run([real, *plain, *flags], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0

    if not works([]): return  # It never compiled.
    if works(extra_flags(command, settings)): return  # The link failed.
    everything = list(NAMES)
    if not works([f for f in extra_flags(command, settings, everything) if f.startswith("-std=")]):
        print("stl-vibes: this file compiles as it is, but not as C++20, which our containers need.", file=sys.stderr)
        return
    for keep in [[n] for n in NAMES if n not in settings["keep"]] + [everything]:
        keep = sorted({*keep, *settings["keep"]})
        if works(extra_flags(command, settings, keep)):
            named = [n for n in keep if n != "unordered" or n not in settings["keep"]]
            print(f"stl-vibes: this file uses a container in a way that ours doesn't support. It compiles with --keep={','.join(named)}. "
                  "The whole program has to be rebuilt that way.", file=sys.stderr)
            return


def run(line, environment=None):
    """The exit code. Errors pass through, with a word on names that only our containers have."""
    p = subprocess.Popen(line, env=environment, stderr=subprocess.PIPE)
    missing = False
    for text in p.stderr:
        missing |= b"undefined reference" in text and (b"[abi:vibes]" in text or b"vibes::" in text)
        sys.stderr.buffer.write(text)
        sys.stderr.buffer.flush()
    if missing:
        print("stl-vibes: a library that this program links with was built without our containers. Build it from source through "
              "the same command, or keep std's containers with --keep=map,set.", file=sys.stderr)
    code = p.wait()
    return code if code >= 0 else 1


def main():
    folder = Path(sys.argv[0]).absolute().parent.parent
    settings = json.loads((folder / "settings.json").read_text())
    # Old build folders and default builds leave priority_queue alone.
    if settings.get("priority_queue"):
        STANDARD["priority_queue"] = r"St14priority_queue"
        NAMES["priority_queue"] = "priority_queue"
    real = settings["compilers"][Path(sys.argv[0]).name]
    arguments = sys.argv[1:]
    command = Command(expand(arguments))
    if not command.inputs or command.other_library: os.execv(real, [real, *arguments])

    flags = extra_flags(command, settings) if command.has_sources else []
    if command.links and settings["kernels"]: flags += ["-x", "none", settings["kernels"]]
    if not command.has_sources:
        if not command.links: os.execv(real, [real, *arguments, *flags])
        check_link(command, settings, folder, real)
        sys.exit(run([real, *arguments, *flags]))
    (folder / "used").touch()

    environment = dict(os.environ)
    with tempfile.TemporaryDirectory() as scratch:
        listing = Path(scratch) / "headers"
        if "clang" in Path(os.path.realpath(real)).name:
            environment.update(CC_PRINT_HEADERS="1", CC_PRINT_HEADERS_FILE=str(listing))
        else:
            environment["SUNPRO_DEPENDENCIES"] = str(listing)
        code = run([real, *arguments, *flags], environment)
        if code == 0: note_headers(listing.read_text(errors="replace") if listing.exists() else "", command, settings, folder, real)
    if code: explain(real, arguments, command, settings)
    elif command.links:  # Compiled and linked at once, so the headers were not known before.
        try: check_link(command, settings, folder, real)
        except SystemExit:
            Path(command.output or "a.out").unlink(missing_ok=True)
            raise
    sys.exit(code)


if __name__ == "__main__":
    main()
