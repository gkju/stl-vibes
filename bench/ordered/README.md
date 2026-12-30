# Benchmark for the ordered containers

`bench.cpp` times one container, key type and size per process. `run.py` runs the whole matrix, takes turns between containers, and only counts a run while the rest of the machine is quiet. [`writes.md`](writes.md) describes a second benchmark, for changes whose answer nobody needs.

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

Times are nanoseconds per element or per lookup, except `range_of_100`, which is per range. `iterate_first` walks a set that nothing has read in order yet. `change_with_10%_walks` is the mean over random calls to one set. Some search for a key and walk 10 keys from there, and the others add or remove one. **The names overstate the share of walks**, because each change is counted once and timed as two calls. For 1, 10, 50 and 90% it is really 0.5, 5.3, 33 and 82%. `bytes` is heap memory per element with `malloc`'s own overhead, plus the container object. **In the current files the object is counted twice**, which adds 3 bytes per element to `std::set` with 16 elements and next to nothing from 1,024 on. Small sizes use many containers with 65,536 elements in total, so they also measure cache misses between containers.

`small.cpp` times lookups in one container of 1 to 100 keys, where nothing misses the cache. It needs no EASTL:

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude bench/ordered/small.cpp -o small && ./small > small.csv
```

`insert_present` adds a key that is already there. `insert_fresh` does the same with a key that was copied just before, as when a program reads its keys from a file.

## Sets and maps with equal keys

`multi.cpp` does what `bench.cpp` does, for `multiset` and `multimap`. It is built like `bench.cpp` and run by the same script. The part after the slash says how often each key occurs, and `all` means that there is only one key:

```sh
python3 bench/ordered/run.py gcc=./build-multi --impls std,eastl,vibes \
  --types u32/1,u32/4,u32/64,u32/all,map_f64/1,map_f64/64,map_text/4 --sizes 4,16,1024,65536,1048576 --out multi.csv
```

`walk_equal` is the time for each element found, search included. `visit_empty` erases and searches in containers that have never held anything, for each container. In `find_dependent` and `next_from_old`, the elements are asked for in random order. In `find_dependent`, about every fourth lookup asks for the same key as the one before, so its rows show less than the cost of a real chain. The results are in [`multi.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/multi.csv).

`run.py` and `writes.py` write a second file, `<out>.machine.csv`, with the free memory, the swap in use and the peak memory of every run, and they repeat a run if anything was swapped. On processors with two sizes of L3 cache, such as the 9950X3D, build `probe.cpp` and pass it with `--probe`: the file then also has the latency of 56 MB of memory before and after each run, which tells the core groups apart.

## Tiny containers

`tiny.cpp` times 512 sets or maps that hold only a few elements each. It needs no EASTL.

```sh
g++ -std=c++20 -O3 -march=native -mprefer-vector-width=512 -Iinclude bench/ordered/tiny.cpp -o build-tiny
taskset -c 2 ./build-tiny std 0 1 2 4 8 16 32 > tiny.csv
```

With `std` as the first argument it times `std::set` and `std::map` too. The numbers after it are the elements in each container. Times are nanoseconds per container, except that a lookup counts one search. `bytes` is all memory of one container that was filled one by one, and `bytes_copy` that of its copy.

[`tiny.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/tiny.csv) has the medians of three rounds. [`tiny-to-large.csv`](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/ordered/results/tiny-to-large.csv) compares `set`, `map`, `fastset` and `fastmap` before and after they got their form for few elements, with 16 to 65,536 numbers. In that file `find_dependent` is not a real chain for `fastset`: the compiler knows that the key it finds is the one it searched for, and does not wait for it.

Compare two versions of the library only with the same arguments. The benchmark destroys 512 containers at once, and glibc then gives the memory back to the system, so the next round pays for new pages. How much depends on what ran before. With `GLIBC_TUNABLES=glibc.malloc.trim_threshold=134217728` it keeps the memory: copies of 12 strings then take 77 ns instead of about twice that, and `std::set` 132 ns. `tiny.csv` uses the default.

Every round has new keys and searches for them in a new order. With the same ones each time, the processor learns the outcome of thousands of branches, and `std::set` looks several times faster than it is with keys it has not seen.
