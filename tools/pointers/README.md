# Switch a program to this library

`std::set`, `std::map` and the unordered containers promise that an element stays where it is until it is erased. Our `fast` types drop that promise for speed. This tool reads a program, says for each container whether the program relies on it, and can [switch the program](#switching) to our containers and algorithms.

It uses Clang to read the code, follows pointers through the whole program, and always gives the same answer for the same code.

```sh
cmake -S tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers
ctest --test-dir build/pointers
build/pointers/element-pointers -p <build folder of your program> --root=<its source folder>
```

Building it needs Clang and its development files: `clang-21`, `libclang-21-dev` and `llvm-21-dev` on Ubuntu 26.04. Versions 18 and 21 are tested. The program you check needs a `compile_commands.json`, which CMake writes with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`. For a few files without one, put the compiler's flags after `--`:

```sh
element-pointers one.cpp two.cpp -- -std=c++20 -Iinclude
```

## The answers

```
bank.hpp:8:28: warning: 'bank::accounts_' (std::map<int, account>) needs elements that stay in place
main.cpp:4:20: note: pointer or reference from operator[], in 'a'
main.cpp:5:7: note: calls bank::open, which may change the container (operator[] at bank.cpp:2:38)
main.cpp:6:5: note: used again here
```

| Answer | Meaning | Use |
| --- | --- | --- |
| `can be vibes::fastmap` | No pointer or reference to an element is used after the container may have changed | A `fast` type |
| `needs elements that stay in place` | One is, and the notes show where | `vibes::map`, `vibes::set` or the unordered versions, or change the code shown |
| `may need elements that stay in place` | A pointer is kept in a member or a global, or two names may mean the same container | Look at the notes and decide |
| `uses node handles` | The program calls `extract` or `merge`, which none of our containers have | Stay with `std` |

The output has the form of compiler messages, so editors can jump to each line. `--json` prints it for scripts, `--all` prints every place instead of three per container, and `--strict` returns 1 unless every container can use a `fast` type, for use in CI.

## Switching

```sh
element-pointers --rewrite -p build --root=. > switch.patch   # Look at it first,
element-pointers --apply -p build --root=.                    # or change the files.
```

```
src/bank.hpp:8:28: bank::accounts_: std::map becomes vibes::map
    elements have to stay in place
src/state.h:130:32: State::pools_: std::map becomes vibes::fastmap
```

Each container gets the fastest type that the program allows: a `fast` one, else the one that follows the standard, else it stays in `std`. The tool then compiles the changed program in memory, as C++20, and takes back what does not compile, with the reason. Reading and checking takes about as long as compiling the program two to four times without optimisation.

- **Types change together.** If a map is passed to a function, the parameter gets the same type, and so do the iterators, typedefs and return types that belong to it.
- **`for (auto& p : m)` becomes `auto&& p`** for `fastmap`, whose iterators return a pair of references.
- **Changes of meaning that would still compile** keep a container from the `fast` types: changing `p` in `for (auto p : m)`, changing `mutable` members of a key, and references to what an unordered map's iterator returned.
- **`std::sort` and other algorithms** on numbers in contiguous memory become ours, if this checkout has them.
- **Includes** are added. The `std` ones stay.

| Option | Effect |
| --- | --- |
| `--stable-only` | Only `vibes::set`, `map` and the unordered ones, whose elements stay in place |
| `--accept=NAME` | Let this container move its elements although the answer was "may", after you checked the places in the notes |
| `--keep-std` | Leave containers whose elements must stay in place in `std` |
| `--pick` | Make a sorted container a hash table if no code sees its order, and its key is a number, pointer or string |
| `--tuned` | Name the sets and maps of numbers, so that `tools/profile` can record them |
| `--measured=FILE` | Use the types that `profile --json` found fastest in that recording |
| `--vibes=DIR` | The folder with `vibes/fastset.hpp`, if not the one of this checkout |

### Measuring instead of guessing

Whether knowing the keys pays off depends on the data, so `--tuned` and `--measured` leave it to a recording. In the first step, sets and maps become `vibes::tuned_set<"name", ...>`. Do that in a copy, build it with `-DVIBES_RECORD` and run it. `profile` replays the calls on every type. The second step writes the winners into the original source, which is then built with `-include choices.hpp`. This needs `tuned.hpp` and `tools/profile`.

`profile` may also find that a hash table is faster, if the order of the keys is never needed. A recording cannot prove that, so the tool looks for code that uses the order. If there is any, even code that did not run, the container keeps its order and the notes say where.

### After switching

Build with C++20 or later, with Clang or GCC, and run the program's own tests. Things to know:

- GCC 14 and later compile all of our headers. GCC 13 rejects the container headers of some versions of this library.
- Hash tables have another order than those of `std`. The tool says how many of them the program walks through.
- `const auto&` over a `fast_unordered_map` copies each element.
- Types in macros, base classes, alias templates and `std::set s{1, 2}` without `<int>` stay in `std`.
- `fast` is not always faster, see the [benchmarks](../../bench/classic/README.md). Time the program.

### Did it work?

These programs were switched without a change by hand, except for setting C++20 in their build files. They gave the same output as before.

| Program | Containers switched | Compared |
| --- | --- | --- |
| Ninja 1.11.1 | 39 of 42. The others are objects of a class that derives from a container | Its 382 tests |
| bedtools 2.31.1 | 60 of 62, and 8 calls of `sort` | Its test suite, with the same results line by line |
| HiGHS 1.16.1 | 48 of 58, and 1 call of `sort` | 24 random optimisation problems, down to the number of steps |
| [Classic programs](../../bench/classic/README.md) | 24 of 24, and 4 calls of `sort` | 23 programs, with the small inputs |

This was on Linux with GCC 14.2. `ctest` repeats it for the classic programs.

## What counts

A pointer that is gone before the next change is harmless, so `m[k] = v` and `for (auto& [k, v] : m) v++` are fine. These are not:

- **A reference held over an insertion.** `auto& a = m[1]; m[2] = b; use(a);`
- **Two lookups in one expression.** In `m[1] == m[2]`, the second `[]` may insert and move what the first one found. If both keys are always there, nothing moves, but the tool cannot know that. `at()` or `find()` makes it safe.
- **`auto [k, v] = *it` on a map.** With `std::map` that is a copy. `fastmap`'s iterators return a pair of references, so there `k` and `v` point into the map.

Iterators are judged by what ours can do. `fastset` and `fastmap` find a small key again after a change (up to 16 bytes, copied bit by bit), and `fast_unordered_*` any key. So an old iterator only counts against `fastset` and `fastmap`, and only with other keys, such as strings. If one needs a new search, a note says so, because it costs time.

A note that says `before switching` marks a reference taken through an iterator of an unordered map. `fast_unordered_map`'s iterators return copies, so that line has to change.

## Limits

The tool does not run the program. It assumes that every branch can be taken and every `[]` can insert, so it warns about some code that is fine. It can also miss things:

- Code that is not in the files it reads. If a container is passed to such code and changed there, the answer is "may".
- Calls through function pointers, and through a `std::function` after the statement that created it.
- Arguments that the standard library passes on to one of your constructors, as in `v.emplace_back(m[k])`, if the new object keeps a reference.
- Two smart pointers to the same container, and containers inside objects that are copied or moved while something points into them.
- Threads.
- Sets whose keys have `mutable` members that the program changes in place. `fastset` returns small keys as copies, so the change would be lost. `--rewrite` does look for this.

So "can be" means that no use was found. Test with AddressSanitizer after switching.

Without `--rewrite` it checks nothing else about the switch: a `fast` type may lack a function that the program calls.

## Real programs

These are the answers for five programs, on 4 cores. Test programs in the same build are included.

| Program | Files | Containers | `fast` | Not | By hand | Time |
| --- | --- | --- | --- | --- | --- | --- |
| Ninja 1.11.1 | 55 | 42 | 42 | 0 | 0 | 5 s |
| bedtools 2.31.1 | 162 | 62 | 56, and 2 multimaps | 3 | 1 | 22 s |
| GEOS 3.12.1 | 709 | 366 | 363 | 0 | 3 | 2 min |
| HiGHS 1.16.1 | 238 | 58 | 52, and 4 multimaps | 0 | 2 | 1 min |
| Gmsh 4.12.1 | 510 | 1,241 | 1,152, and 64 multisets and multimaps | 17 | 8 | 2 min |

Multisets and multimaps have no `fast` type yet. Four bedtools files did not compile here and were left out.

- **Gmsh** has the clearest case. `adaptiveVertex::add` inserts into a `std::set` and returns a pointer to the element, and its callers collect several of those before using them.
- **HiGHS** keeps set iterators in vectors. For most of its sets that is fine, since the keys are pairs of numbers. Two sets have 24-byte keys, and those are the two to check by hand.
- **bedtools** has three warnings of the "may insert" kind. In two of them the key always exists, so the code would work with a `fast` type.

The warnings for bedtools, GEOS and HiGHS were compared with the source, and a sample of those for Gmsh. Ninja, bedtools and HiGHS also ran with the containers [switched](#did-it-work).

## How it works

`collect.cpp` reads one file at a time. For each function it works out which variables and temporaries may point into which container, and which of them are still needed at each change and each call. `link.cpp` then puts the functions together: what each one changes, returns and keeps, including through virtual calls and lambdas. A member such as `Graph::nodes_` counts as one container for all objects of its class, but if two different objects are involved, the answer is only "may".

`types.cpp` collects where container types are written and which of them values pass between. `rewrite.cpp` picks a type for each group of them, writes the new source and compiles it.

`tests/pointers` has small functions with the expected answer next to each container, and programs that are switched, run and compared.

Clang has a similar check, [`-Wlifetime-safety-experimental-invalidation`](https://clang.llvm.org/docs/LifetimeSafety.html). It looks for bugs under the standard's rules, where inserting into a map is harmless, so it cannot answer this question.
