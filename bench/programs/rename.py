#!/usr/bin/env python3
"""Rename std containers and std::sort to swap_::, so that swap.hpp decides what they are.

    rename.py ROOT PATH... [--using] [--multi]

Works on the C++ files at ROOT/PATH. With --using it also renames the bare names, for programs that
say "using namespace std". With --multi it renames multimap and multiset too.
"""
import pathlib, re, sys

SUFFIXES = {".h", ".hpp", ".cc", ".cpp", ".cxx", ".inl", ".hh"}
KINDS = "unordered_map|unordered_set|map|set" + ("|multimap|multiset" if "--multi" in sys.argv else "")

def renamed(text, bare):
    text = re.sub(rf"(?<!:)\bstd::({KINDS})(?=\s*<)", r"swap_::\1", text)
    text = re.sub(r"(?<!:)\bstd::sort(?=\s*\()", "swap_::sort", text)
    text = re.sub(rf"\busing std::({KINDS}|sort);", r"using swap_::\1;", text)
    if not bare: return text
    lines = text.split("\n")
    for i, line in enumerate(lines):
        if line.lstrip().startswith(("#include", "//")): continue
        line = re.sub(r"(?<![\w:.>])sort(?=\s*\([^)]*(begin|\.))", "swap_::sort", line)
        lines[i] = re.sub(rf"(?<![\w:.>])({KINDS})(?=<)", r"swap_::\1", line)
    return "\n".join(lines)

def rename(root, paths, bare):
    for path in paths:
        path = pathlib.Path(root, path)
        for f in [path] if path.is_file() else path.rglob("*"):
            if f.suffix not in SUFFIXES or not f.is_file(): continue
            old = f.read_bytes().decode("latin-1")
            new = renamed(old, bare)
            if new != old: f.write_bytes(new.encode("latin-1"))

if __name__ == "__main__":
    names = [a for a in sys.argv[1:] if not a.startswith("--")]
    rename(names[0], names[1:], "--using" in sys.argv)
