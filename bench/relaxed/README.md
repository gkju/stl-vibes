# Containers that give up more

`growset`, `growmap`, `lazyset`, `lazymap` and `smallmap` beside `std`, our other containers, and optionally Boost's flat map and `ankerl::unordered_dense`. There are no results here yet: the numbers so far come from a shared machine, and only say where to look.

## When to use which

| Type | Gives up | For | Not for |
| --- | --- | --- | --- |
| `growset`, `growmap` | Erasing. Keys other than plain data. Growing without pauses: all elements move at once, while `fast_unordered_*` grows piece by piece | Numbering the edges or vertices of a mesh, marking what was visited, adding up a sparse matrix. The gain is largest if keys come roughly in their order | Very many tables of a few elements, walks over tables of 8 or fewer |
| `lazyset`, `lazymap` | Order inside a part of the tree, until something walks there. Reading from several threads without `sort_leaves()` | Sets of more than a few thousand numbers that change more often than they are walked or searched | Lookups in sets that fit in the L2 cache. A short walk after every change |
| `smallmap` | Iterators and references across any change. Small objects: each is as large as its first `N` elements | Very many maps that nearly always hold up to `N` elements, by default 2 | Maps that often hold just more than `N` elements. Moving them there costs about as much as filling a `std::map` |

`lazyset` pays off if a program makes many more changes than lookups and steps. [pogo++](../../tools/profile/profile.cpp) replays a recording on it, with every step of its iterators, and suggests it, `growset` or `smallmap` when one is clearly faster than the other types.

[What each guarantee costs, where these lose, and what is open](COSTS.md)

## What the benchmark does

- **Operations** on sets of 8 to 1,000,000 random 64-bit keys. `fill` starts from empty sets, and `dependent` makes each lookup wait for the one before. The others may overlap. `first_walk` comes right after filling, and `change_range10` walks ten elements after each change.
- **The same on maps** from numbers and from long strings to an `int`, rows `map_` and `string_map_`, for the types that differ only in whether they have iterators: `fastfastmap` and `fastmap`, `fastwritemap` and `lazymap`, `fastfast_unordered_map` and `fast_unordered_map`. `find` reads the value through whatever `find()` returns.
- **Programs**: numbering edges, merging equal points, assembling a sparse matrix and marking vertices, on triangle meshes in order and shuffled, then the neighbours of each vertex and sums of sparse rows.
- **Lives** of maps with 1, 2, 3 and 8 elements, from making to destroying, and `tiny_map_find` in many of them.

```
c++ -std=c++20 -O3 -march=native -DNDEBUG -Iinclude -DTYPE=grow bench/relaxed/bench.cpp -o grow
./grow                      # every row
./grow hit_3000             # one row
perf stat ./grow hit_3000 1 # one row for a second
```

`TYPE` is one of the structs near the top of [bench.cpp](bench.cpp). A row is the best of many passes, so run each build several times, in turns with the others, and take the median. The hash of `std` and of the other libraries is written out in the file; `growset` has its own.
