# Changes without an answer

`writes.cpp` times the same containers, and `fastbuffer` for `vibes::fastbufferset` and `vibes::fastbuffermap`, on changes whose answer nobody needs. Build it like `bench.cpp` in the [README](README.md), with `writes.cpp` in its place, and run it with `python3 bench/ordered/writes.py gcc=./build-writes --out results.csv`. In `results/writes.csv` the rows for maps with Clang were measured before `fastfastset` began to move keys with vector instructions, and all others after. In `results/writes-latency.csv` only the rows for `std`, `fastfast`, `fastwrite` and `fastbuffer` with a million `u32` keys are from after it. In `results/write-heavy.csv`, which comes from `bench.cpp`, that holds for `std`, `fast`, `fastfast` and `fastwrite` with GCC, except `fast` with 16 million keys.

- `only_insert` fills an empty set and asks for its size at the end. `insert` wants an answer each time.
- `only_change` adds and removes random keys. In rows such as `10%_contains`, some of the calls are lookups, calls of `size()`, or walks over about 10 keys. **The names overstate their share**, because each change was counted once and made two calls. For 1, 10, 50 and 90% it was really 0.5, 5.3, 33 and 82%. See the [corrections](../CORRECTIONS.md).
- `contains_hit_waiting` starts with a full buffer and `contains_hit` with an empty one.
- `--latency` times each call by itself five times and keeps its fastest time, so interrupts don't count. The clock's own time is subtracted, and its steps are 10 ns.
