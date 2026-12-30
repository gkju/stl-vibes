# Integer lookups

This benchmark compares the lookups in two copies of the headers, such as `main` and a branch. It covers integer keys in `set`, `map`, `fastset`, `fastmap`, `unordered_set` and `unordered_map`. A map lookup reads the mapped value. Cases ending in `.contains` only ask whether the key is there.

## What the lookups do

**Ordered containers.** Going down the tree needs the rank of the key in each node, because the rank selects the child. The leaf does not. For integer keys and the standard orders, `find` and `contains` compare the leaf with the key for equality and cut the mask to the number of keys in the leaf. `find` in `fastset` then compares the found key once more. This tells the compiler that it is the key that was asked for, so code that reads it from the result does not wait for the leaf. Floating-point keys, custom orders, keys of another type and leaves with unsorted keys still use the general search.

`count_present(std::span<const Key>)` is an extension. It returns how many of the given keys are in the container, and counts repeated keys each time. It moves up to 32 searches down the tree together and prefetches the next node of each. In a container with one leaf there is nothing to wait for, and it takes about as long as single lookups, up to 14% more.

**Unordered containers.** With plain integer keys, `contains` used to turn the matching slot into a position and compare that with "not found". It now returns whether any slot matched. It first branches on whether the group has overflowed, which is almost always false and easy to predict, and not on whether the key is there, which is often random. `find` and `at` read the element straight from the matching slot.

`unordered_set` and `unordered_map` also provide `count_present`. On large tables that compare keys directly, it saves the next 32 hashes and prefetches the corresponding home groups. That gives the table time to load a group before testing its keys. Each query is hashed once. The normal probe sequence handles overflow. Short spans, smaller tables and tables that use tags call `contains` for each key. `fast_unordered_set` and `fast_unordered_map` have a separate implementation and do not provide this extension.

## Results

Time per lookup against `bcf7e6d`, on a Ryzen 9 9950X3D under WSL2 with GCC 15.2 and Clang 21.1.8. Up to 65,536 keys the runs cover 0%, 50% and 100% hits. With 16,777,216 keys they cover 50% hits.

| Containers | Keys | GCC | Clang |
| --- | --- | --- | --- |
| `set`, `map`, `fastset`, `fastmap` | 1 and 31 | 40% less to 12% more | 91% less to 2% more |
| | 1,024 and 65,536 | 18% less to 1% less | 27% less to 8% more |
| | 16,777,216 | 12% less to 1% less | 10% less to the same |
| `unordered_set`, half or all hits | 1 to 65,536 | 13% to 82% less | 6% to 82% less |
| `unordered_set`, all misses | 1 to 65,536 | 12% to 19% more | 1% to 16% more |
| `unordered_set`, `unordered_map` | 16,777,216 | 30% to 40% less | 5% to 42% less |

What got slower:

- `unordered_set::contains` when every key is missing, by up to 0.2 ns.
- `fastset` with 32-bit keys and GCC, by 12% with one key and 4% with 31 keys, when half of the lookups hit.
- `fastmap` with 64-bit keys, by 6% to 9% with up to 31 keys, GCC and only misses, and by 8% with 65,536 keys, Clang and only hits.

Loops where each lookup needs the key found by the one before take much less time than before in `fastset`, also when it was a separate type without iterators (`fastfast` in the results), from 1 to 16 keys with both compilers and up to 65,536 keys with GCC. **This is not a faster search.** The compiler learns that the key it found equals the one asked for, so these lookups no longer wait for each other. Programs that need something they don't know yet, such as the value in a map, gain nothing from it. The exception is `fastset` with 32-bit keys and GCC, where main already did this. About every fourth lookup in that loop asks for the same key as the one before, so we give no exact percentages.

With 65,536 keys `count_present` takes 18% to 76% less time than single lookups, and with 16,777,216 keys 67% to 78% less.

The raw timings are in [results](results). `lookups-*.csv` has every round, `original_ns` is `bcf7e6d`, and `std_ns` was not measured. `dependent.csv` has the medians for the loops above and for other lookups, and ends with a second, longer run of `fastset` with 1 and 4 keys. `small-containers-gcc.csv` has the medians of all operations on containers of 1, 4 and 16 elements. The lookup and small container files are from before the extra comparison in `find`, so the `find_dependent` rows of the latter are out of date for sets.

## What did not help

- **Joining the two comparison masks of a node with `KUNPCK`** before moving them to a general register takes fewer instructions, and a static model of the descent predicts 10% fewer cycles. Measured, it made lookups in sets of 4,096 to 65,536 64-bit keys 20 to 37% slower with GCC. The tree keeps moving each mask on its own.
- **Branching on the match first** in `contains` made random hits and misses several times slower with Clang than branching on the overflow.

## Reproduce

From the repository root, extract the headers to compare with. The harness gives them their own namespace and compiles both with the same flags into one program.

```sh
mkdir -p build-uarch/base runs/uarch
git archive bcf7e6d include | tar -xf - --strip-components=1 -C build-uarch/base
for cc in g++ clang++; do
  flags="-std=c++20 -O3 -ffast-math -march=native -mprefer-vector-width=512 -DNDEBUG"
  "$cc" $flags -Ibuild-uarch -Iinclude bench/uarch/lookup.cpp -o "build-uarch/$cc"
  for source in build-uarch/base include; do
    "$cc" $flags -I"$source" -S -masm=intel bench/uarch/asm.cpp -o "build-uarch/$cc-${source##*/}.s"
  done
  flock /tmp/stl-vibes-bench.lock python3 bench/uarch/run.py "build-uarch/$cc" --cpu 8 \
    --sizes 1 31 1024 65536 --hits 0 50 100 --rounds 10 > "runs/uarch/$cc.csv"
done
python3 bench/uarch/summary.py runs/uarch/*.csv
```

Each case looks up 65,536 random keys in a random order. Building the container, warming up and checking the answers are not timed. Both versions get the same keys and take turns in a random order that is then reversed. The summary shows the median of the paired ratios, and a ratio above one favours the new code. The batch columns compare `count_present` with single lookups in the new code.

A case is run again if other programs use more than 1.5 logical CPUs on average, the other thread of the core is busy, or the benchmark loses its CPU for too long. It gives up after eight attempts. The lock only keeps out programs that use it too.
