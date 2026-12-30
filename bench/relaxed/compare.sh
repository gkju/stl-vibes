#!/bin/bash
# usage: compare.sh WORK CPU [ROWS]
# Times the types with and without iterators beside each other, in turns, and prints medians.
# If a pair is level, the type without iterators can go (see COSTS.md).
#   CXXS="g++ clang++" ROUNDS=9 TYPES="fast fastfast lazy fastwrite" FLAGS=...
set -e
here=$(cd "$(dirname "$0")" && pwd); work=$1 cpu=$2; mkdir -p "$work"
rows=${3:-tiny_map_find_1,tiny_map_find_3,tiny_map_find_8,map_find_8,map_find_missing_8,map_add_to_8,map_find_3000,map_add_to_3000,map_change_3000,neighbours_of_vertices,walk_8,walk_erase_8,hit_8,change_8,walk_3000,hit_3000,change_3000,fill_8,fill_3000}
CXXS=${CXXS:-g++ clang++}; TYPES=${TYPES:-fast fastfast lazy fastwrite}
# Aligned, because rows with the same instructions otherwise differ by up to 1.4 times from where the code lies.
FLAGS=${FLAGS:--O3 -march=native -DNDEBUG -falign-functions=64 -falign-loops=64}
for c in $CXXS; do for t in $TYPES; do
  echo "$c -std=c++20 -w $FLAGS -I$here/../../include -DTYPE=$t $here/bench.cpp -o $work/$(basename "$c")-$t"
done; done | xargs -P "${JOBS:-3}" -d '\n' -I{} sh -c '{}'
for c in $CXXS; do
  c=$(basename "$c"); : > "$work/$c.csv"
  for _ in $(seq "${ROUNDS:-9}"); do for t in $(printf '%s\n' $TYPES | shuf); do
    taskset -c "$cpu" "$work/$c-$t" "$rows" | sed "s/^/$t,/" >> "$work/$c.csv"
  done; done
  echo "## $c"
  python3 - "$work/$c.csv" $TYPES <<'PY'
import statistics, sys
times, types = {}, sys.argv[2:]
for line in open(sys.argv[1]):
    kind, row, ns = line.rstrip().split(",")
    times.setdefault(row, {}).setdefault(kind, []).append(float(ns))
pairs = [p for p in (("fast", "fastfast"), ("lazy", "fastwrite")) if p[0] in types and p[1] in types]
head = ["ns"] + types + [f"{a} / {b}" for a, b in pairs]
print("| " + " | ".join(head) + " |\n| ---" + " | --:" * (len(head) - 1) + " |")
for row, of in times.items():
    ns = {k: statistics.median(v) for k, v in of.items()}
    print("| " + " | ".join([row] + [f"{ns[t]:.2f}" if t in ns else "" for t in types] + [f"{ns[a] / ns[b]:.2f}" if a in ns and b in ns else "" for a, b in pairs]) + " |")
PY
done
