# Which sets and maps can move their elements?

`std::set`, `std::map` and the unordered containers promise that an element stays where it is until it is erased. Our `fast` types drop that promise for speed. This tool reads a program and says for each container whether the program relies on it.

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
- Sets whose keys have `mutable` members that the program changes in place. `fastset` returns small keys as copies, so the change would be lost.

So "can be" means that no use was found. Test with AddressSanitizer after switching.

It also checks nothing else about the switch: a `fast` type may lack a function that the program calls. The compiler reports that.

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

The warnings for bedtools, GEOS and HiGHS were compared with the source, and a sample of those for Gmsh. The `fast` answers were not checked by switching the containers and running the programs.

## How it works

`collect.cpp` reads one file at a time. For each function it works out which variables and temporaries may point into which container, and which of them are still needed at each change and each call. `link.cpp` then puts the functions together: what each one changes, returns and keeps, including through virtual calls and lambdas. A member such as `Graph::nodes_` counts as one container for all objects of its class, but if two different objects are involved, the answer is only "may".

`tests/pointers` has small functions with the expected answer next to each container.

Clang has a similar check, [`-Wlifetime-safety-experimental-invalidation`](https://clang.llvm.org/docs/LifetimeSafety.html). It looks for bugs under the standard's rules, where inserting into a map is harmless, so it cannot answer this question.
