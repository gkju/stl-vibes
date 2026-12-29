"""Compiles many small programs into a few executables, because reading the
headers takes most of the time, and runs each one by itself."""

import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from os import cpu_count
from pathlib import Path


def outputs(folder, programs, compiler, flags):
    """What each program prints, or how it failed. A program is a name, a file and
    a function in it that takes no arguments."""
    folder.mkdir(parents=True, exist_ok=True)
    parts = [programs[i:i + 15] for i in range(0, len(programs), 15)]

    def build(numbered):
        number, part = numbered
        main = folder / f"main{number}.cpp"
        main.write_text("".join(f'#include "{file}"\n' for _, file, _ in part) + "#include <cstdlib>\nint main(int, char** a) {\n    switch (std::atoi(a[1])) {\n"
                        + "".join(f"    case {i}: {call}(); break;\n" for i, (_, _, call) in enumerate(part)) + "    }\n}\n", encoding="utf-8")
        program = main.with_suffix("")
        r = subprocess.run([compiler, "-std=c++20", "-O0", "-w", "-g1", "-fsanitize=address", "-fno-omit-frame-pointer", *flags, str(main), "-o", str(program)], capture_output=True, text=True)
        if r.returncode:
            errors = [x for x in r.stderr.splitlines() if "error" in x]
            return {name: f"{main} does not compile: {errors[:3]}" for name, _, _ in part}
        return {name: run(program, i) for i, (name, _, _) in enumerate(part)}

    def run(program, i):
        try:
            r = subprocess.run([program, str(i)], capture_output=True, text=True, timeout=60)
        except subprocess.TimeoutExpired:
            return "failed: takes too long"
        report = re.search(r"SUMMARY.*", r.stderr)
        return r.stdout if r.returncode == 0 else f"failed: {report[0] if report else r.stderr[-200:] or r.returncode}"

    result = {}
    with ThreadPoolExecutor(cpu_count()) as pool:
        for some in pool.map(build, enumerate(parts)):
            result.update(some)
    return result
