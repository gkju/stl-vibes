"""Replays containers on every structure and writes ns a call.

run.py REPLAY ROUNDS OUT.csv [NAME=TRACE:SITE ...]

Without recordings it uses made-up keys. The structures and inputs take turns in random
order. A structure that can't take an input, gives up or needs more than 15 seconds is
written down once a round with that word in place of a time."""
import csv, random, subprocess, sys

MADE = [f"made:{m}" for m in ("uniform:0:0", "uniform:50:0", "uniform:70:0", "uniform:90:0", "uniform:0:80", "uniform:70:80", "bell:70:0", "bell:0:80", "clustered:70:0", "clustered:0:80", "dense:0:80")]
TYPES = "std vibes fast std_hash fast_hash uniform quantiles dense pieces remembered recent filtered alex lipp pgm art roaring".split()
replay, rounds, out, *given = sys.argv[1:]
inputs = [(n, *t.rsplit(":", 1)) for n, t in (g.split("=", 1) for g in given)] or [(m[5:], m, "0") for m in MADE]
jobs, given_up = [(i, t) for i in inputs for t in TYPES], {}
with open(out, "w", newline="") as f:
    w = csv.writer(f, lineterminator="\n")
    w.writerow(["input", "type", "ns", "hits", "round"])
    for n in range(int(rounds)):
        random.shuffle(jobs)
        for i, t in jobs:
            if (i, t) not in given_up:
                try:
                    o = subprocess.run([replay, i[1], i[2], t], capture_output=True, text=True, timeout=15).stdout.split()
                except subprocess.TimeoutExpired:
                    o = ["slow"]
                if len(o) == 2:
                    w.writerow([i[0], t, *o, n])
                    continue
                given_up[i, t] = (o or ["crash"])[0]
            w.writerow([i[0], t, given_up[i, t], "", n])
