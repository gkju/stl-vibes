"""Keep the public API smoke tests in sync with api.csv."""
import csv
from pathlib import Path
import re

tests = Path(__file__).resolve().parent
expected = {"classic": set(), "ranges": set(), "policy": set(), "ranges23": set()}
with (tests.parents[1] / "conformance/api.csv").open(newline="", encoding="utf-8") as source:
    for row in csv.DictReader(source):
        if (row["header"] not in {"algorithm", "numeric"} or row["kind"] != "function"
                or row["since"] not in {"98", "11", "14", "17", "20", "23"} or row["removed_in"]):
            continue
        name = row["name"]
        if row["since"] == "23" and name.startswith("ranges::") and name.count("::") == 1:
            expected["ranges23"].add(name.split("::")[-1])
        elif "::" not in name:
            expected["classic"].add(name)
            if row["parallel_since"] in {"17", "20"}:
                expected["policy"].add(name)
        elif name.startswith("ranges::") and name.count("::") == 1:
            expected["ranges"].add(name.split("::")[-1])

source = (tests / "coverage.cpp").read_text(encoding="utf-8")
calls = re.findall(r"^\s+(\w+)\((\w+),", source, re.MULTILINE)
groups = {
    "classic": {"CLASSIC", "BOTH", "SCHEDULED", "ALL"},
    "ranges": {"RANGE", "BOTH", "ALL"},
    "policy": {"POLICY", "SCHEDULED", "ALL"},
    "ranges23": set(),
}
errors = []
for kind, macros in groups.items():
    tested = {name for macro, name in calls if macro in macros}
    if kind == "policy":
        tested.update(re.findall(r"CHECK\(vibes::(\w+)\(std::execution::", source))
    if kind == "ranges23":
        newer = (tests / "newer.cpp").read_text(encoding="utf-8")
        tested.update(re.findall(r"vibes::ranges::(\w+)\(", newer))
    for label, names in (("missing", expected[kind] - tested), ("extra", tested - expected[kind])):
        if names:
            errors.append(f"{kind} {label} {', '.join(sorted(names))}")
    print(f"{kind} {len(tested & expected[kind])}/{len(expected[kind])}")
if errors:
    raise SystemExit("\n".join(errors))
