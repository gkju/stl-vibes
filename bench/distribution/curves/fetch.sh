#!/bin/sh
# Downloads the published structures into $1, and makes ALEX compile as C++20.
set -e
get() { git clone -q "https://github.com/$2" "$1" && git -C "$1" checkout -q "$3"; }
mkdir -p "$1" && cd "$1"
get alex microsoft/ALEX 4370da6
get lipp Jiacheng-WU/lipp fe6ca49
get pgm gvinciguerra/PGM-index c6fcf3d
sed -i -E 's/typename Alloc::template rebind<([^;{}]*)>::other/typename std::allocator_traits<Alloc>::template rebind_alloc<\1>/' alex/src/core/alex*.h
sed -i -E 's/(data|model)_node_allocator\(\)\.destroy\(([^;]*)\);/std::destroy_at(\2);/' alex/src/core/alex.h
