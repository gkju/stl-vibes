---
name: stl-vibes
description: Use when C++ code should get faster sets, maps, hash tables or sorts from the stl-vibes library, when switching a program from std containers to it, or when choosing between its types.
---

# Using stl-vibes

stl-vibes is a header-only C++20 library in `include/vibes`, with faster versions of standard containers and algorithms. It is not a full STL. Don't guess what it has: look in `include/vibes`.

## Pick a type

| Need | Type | Header |
| --- | --- | --- |
| Replace `std` without thinking | `vibes::set`, `map`, `unordered_set`, `unordered_map` | `set.hpp`, `map.hpp`, `unordered.hpp` |
| More speed, elements may move | `vibes::fastset`, `fastmap`, `fast_unordered_set`, `fast_unordered_map` | `fastset.hpp`, `fastmap.hpp`, `fast_unordered.hpp` |
| A hash table with long strings as keys, in new code that needs no iterators | `vibes::fastfast_unordered_set`, `fastfast_unordered_map` | `fast_unordered.hpp` |
| Sort numbers | `vibes::sort(first, last)`, also with `std::less` or `std::greater` | `sort.hpp` |
| Sort millions of numbers on many threads | `vibes::parallel_sort` | `parallel_sort.hpp` |

- Order never used? Take a hash table instead of a tree.
- `fast` is not always the faster one. In our benchmarks it lost to the plain types when walking through hash tables, and to `std` in programs with small sets that change all the time. See `bench/ordered/README.md`, `bench/unordered/README.md` and `bench/classic/README.md`, and time both.
- `vibes::sort` passes everything except numbers in contiguous memory to `std::sort`.

## Rules for the fast types

Any insertion or erasure may move elements. So, unlike with `std`:

1. **Don't keep a pointer or reference to an element over a change.** This is wrong: `auto& a = m[1]; m[2] = b; use(a);`. So is `m[1] == m[2]` if the second key may be new. Use `at()` or `find()` there.
2. **Loop over a `fastmap` or `fast_unordered_map` with `auto&&` or `const auto&`, not `auto&`.** Their iterators return a pair of references, not a reference to a pair. `auto p = *it` is not a copy of the value: changing `p.second` changes the map. For a copy, write `auto p = vibes::value_of(*it)` or `for (auto p : vibes::values_of(m))`.
3. **What an iterator returns is a reference too.** Rule 1 also holds for `const auto& k = *it` and `auto& v = it->second`, although the iterator itself stays usable.
4. **Old iterators.** After a change, `fastset` and `fastmap` iterators find their key again if it is at most 16 bytes of plain data. With other keys, such as strings, every change ends them. `fast_unordered` iterators always find their key again. Never go back with `std::prev`, or with `std::advance` and a negative count: it compiles, and then runs off the end. Use `--it` or `std::ranges::prev`.
5. **Comparisons.** `fastset` and `fastmap` need a comparison that reads nothing but the two keys. If it looks something up in a table, follows a pointer in the key or keeps a state, use `vibes::set` and `vibes::map`.
6. **Hash tables have another order than `std`'s.** Check that no output depends on it.
7. **Elements must not change their own container** from a constructor, destructor or conversion, as in a cache whose elements add the ones they depend on. It damages every fast type and `distmap`. `vibes::map`, `set` and `unordered_*` allow it.

`extract` and `merge` exist in none of them. The hash tables have no `bucket(key)`, `bucket_size` or iterators over one bucket. The compiler says so if anything else is missing.

## Switch an existing program

Use `tools/pointers`. It reads the program with Clang, decides where rule 1 would break, replaces the types, compiles the result in memory, and takes back what doesn't compile. Don't replace types by hand or with `sed` first.

```sh
cmake -S tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers
tool=build/pointers/element-pointers
```

1. **Get a `compile_commands.json`** with `cmake -DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, or put the compiler's flags after `--`. Start from a clean git tree, and build and test the program as it is, so that you can tell old failures from new ones.
2. **Look.** `$tool -p <build>` lists every container, with places where a pointer outlives a change.
3. **Preview.** `$tool --rewrite -p <build> > switch.patch` prints a patch. It changes files in the source folder that CMake was given, or in `--root`. Leave out submodules and copies of other projects with `--leave=<folder>`. The reasons for each choice go to stderr. Read them.
4. **Apply** with `--apply` instead of `--rewrite`.
5. **Build with C++20 or later and `-I<stl-vibes>/include`.** GCC 12 to 15, Clang 16, 18 and 21, and MSVC 2026 are tested. Add `-march=native`, or a CPU with AVX-512, for most of the speed. A project that sets `CMAKE_CXX_STANDARD` itself needs that line changed.
6. **Test.** Run the program's own tests, compare its output with the original's, and run once with `-fsanitize=address`. Add `-DVIBES_CHECK_POINTERS` to that run: the `fast` types then move their elements at every change, so a kept pointer fails at once. The tool only picks a `fast` type if it could follow every use, but it cannot see code outside of `compile_commands.json`.
7. **Time it** against the original with the same flags. Report what got slower too.

| Option | Use |
| --- | --- |
| `--stable-only` | Only types whose elements stay in place, as in `std`. Containers that the tool is not sure about get these anyway |
| `--accept=NAME` | A container marked "may have to stay in place" that you checked. Read every line in its notes, printed in full by `--all`, before you use this, and say which ones you accepted |
| `--keep-std` | Leave containers that need stable elements in `std` |
| `--pick` | Hash tables where a sorted container's order is never seen |
| `--tuned`, `--measured=FILE` | pogo++: choose from a recording, see below |

If a container stays slower than it could be, the notes say which line is in the way. Often a small change frees it: copy the value instead of holding a reference, or use `at()` for a key that is there.

## pogo++: choose from a recording

pogo++ is this library's profile-guided choice of data structures. When you time its result, turn on the compiler's own PGO for both the original and the new program, or for neither.

Only if `tools/profile` and `include/vibes/tuned.hpp` exist. For sets and maps of numbers it can find a layout that fits how the keys are spread. In most programs the plain tree wins, so do this only for containers that a profiler shows to be hot.

```sh
git worktree add ../recording                      # A copy to record in.
$tool --apply --tuned -p <its build> --root=../recording
# Build it with -DVIBES_RECORD, then run it on typical input:
VIBES_TRACE=app.trace ./app
profile app.trace --json choices.json --header choices.hpp
$tool --apply --measured=choices.json -p <build> --root=<source>
# Build with -include choices.hpp.
```

If the notes say that a hash table was faster in the recording but the order is used somewhere, look at that place. If it only prints or debugs, ask before you give up the order.

The names in both copies match only if both start from the same source. Record several typical inputs, and time the result on an input that you did not record.

## When something goes wrong

- **Errors about `auto&`** and a temporary: rule 2.
- **Wrong values or a crash after switching:** compile with AddressSanitizer. Then switch back half of the containers at a time, or use `--stable-only` to see whether moving elements is the cause.
- **"does not compile as C++20 even without changes":** fix the program for C++20 first, in its own commit.
- **A type in a macro, a base class or an alias template** stays in `std`. Change it by hand if it matters.
- **The program got slower:** look for tiny containers, and for large elements in `fast_unordered` tables, which store elements inside the table.
