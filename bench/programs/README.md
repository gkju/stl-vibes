# Whole-program timings

Small single-threaded programs that use the library the way an application would. Each source is compiled once per library through [swap.hpp](swap.hpp), so only the algorithms change. Inputs are generated, and every variant must print the same output.

| Library | Meaning |
| --- | --- |
| `std` | libstdc++, auto-vectorised at the flags below |
| `loop` | The [plain loops](../loops.hpp), also auto-vectorised, where one exists |
| `vibes` | `vibes` algorithms on `std::vector` |
| `vibes+vector` | `vibes` algorithms on `vibes::vector` |

## Results

GCC 15.2.0 and Clang 21.1.8, `-std=c++20 -O3 -march=native -mprefer-vector-width=512`, Ryzen 9 9950X3D under WSL2. Each number is a ratio of median process times over 13 runs, so above 1 means `vibes` was faster. The share is the part of the `std` run spent inside the replaced calls. [results.csv](results.csv) has times, spread and 95% intervals.

| Program | What it does | Share, GCC / Clang | Over `std`, GCC / Clang | Over `loop`, GCC / Clang |
| --- | --- | ---: | ---: | ---: |
| `column` | Filter a column, aggregate the survivors | 73% / 76% | 2.60× / 2.49× | 2.10× / 2.04× |
| `prim` | Dense minimum spanning tree | 87% / 72% | 5.20× / 2.14× | 1.02× / 1.50× |
| `cg` | Conjugate gradient in `double` | 76% / 77% | 0.98× / 1.44× | 0.99× / 1.43× |
| `logscan` | Split and total log lines | 16% / 14% | 1.03× / 0.99× | 1.57× / 1.45× |
| `sieve` | Prime sieve | 5% / 4% | 1.02× / 1.00× | 1.02× / 1.00× |
| `dedupe` | Sort, unique, rank | 1% / 1% | 1.01× / 1.01× | 1.01× / 1.01× |
| `lz` | LZ77 match finder | 20% / 19% | 0.99× / 0.99× | 1.04× / 1.01× |
| `bfs` | Graph search | 0% / 1% | 1.01× / 0.99× | 1.06× / 0.96× |

- **`prim` over `std` with GCC is mostly GCC's scalar `std::min_element`.** The plain loop gets nearly all of the gain.
- **`cg` with Clang is not a library gain.** Clang fuses the multiply-add in `std::inner_product`, which lengthens the dependency chain. With `-ffp-contract=off` both take the same time. The results differ after about ten digits, so the program prints nine.
- **A plain loop is slower than `std` in `logscan`** because `std::find` on bytes calls `memchr`.
- `sieve`, `dedupe`, `lz` and `bfs` spend their time in marking, sorting, hash chains and random access.

These timings predate the current `min_element` kernel. Timed again with it, `prim` ran 1.17× as fast as with the plain loop on GCC and 1.68× on Clang.

## Reproduce

```sh
mkdir -p out/in out/bin
g++ -O2 -std=c++20 gen.cpp -o out/bin/gen && out/bin/gen out/in
for p in sieve logscan column dedupe lz prim cg bfs; do for c in g++ clang++; do for i in 0 1 2 3; do
  flags="-std=c++20 -O3 -march=native -mprefer-vector-width=512 -I../../include -DIMPL=$i"
  $c $flags $p.cpp -o out/bin/$p.$c.$i
  $c $flags -DALG_PROFILE $p.cpp -o out/bin/$p.$c.$i.prof
done; done; done
python3 measure.py --bin out/bin --reps 13 --cpu 12 sieve logscan:out/in/log.txt \
  column:out/in/column.bin dedupe:out/in/ids.bin lz:out/in/text.txt prim cg bfs
```

[measure.py](measure.py) times whole processes on one pinned CPU, runs the libraries back to back in random order, and repeats any run that had to share its CPU. Choose a CPU that no other benchmark is pinned to. WSL2 hides which cores have the larger L3: a pointer chase gave the same latency on every guest CPU tried, so these results carry no core-group assignment.

The shares come from a separate build that reads the timestamp counter around each call. They are approximate for programs with very many short calls, such as `logscan` and `lz`.
