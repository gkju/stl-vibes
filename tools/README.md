# The command `stl-vibes`

It moves a C++ project from the containers and sorts of `std` to ours, and can go back. You don't edit code, and no language model is involved.

```sh
# Ubuntu 26.04. On 24.04, 18 instead of 21
sudo apt install git pipx cmake ninja-build g++ clang-21 libclang-21-dev llvm-21-dev
pipx install git+https://github.com/gkju/stl-vibes
pipx ensurepath   # once, and then open a new terminal

cd path/to/project
stl-vibes check
stl-vibes switch
```

Without `pipx`, clone this repository and run `stl-vibes/tools/stl-vibes`, which needs nothing but Python. `uv` can't install it from GitHub yet, because this repository uses SHA-256 for its commits.

| Command | What it does |
| --- | --- |
| `switch` | Build, test, switch to our types, then build and test again. If something fails, the original files come back |
| `pogo -- PROGRAM ARGUMENTS` | The same, with types picked from a recording of this program, see [pogo++](#pogo-types-made-for-your-data) |
| `undo` | Put the original files back |
| `time -- PROGRAM ARGUMENTS` | Time the program with the original and with our types, in turns |
| `check` | Show what `switch` would do, and write it to a patch. `-p build` uses a `compile_commands.json` that you have, and builds nothing |
| `why NAME` | Show the code that keeps a container from the `fast` type. Without a name, list all of them |
| `wrap COMMAND` | Use our types in one build only, without a change to the code, see [drop-in](drop-in/README.md) |
| `doctor` | Look for what is missing on this computer |

This is `why` on bedtools:

```
$ stl-vibes why chromToId

chromToId  map<string, int>  src/bedpeToBam/bedpeToBam.cpp:168
gets vibes::map, not vibes::fastmap

  src/bedpeToBam/bedpeToBam.cpp
    256 | if(chromToId[bedpe.chrom1] == chromToId[bedpe.chrom2]){
        |    ^~~~~~~~~~~~~~~~~~~~~~~    ^~~~~~~~~~~~~~~~~~~~~~~
        |    |                          may insert, which can move the elements
        |    a reference to an element

If the key is always there, at() or find() in place of [] makes it safe, because
they never insert.
```

It finds out how to build a project with CMake, a Makefile or Ninja. For others, give the commands with `--build`, `--clean` and `--test`. `stl-vibes switch --help` lists all options. A Makefile needs a target `clean`, or `--clean` with a command that deletes what it builds.

A project that builds in its own folder is built there by `switch`, with `make clean` before each build. It also checks and switches what `make check` compiles, which `check` does not see. `check` builds in a copy, which it deletes again, and leaves the project alone. The copy is next to the project, because a build may use `../common`, and has no `.git`. `switch` also keeps a copy of the built original in `project-vibes`, so that `time` has something to compare with.

`stl-vibes switch`, `pogo` and `undo` run `switch.py`, which the rest of this page describes. It also works by itself.

# Switch a project with `switch.py`

`switch.py` moves a C++ project from the containers and sorts of `std` to ours. You don't edit code, and no language model is involved. It is a fixed set of rules, so the same project always gives the same result.

```sh
git clone https://github.com/gkju/stl-vibes
sudo apt install cmake ninja-build g++ clang-18 libclang-18-dev llvm-18-dev   # Ubuntu 24.04. On 26.04, 21 instead of 18
python3 stl-vibes/tools/switch.py path/to/project
```

CMake options go after `--`, as in `switch.py path/to/project -- -DBUILD_TESTING=ON`. This is what it does with [Ninja](https://github.com/ninja-build/ninja):

```
1/4 Building the original, as C++20
    1 of 1 tests pass
2/4 Checking every container in 55 source files and switching. This can take two to four times as long as the build
    3 vibes::fast_unordered_map, 13 vibes::fastmap, 22 vibes::fastset, 1 vibes::unordered_map, 3 left in std, 7 algorithm calls replaced, in 23 files.
3/4 Building the switched version
4/4 Testing the switched version
    1 of 1 tests pass
```

1. **It builds the project as it is and runs its tests.** It raises the language version to C++20 on the way, without touching the project's build files. If the project does not build as C++20, it stops here.
2. **It checks every container and changes the source files in place.** A container only gets a `fast` type, whose elements may move, if the checker can follow every pointer to its elements and none outlives a change. All others get types that keep elements in place, as `std` does, or stay in `std`. [What the checker guarantees](pointers/README.md#what-it-guarantees)
3. **It builds again.** If a changed file does not compile, that file goes back to `std` and it tries again.
4. **It runs the same tests.** If one fails that passed or was skipped before, all original files come back, and it says which test it was. The same happens if you stop it with Ctrl-C. It warns about tests that fail without our library too, because they say nothing about the switch. If one of them now ends in another way, for example with a crash, it says so. CTest stops a test after 25 minutes, unless the project sets another limit. A test that hits its limit before the switch doesn't run again after it. While tests take long, it says which ones are running and when they are stopped.

If Clang can't compile a file that your compiler accepts, that file stays as it is, and containers that it may use don't get a `fast` type. Files that you can't write to also stay as they are.

It refuses to start if git has uncommitted changes in the project. Builds, logs and the original files are kept in `project-vibes`, next to the project. To go back later:

```sh
python3 stl-vibes/tools/switch.py path/to/project --undo
```

## After the switch

The code now includes our headers, so your own build needs C++20 and `-I<stl-vibes>/include`. The end of the output shows a CMake line that adds both without a change to `CMakeLists.txt`.

Tests only cover what they run. For more certainty, build once with `-fsanitize=address -DVIBES_CHECK_POINTERS` and run the program. Every pointer that was kept for too long then fails at once.

Switching does not make every program faster. Time yours, with the same compiler options for both versions:

```sh
python3 stl-vibes/tools/switch.py path/to/project --native --run '{build}/myprogram big-input.txt'
```

`--run` times a command before and after, and compares what it prints. `--native` compiles both versions for this computer's processor. The library is fastest with AVX-512.

## pogo++: types made for your data

Sets and maps of numbers can be much faster if their layout fits the keys that your program really uses. Give a command that runs the program on typical input, and `switch.py` finds out by itself:

```sh
python3 stl-vibes/tools/switch.py path/to/project --profile '{build}/myprogram typical-input.txt'
```

```
3/7 Building the recording version
4/7 Recording {build}/small
    2 sets and maps of numbers, 1 of them used enough to compare types
    main.cpp:4: table::hot: vibes::distmap with vibes::dist::uniform<>, N times the speed of std in the replay
5/7 Switching to the types that were fastest
    1 vibes::fastset, 1 vibes::tuned_map, 0 left in std, 0 algorithm calls replaced, in 1 file.
6/7 Building the switched version
7/7 Testing the switched version
```

1. **It builds a version that records** what the command does with each set and map of numbers, runs the command, and puts the original files back.
2. **It replays the recording** on `std`, our trees and the types that are made for a [distribution of keys](../wiki/profiled-sets.md), and picks the fastest. A special type has to be at least 10% faster than our trees.
3. **It switches the project** as above, but with those types. The rules for pointers to elements stay the same.
4. **It runs the tests, and times the command before and after.** The time also covers all other containers and sorts that were switched.

The project stays as it was if no special type is faster, if none can be used, or if the program is not faster in the end. Without `--profile` you still get our ordinary types.

- **Compile with the choices.** They are in `project-vibes/choices.hpp`. The CMake line at the end of the output includes that file. In your own build, add `-include choices.hpp` for every C++ file. Without it the program still works, but those containers are plain trees.
- **Time it on other input.** Add `--run` with input that was not recorded. The end result then depends on that command.
- **Record one run of one program.** If the command starts the program several times, only the last one counts. The recording stops after 1024 MB, or `VIBES_TRACE_LIMIT`.
- **A sorted container never becomes a hash table** unless you add `--hash-tables`. Even then, the code must never use the order.
- **The first time takes a few minutes longer**, because it builds the tool that does the replay.

If you use the compiler's own PGO, use it for both versions when you compare them.

## Options

| Option | Effect |
| --- | --- |
| `--undo` | Put the original files back. Files that changed since the switch stay as they are, and it says which |
| `--stable-only` | Only use types whose elements stay in place |
| `--accept=NAME` | Give this container a `fast` type although the checker could not prove that it's safe. It has no effect if the checker is sure that it isn't |
| `--leave=PATH` | Don't change this file or folder. Git submodules and copies of common test frameworks are always left alone |
| `--target=NAME` | Build only this CMake target |
| `--run=COMMAND` | Time this command before and after. `{build}` is the build folder |
| `--profile=COMMAND` | Record this command and use the types that are fastest for it, see above |
| `--hash-tables` | With `--profile`, also use a hash table for a sorted container whose order is never used |
| `--native` | Compile both versions with `-march=native` |
| `--build`, `--clean`, `--test` | Commands for a project without CMake, see below |
| `--keep` | Keep the switched files even if a test fails |
| `--work=DIR` | Use this folder instead of `project-vibes`. It has to be empty, or from an earlier run on the same project |
| `--tool=FILE` | Use this `element-pointers` instead of building it |
| `--profiler=FILE` | Use this `tools/profile` instead of building it |

## Without CMake

Say how to build, clean and test the project, and it watches which files the compiler gets:

```sh
python3 stl-vibes/tools/switch.py path/to/project --build "make -j8" --clean "make clean" --test "make check"
python3 stl-vibes/tools/switch.py path/to/project --build "ninja" --clean "ninja -t clean"
```

This works if the build calls the compiler by a name such as `g++` or `c++`, not by its full path. The commands can't ask you anything in the terminal, such as a password for `sudo`.

Such a build puts its compiled files into the project itself. So every undo also runs the `--clean` command, and you build again afterwards. Without that command, delete the compiled files yourself after an undo, because old ones may not fit the original source.

## With Docker

The `Dockerfile` in this folder has the tool and its compilers, for systems with an older Clang. Your project has to build in the container too, so add the packages it needs.

```sh
docker build -t vibes-switch -f stl-vibes/tools/Dockerfile stl-vibes
docker run --rm -u "$(id -u)" -v "$PWD:$PWD" -w "$PWD" vibes-switch path/to/project
```

It prints paths from inside the container. To build the switched project outside of it, use C++20 and `-I<stl-vibes>/include`. To go back, run the same command with `--undo` at the end.
