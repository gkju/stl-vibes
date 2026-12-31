#!/usr/bin/env python3
"""Run a build so that std::map, std::set, std::sort and others are ours, without
changing the project:

    drop_in.py cmake -S project -B build
    cmake --build build

    drop_in.py ninja -C out

See README.md next to this file for what it replaces and when it refuses."""
import argparse, hashlib, json, os, re, shlex, shutil, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
COMPILER = re.compile(r"((x86_64|aarch64)-linux-gnu-)?(c\+\+|g\+\+|clang\+\+)(-\d+)?$")
CONTAINERS = ("map", "set", "unordered")


def names(text):
    return [n for n in text.split(",") if n]


def read_options():
    p = argparse.ArgumentParser(description="Run a build with the containers and algorithms of std replaced by ours.",
                                epilog="Example: drop_in.py cmake -S project -B build && cmake --build build")
    p.add_argument("--unordered", action="store_true",
                   help="also replace unordered_map and unordered_set. Programs that walk through one see another order")
    p.add_argument("--keep", type=names, default=[], metavar="map,set", help="leave these containers in std, multimap and multiset with them")
    p.add_argument("--keep-algorithms", action="store_true", help="leave std::sort and the other algorithms alone")
    p.add_argument("--native", action="store_true", help="compile everything with -march=native. Floating point results may change")
    p.add_argument("--trust", type=names, default=[], metavar="NAME", help="link with this library although it uses std's containers")
    p.add_argument("--allocator", choices=["pool", "huge", "local"], help="for measurements: containers get this allocator instead of std's")
    p.add_argument("--original", action="store_true", help="for measurements: std's own containers, with --allocator")
    p.add_argument("command", nargs=argparse.REMAINDER, help="the build, or the command that configures it")
    o = p.parse_args()
    if o.command[:1] == ["--"]: del o.command[0]
    if not o.command: p.error("give the command that configures or runs the build")
    if wrong := set(o.keep) - set(CONTAINERS): p.error(f"--keep knows {', '.join(CONTAINERS)}, not {', '.join(sorted(wrong))}")
    if not o.unordered and "unordered" not in o.keep: o.keep.append("unordered")
    return o


def find_compilers():
    """Every C++ compiler on PATH by its name, without earlier links of ours."""
    found = {}
    for folder in os.environ.get("PATH", "").split(os.pathsep):
        if not folder or (Path(folder).parent / "settings.json").exists(): continue
        try: entries = sorted(os.listdir(folder))
        except OSError: continue
        for name in entries:
            path = os.path.join(folder, name)
            if COMPILER.match(name) and name not in found and os.access(path, os.X_OK): found[name] = path
    return found


def build_kernels(cache, compiler):
    """The algorithms are compiled for AVX-512, and chosen when the program starts. Quick if nothing changed."""
    build = cache / ("kernels-" + hashlib.sha256(f"{ROOT} {compiler}".encode()).hexdigest()[:16])
    log_file = build / "build.log"
    archive = build / "libvibes_shim.a"
    if shutil.which("cmake") is None:
        print("stl-vibes: there is no cmake to build our algorithms with, so only containers are replaced.", file=sys.stderr)
        return None
    environment = {k: v for k, v in os.environ.items() if k not in ("CXX", "CXXFLAGS", "LDFLAGS", "CMAKE_CXX_COMPILER_LAUNCHER", "CMAKE_GENERATOR")}
    log = ""
    for step in (["cmake", "-S", str(ROOT / "shim"), "-B", str(build), f"-DCMAKE_CXX_COMPILER={compiler}",
                  "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF"], ["cmake", "--build", str(build)]):
        r = subprocess.run(step, env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        log += r.stdout
        if r.returncode:
            build.mkdir(parents=True, exist_ok=True)
            log_file.write_text(log)
            print(f"stl-vibes: our algorithms don't build with {compiler}, so only containers are replaced. See {log_file}", file=sys.stderr)
            return None
    return str(archive) if archive.exists() else None  # None on a CPU or library that the algorithms don't support.


def main():
    o = read_options()
    compilers = find_compilers()
    if not compilers: sys.exit("stl-vibes: there is no g++ or clang++ on PATH")
    environment = dict(os.environ)

    # The project's own folders: where this runs, and those that the command names as
    # its source or build folder. Not -I, -L and -D, which may point anywhere.
    project = {os.path.realpath(".")}
    for before, a in zip(o.command, o.command[1:]):
        part = a[2:] if a[:2] in ("-S", "-B", "-C") else a
        if part and os.path.isdir(part) and before not in ("-I", "-L", "-isystem", "-D"): project.add(os.path.realpath(part))
    project = sorted(project - {"/", "/usr", "/usr/local", "/opt"})

    key = json.dumps([str(ROOT), project, sorted(o.keep), o.keep_algorithms, o.native, o.allocator, o.original, sorted(o.trust), compilers], sort_keys=True)
    cache = Path(environment.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "stl-vibes"
    folder = cache / hashlib.sha256(key.encode()).hexdigest()[:16]
    links = folder / "bin"
    links.mkdir(parents=True, exist_ok=True)
    (folder / "headers").mkdir(exist_ok=True)

    # A compiler named in CXX, perhaps by its full path and after ccache.
    if chosen := shlex.split(environment.get("CXX", "")):
        name = Path(chosen[-1]).name
        if COMPILER.match(name):
            if os.path.isabs(chosen[-1]) and not (Path(chosen[-1]).parent.parent / "settings.json").exists(): compilers[name] = chosen[-1]
            environment["CXX"] = shlex.join([*chosen[:-1], str(links / name)])
        else: sys.exit(f"stl-vibes: CXX is {environment['CXX']}, which doesn't end in a g++ or clang++")
        first = name
    else: first = next((n for n in ("c++", "g++", "clang++") if n in compilers), next(iter(compilers)))

    kernels = None if o.keep_algorithms else build_kernels(cache, compilers[first])
    settings = {"compilers": compilers, "keep": sorted(o.keep), "native": o.native, "allocator": o.allocator, "original": o.original, "trust": o.trust, "kernels": kernels, "project": project}
    (folder / "settings.json").write_text(json.dumps(settings, indent=2))
    # A file for each set of options, not a link to one file: ccache tells compilers apart by their
    # time and size, and must not hand out an object that was built with other options.
    start = f"#!/usr/bin/env python3\n# {folder.name}\n__file__ = {str(HERE / 'compiler.py')!r}\nexec(compile(open(__file__).read(), __file__, 'exec'))\n"
    for name in compilers:
        link = links / name
        if link.is_symlink(): link.unlink()
        if not link.exists():
            link.write_text(start)
            link.chmod(0o755)

    environment["PATH"] = str(links) + os.pathsep + environment.get("PATH", "")
    code = subprocess.run(o.command, env=environment).returncode
    if code == 0 and not (folder / "used").exists():
        print("stl-vibes: no C++ file was compiled through this command, so nothing was replaced. "
              "The build may already be complete, or call its compiler by a full path. "
              "For CMake, configure a new build folder through this command.", file=sys.stderr)
    sys.exit(code if code >= 0 else 1)


if __name__ == "__main__":
    main()
