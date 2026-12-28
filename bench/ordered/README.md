# Benchmark for the ordered containers

`bench.cpp` times one container, key type and size per process. `run.py` runs the whole matrix, takes turns between containers, and only counts a run while the rest of the machine is quiet.

EASTL is not part of this repository. Fetch it next to the sources:

```sh
git clone --depth 1 -b 3.27.01 https://github.com/electronicarts/EASTL cache/eastl/EASTL
git clone https://github.com/electronicarts/EABase cache/eastl/EABase
git -C cache/eastl/EABase checkout 0699a15efdfd20b6cecf02153bfa5663decb653c

g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude \
  -isystem cache/eastl/EASTL/include -isystem cache/eastl/EABase/include/Common \
  bench/ordered/bench.cpp cache/eastl/EASTL/source/{red_black_tree,allocator_eastl,assert}.cpp -o build-bench

python3 bench/ordered/run.py gcc=./build-bench --out results.csv
```

| Name | Container |
|---|---|
| `std` | `std::set` or `std::map` |
| `std_arena` | The same with a simple arena allocator, to show how much of the gain is only that |
| `eastl` | `eastl::set` or `eastl::map` |
| `eastl_vector` | `eastl::vector_set` or `eastl::vector_map`, a sorted array. Its references and iterators do not survive changes |
| `vibes` | `vibes::set` or `vibes::map` |
| `fast` | `vibes::fastset` or `vibes::fastmap` |
| `fastfast` | `vibes::fastfastset` or `vibes::fastfastmap` |
| `fastwrite` | `vibes::fastwriteset` or `vibes::fastwritemap` |

Times are nanoseconds per element or per lookup, except `range_of_100`, which is per range. `iterate_first` walks a set that nothing has read in order yet. `change_with_10%_walks` is the mean over random calls to one set, of which 10% search for a key and walk 10 keys from there, and the others add or remove one. `bytes` is heap memory per element with `malloc`'s own overhead, plus the container object. Small sizes use many containers with 65,536 elements in total, so they also measure cache misses between containers.

`small.cpp` times lookups in one container of 1 to 100 keys, where nothing misses the cache. It needs no EASTL:

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude bench/ordered/small.cpp -o small && ./small > small.csv
```

`insert_present` adds a key that is already there. `insert_fresh` does the same with a key that was copied just before, as when a program reads its keys from a file.

## Tiny containers

`tiny.cpp` times 512 sets or maps that hold only a few elements each. It needs no EASTL.

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude bench/ordered/tiny.cpp -o build-tiny
taskset -c 2 ./build-tiny std 0 1 2 4 8 16 32 > tiny.csv
```

With `std` as the first argument it times `std::set` and `std::map` too. The numbers after it are the elements in each container. Times are nanoseconds per container, except that a lookup counts one search. `bytes` is all memory of one container that was filled one by one, and `bytes_copy` that of its copy.

`results/tiny.csv` has the medians of three rounds. `results/tiny-to-large.csv` compares `fastset` and `fastmap` before and after they got their form for few elements, with 16 to 65,536 numbers. In that file GCC skips the wait in `find_dependent` for the old `fastset`, because it knows that the key it finds is the one it searched for. So 6 ns there is not a real time, and 22 to 30 is no loss.

Every round has new keys and searches for them in a new order. With the same ones each time, the processor learns the outcome of thousands of branches, and `std::set` looks several times faster than it is with keys it has not seen.
