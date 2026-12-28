"""Runs the tool on one.cpp and two.cpp and compares its answers with the
`// expect:` comments.

    check.py <element-pointers> [compiler flags]
"""

import json
import re
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
tool, *flags = sys.argv[1:]
sources = [str(here / f) for f in ("one.cpp", "two.cpp")]


def run(files):
    r = subprocess.run([tool, "--json", f"--root={here}", *files, "--", "-std=c++20", *flags], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr)
    return r.stdout


wanted = {}
for path in [*here.glob("*.hpp"), *here.glob("*.cpp")]:
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if m := re.search(r"// expect: (\w+)", line):
            wanted[f"{path.name}:{n}"] = m[1]

output = run(sources)
got = {}
rank = ["fast", "check", "stable"]
for c in json.loads(output):
    line = c["declared"].rsplit(":", 1)[0]
    got[line] = max(got.get(line, "fast"), c["verdict"], key=rank.index)

wrong = [f"{k}: expected {wanted.get(k, 'nothing')}, got {got.get(k, 'nothing')}" for k in sorted(wanted.keys() | got.keys()) if wanted.get(k) != got.get(k)]
if output != run(sources[::-1]):
    wrong.append("The output depends on the order of the files.")
print("\n".join(wrong) or f"All {len(wanted)} answers are as expected.")
sys.exit(bool(wrong))
