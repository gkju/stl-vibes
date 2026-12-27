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

## Changes without an answer

`writes.cpp` times the same containers, and `fastbuffer` for `vibes::fastbufferset` and `vibes::fastbuffermap`, on changes whose answer nobody needs. Build it like `bench.cpp`, with `writes.cpp` in its place, and run it with `python3 bench/ordered/writes.py gcc=./build-writes --out results.csv`.

- `only_insert` fills an empty set and asks for its size at the end. `insert` wants an answer each time.
- `only_change` adds and removes random keys. In rows such as `10%_contains`, that share of the calls are lookups, calls of `size()`, or walks over about 10 keys.
- `contains_hit_waiting` starts with a full buffer and `contains_hit` with an empty one.
- `--latency` times each call by itself five times and keeps its fastest time, so interrupts don't count. The clock's own time is subtracted, and its steps are 10 ns.
