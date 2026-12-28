# Changes without an answer

`writes.cpp` times the same containers, and `fastbuffer` for `vibes::fastbufferset` and `vibes::fastbuffermap`, on changes whose answer nobody needs. Build it like `bench.cpp` in the [README](README.md), with `writes.cpp` in its place, and run it with `python3 bench/ordered/writes.py gcc=./build-writes --out results.csv`. In `results/writes.csv` the rows for GCC and `u32` were measured after `fastfastset` began to move keys with vector instructions, and all others before.

- `only_insert` fills an empty set and asks for its size at the end. `insert` wants an answer each time.
- `only_change` adds and removes random keys. In rows such as `10%_contains`, that share of the calls are lookups, calls of `size()`, or walks over about 10 keys.
- `contains_hit_waiting` starts with a full buffer and `contains_hit` with an empty one.
- `--latency` times each call by itself five times and keeps its fastest time, so interrupts don't count. The clock's own time is subtracted, and its steps are 10 ns.
