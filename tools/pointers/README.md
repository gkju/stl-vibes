# Switch a program to this library

`std::set`, `std::map` and the unordered containers promise that an element stays where it is until it is erased. Our `fast` types drop that promise for speed. This tool reads a program, says for each container whether the program relies on it, and can [switch the program](#switching) to our containers and algorithms.

It uses Clang to read the code, follows pointers through the whole program, and always gives the same answer for the same code. A container only counts as safe for a `fast` type if every use of its elements could be followed. See [what it guarantees](#what-it-guarantees).

```sh
cmake -S tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers
ctest --test-dir build/pointers
build/pointers/element-pointers -p <build folder of your program>
```

Building it needs Clang and its development files: `clang-21`, `libclang-21-dev` and `llvm-21-dev` on Ubuntu 26.04. Versions 18 and 21 are tested. The program you check needs a `compile_commands.json`, which CMake writes with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`. A C++ command in it without `-std=` is read as C++20, whatever your compiler's default is. For a few files without one, put the compiler's flags after `--`:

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
| `can be vibes::fastmap` | Every pointer, reference and iterator to an element was followed, and none is used after the container may have changed | A `fast` type |
| `needs elements that stay in place` | One is, and the notes show where | `vibes::map`, `vibes::set` or the unordered versions, or change the code shown |
| `may need elements that stay in place` | It could not be shown either way. The notes say why | The same. If you check the places in the notes, you can overrule it |
| `has to stay in std` | The program calls `extract` or `merge`. The `fast` types don't have them. In the others they work, but then every element gets memory of its own, and small containers are slower to build and copy than `std`'s. Or the constructor or destructor of a value changes the same container while it is being changed | Stay with `std` |

"May" is common for containers that several threads use, that code from outside gets, or whose iterators are kept in members.

The output has the form of compiler messages, so editors can jump to each line. `--json` prints it for scripts, `--all` prints every place instead of three per container, and `--strict` returns 1 unless every container can use a `fast` type, for use in CI.

The checker also lists `std::priority_queue`. It leaves it in `std` even with `--pick`. The vector queue can lose to `std` on small inputs and omits the protected members `c` and `comp`.

## Switching

```sh
element-pointers --rewrite -p build > switch.patch   # Look at it first,
element-pointers --apply -p build                    # or change the files.
```

```
src/bank.hpp:8:28: bank::accounts_: std::map becomes vibes::map
    elements have to stay in place
src/state.h:130:32: State::pools_: std::map becomes vibes::fastmap
```

Only files in the program's source folder change. That is the folder CMake was given, or `--root`. It may hold copies of other projects, such as submodules. Leave them out with `--leave=third_party`.

A container gets a `fast` type only if the answer is "can be". Otherwise it gets the type that follows the standard, whose elements stay in place, or else it stays in `std`. The tool then compiles the changed program in memory, as C++20, and takes back what does not compile, with the reason. Reading and checking takes about as long as compiling the program two to four times without optimisation.

- **Types change together.** If a map is passed to a function, the parameter gets the same type, and so do the iterators, typedefs and return types that belong to it.
- **`for (auto& p : m)` becomes `auto&& p`** for the fast maps, whose iterators return a pair of references.
- **Copies stay copies.** With a fast map, `auto p = *it` would hold references to the element. So it becomes `auto p = vibes::value_of(*it)`, and `for (auto p : m)` becomes `for (auto p : vibes::values_of(m))`. Both copy the element, as `std::map` does.
- **Changes of meaning that would still compile** keep a container from the `fast` types: other copies of a whole element, such as `std::tuple(*it)`, a parameter `const std::pair<const K, V>&`, `mutable` members of a key, and `use_count()` of a `shared_ptr` or `expired()` of a `weak_ptr` if the key of an unordered container has a `shared_ptr`, because the iterators hold a copy of the key. A type that is cast to `void*`, thrown, put into `std::any` or `typeid`, or chosen by an overload or a specialisation stays in `std`, because the other side would still expect that. `std::prev`, and `std::advance` or `std::next` with a count that may be negative, only work with iterators that follow the standard, so they too rule out the `fast` types, as does code that asks for an iterator's category. `--it`, `rbegin()` and `std::ranges::prev` are fine.
- **`std::sort` and other algorithms** on numbers in contiguous memory become ours, if this checkout has them. So do those of `std::ranges`, also when they are called through an alias or `using namespace`. Calls that ours would only pass on to `std` stay: those with a projection, with an order other than `std::less` and `std::greater`, on a view such as `take`, from `v.begin()` to `v.cend()`, or with a floating-point key in integers. Two things may differ: `partition` puts the elements in another order, and `copy_if` and similar ones ask your function about a whole block before they write it. So the function must not read the output, and if it throws, fewer results have been written.
- **Includes** are added. The `std` ones stay.

| Option | Effect |
| --- | --- |
| `--stable-only` | Only `vibes::set`, `map` and the unordered ones, whose elements stay in place |
| `--accept=NAME` | Let this container move its elements although the answer was not "can be", after you checked the places in the notes |
| `--leave=PATH` | Don't change this file or folder |
| `--report=FILE` | Also write the answers to this file as JSON, with the type that each container gets, and why not a faster one |
| `--backup=DIR` | With `--apply`, first copy each file that changes to this folder |
| `--keep-std` | Leave containers whose elements must stay in place in `std` |
| `--pick` | Make a sorted container a hash table if no code sees its order, and its key is a number, pointer or string |
| `--tuned` | Name the sets and maps of numbers, so that `tools/profile` can record them |
| `--measured=FILE` | Use the types that `profile --json` found fastest in that recording |
| `--vibes=DIR` | The folder with `vibes/fastset.hpp`, if not the one of this checkout |

### pogo++: measuring instead of guessing

pogo++ picks the data structure from a recording of the program, as a compiler's profile-guided optimisation (PGO) picks the machine code. The two add up, so compare a program with pogo++ and PGO to one with `std` and PGO.

Whether knowing the keys pays off depends on the data, so `--tuned` and `--measured` leave it to a recording. In the first step, sets and maps become `vibes::tuned_set<"name", ...>`. Do that in a copy, build it with `-DVIBES_RECORD` and run it. `profile` replays the calls on every type. The second step writes the winners into the original source, which is then built with `-include choices.hpp`. This needs `tuned.hpp` and `tools/profile`.

`profile` may also find that a hash table is faster, if the order of the keys is never needed. A recording cannot prove that, so the tool looks for code that uses the order. If there is any, even code that did not run, the container keeps its order and the notes say where.

### After switching

Build with C++20 or later, with Clang or GCC, and run the program's own tests. Things to know:

- A build with `-DVIBES_CHECK_POINTERS -fsanitize=address` moves all elements of the `fast` types at every change. If a pointer was kept after all, the first run of that code reports it, instead of the unlucky one.
- Hash tables have another order than those of `std`. The tool says how many of them the program walks through.
- Types in macros, base classes, alias templates and `std::set s{1, 2}` without `<int>` stay in `std`. So do containers that are only made with `new` or `make_unique`, and those are not listed in the answers.
- `fast` is not always faster, see the [benchmarks](../../bench/classic/README.md). Time the program.

### Did it work?

These programs were switched without a change by hand. They gave the same output as before.

These counts are from an earlier version of the checker. The current one is stricter and switches fewer containers.

| Program | Containers switched | Algorithm calls | Compared |
| --- | --- | --- | --- |
| Ninja 1.11.1 | 39 of 42. The others are objects of a class that derives from a container | 7 | Its 382 tests |
| bedtools 2.31.1 | 62 of 62 | 21 | Its test suite, with the same results line by line |
| FlatBuffers 26.12.11 | 149 of 149 | 18 | Its tests |
| yaml-cpp 0.9.0 | 8 of 29. Most others are in its tests, which check that it accepts the types of `std` | 6 | Its tests |
| HiGHS 1.16.1 | 57 of 71. The others are passed to code that asks for the `std` type, or are unordered multimaps, which we don't have | 156 | Its tests, and 24 random optimisation problems, down to the number of steps |
| [Classic programs](../../bench/classic/README.md) | 24 of 24 | 4 | 23 programs, with the small inputs |

This was on Linux with GCC 14.2 and Clang 18. FlatBuffers was not used while the tool was written, and worked at the first attempt. `ctest` repeats the classic programs, and they also pass with GCC 13.3.

## What counts

A pointer that is gone before the next change is harmless, so `m[k] = v` and `for (auto& [k, v] : m) v++` are fine. These are not:

- **A reference held over an insertion.** `auto& a = m[1]; m[2] = b; use(a);`
- **Two lookups in one expression.** In `m[1] == m[2]`, the second `[]` may insert and move what the first one found. If both keys are always there, nothing moves, but the tool cannot know that. `at()` or `find()` makes it safe.
- **`auto [k, v] = *it` on a map.** With `std::map` that is a copy. The iterators of the fast maps return a pair of references, so there `k` and `v` point into the map. If the tool makes the switch, it writes `vibes::value_of(*it)`, but it still counts `k` and `v` as references, to be safe.

Iterators are judged by what ours can do. `fastset` and `fastmap` find a small key again after a change (up to 16 bytes, copied bit by bit), and `fast_unordered_*` any key. So an old iterator only counts against `fastset` and `fastmap`, and only with other keys, such as strings. If one needs a new search, a note says so, because it costs time.

What an iterator returned is judged on its own. `const auto& k = *it` and `auto& v = it->second` refer to the element, so they count like any other reference: `it` survives a change, but `k` and `v` don't. Only the iterators of `fastset` with small keys return copies. There a named copy is fine, but a pointer to one does not last.

An ordered container also needs an order that depends on nothing but its keys. `fastset` and `fastmap` may compare with a key that was erased earlier, so they lose elements if the program erases a key, changes what decides its place, and inserts it again. An example is a set of node numbers sorted by a table of distances. Their iterators also compare keys on the way to the next one, so `for (auto* p : s) delete p;` fails if the comparison follows the pointers. So the answer is "check" for a comparison that reads a variable outside the keys, has members of its own, follows a pointer or reference, or is only known when the program runs. `std::string_view` keys count as pointers. Comparing the pointers themselves is fine, and so are constants. This also covers an `operator<` of the key's class, and whatever these functions call.

A note that says `before switching` marks code that would mean something else with the `fast` type, although it would still compile. An example is `auto p = *it` on a map, where `p` would no longer be a copy. If you switch by hand, change those lines first. `--apply` does that where it can, and otherwise picks another type.

## What it guarantees

If the answer is "can be", then no pointer, reference or iterator to an element of that container is used after a change that could move the element, on any path through the program, for any input. The exception is an iterator that finds its key again. And the order of a set or map depends on its keys alone. This holds under these assumptions:

- **The tool reads the whole program.** Every source file that touches the container is in `compile_commands.json` and compiles. If a file has errors, everything it may use is "may". With `--rewrite` and `--apply`, files are read as C++20 at least, like the switched program. Clang rejects some `std::vector` members of a type that is not complete yet, which GCC accepts as C++20. The tool then reads the file with a destructor that is not `constexpr` for vectors of a type that is not complete where they are first used. So code that asks whether such a vector works in constant expressions may be misread. It can't do that if the file also has a vector of a template that needs the missing type, such as `std::pair<int, part>`. Then the file still has errors. If a function without source gets a container, or a pointer to an element, that container is "may". A library that is linked with the program and calls its functions without being told of them is not seen.
- **Code without source keeps to its interface.** It calls functions of the program only if it was given a pointer to them, and reaches only objects that it was given or that are global.
- **The standard library does what the standard says.** Its headers are read like other code. Compiled functions such as `memcpy` and `printf` are on a list of those that keep no pointer. An allocator, comparison or hash function of your own is read like any code. Calls that the library makes out of sight, such as those of a stream to your buffer, or of a pool to your memory resource, are covered case by case, so a rare one may be missing. It is a good check to run the tests of the switched program with AddressSanitizer.
- **The program is valid C++** before the switch. A pointer hidden from the type system, for example written to a file and read back, is not tracked. Casts to integers and `void*` are, and lead to "may".
- **Clang sees what your compiler sees.** Code that only another compiler or another `#ifdef` branch builds is not read. If you build several configurations, check each one.

The guarantee is about pointers. These things change with the type, and no answer covers them:

- `sizeof` and layout, so all code that shares a container must be compiled again.
- The order in hash tables, in which order a container destroys its elements at its end, and which operations throw or allocate.
- `fast` types may be slower.

The tool does not run the program. It assumes that every branch can be taken and every `[]` can insert, so it warns about some code that is fine. That is on purpose: a wrong "may" costs some speed, a wrong "can be" is a bug.

It is a program too, and may have mistakes. These tests look for them, and the first two run in `ctest`:

- 450 small programs, most of which keep a pointer in a way that is hard to follow. Each is switched, built with `VIBES_CHECK_POINTERS` and AddressSanitizer, run, and compared with the original.
- Random programs that keep, pass and drop pointers in many ways, tested in the same way: `tests/pointers/random_programs.py <element-pointers> --count 1000`.
- The [real programs](#real-programs) below.

## Real programs

These are the answers for some large programs, on 4 cores. Test programs in the same build are included. "By hand" means that the tool could not show it either way, so it uses types that keep their elements in place.

These counts are from an earlier version of the checker. The current one is stricter and switches fewer containers.

| Program | Files | Containers | `fast` | Not | By hand | Time |
| --- | --- | --- | --- | --- | --- | --- |
| Ninja 1.11.1 | 55 | 42 | 42 | 0 | 0 | 5 s |
| bedtools 2.31.1 | 199 | 62 | 56, and 2 multimaps | 3 | 1 | 27 s |
| GEOS 3.16 (development version), without its unit tests | 484 | 71 | 62 | 1 | 8 | 1.5 min |
| HiGHS 1.16.1 | 238 | 71 | 49 | 1 | 21 | 1.5 min |
| Gmsh (development version) | 664 | 1,737 | 790, and 21 multisets and multimaps | 59 | 867 | 5.5 min |

Multisets and multimaps have no `fast` type yet.

- **Gmsh** has the clearest case. `adaptiveVertex::add` inserts into a `std::set` and returns a pointer to the element, and its callers collect several of those before using them.
- **HiGHS and Gmsh** run on several threads. The tool does not know which locks or tasks keep two threads apart, so every container that both may reach is one to check by hand.
- **bedtools** has three warnings of the "may insert" kind. In two of them the key always exists, so the code would work with a `fast` type.

## How it works

`collect.cpp` reads one file at a time. For each function it works out which variables and temporaries may point into which container, and which of them are still needed at each change and each call. `link.cpp` then puts the functions together: what each one changes, returns and keeps, including through virtual calls, function pointers, lambdas and threads. `outside.cpp` reads the bodies of library functions to see which of the program's functions they call. `order.cpp` reads the comparisons. A pointer that is followed lives in a local variable, a temporary, or an object that is passed by reference. Wherever else it goes, into a member, a global or a cast, it counts as kept for good. A member such as `Graph::nodes_` counts as one container for all objects of its class, but if two different objects are involved, the answer is only "may".

`types.cpp` collects where container types are written and which of them values pass between. `rewrite.cpp` picks a type for each group of them, writes the new source and compiles it.

`tests/pointers` has the programs for all of this, with the expected answer next to each container.

Clang has a similar check, [`-Wlifetime-safety-experimental-invalidation`](https://clang.llvm.org/docs/LifetimeSafety.html). It looks for bugs under the standard's rules, where inserting into a map is harmless, so it cannot answer this question.
