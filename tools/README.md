# Switch a project with one command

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
4. **It runs the same tests.** If one fails that passed before, all original files come back, and it says which test it was.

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

## Options

| Option | Effect |
| --- | --- |
| `--undo` | Put the original files back. Files that changed since the switch stay as they are, and it says which |
| `--stable-only` | Only use types whose elements stay in place |
| `--leave=PATH` | Don't change this file or folder. Git submodules and copies of common test frameworks are always left alone |
| `--target=NAME` | Build only this CMake target |
| `--run=COMMAND` | Time this command before and after. `{build}` is the build folder |
| `--native` | Compile both versions with `-march=native` |
| `--build`, `--clean`, `--test` | Commands for a project without CMake, see below |
| `--keep` | Keep the switched files even if a test fails |
| `--work=DIR` | Use this folder instead of `project-vibes`. It has to be empty, or from an earlier run on the same project |
| `--tool=FILE` | Use this `element-pointers` instead of building it |

## Without CMake

Say how to build, clean and test the project, and it watches which files the compiler gets:

```sh
python3 stl-vibes/tools/switch.py path/to/project --build "make -j8" --clean "make clean" --test "make check"
python3 stl-vibes/tools/switch.py path/to/project --build "ninja" --clean "ninja -t clean"
```

This works if the build calls the compiler by a name such as `g++` or `c++`, not by its full path.

Such a build puts its compiled files into the project itself. So every undo also runs the `--clean` command, and you build again afterwards. Without that command, delete the compiled files yourself after an undo, because old ones may not fit the original source.

## With Docker

The `Dockerfile` in this folder has the tool and its compilers, for systems with an older Clang. Your project has to build in the container too, so add the packages it needs.

```sh
docker build -t vibes-switch -f stl-vibes/tools/Dockerfile stl-vibes
docker run --rm -u "$(id -u)" -v "$PWD:$PWD" -w "$PWD" vibes-switch path/to/project
```

It prints paths from inside the container. To build the switched project outside of it, use C++20 and `-I<stl-vibes>/include`. To go back, run the same command with `--undo` at the end.
