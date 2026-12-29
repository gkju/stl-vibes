#!/bin/bash
# Runs a test in Intel's emulator, whose folder is $SDE. The emulator sometimes hangs, or
# gives up on a program with threads because both got the same memory. Only then, the test
# runs again. The machines with AVX-512 show if a hang is our own.
case "$1" in *_scalar) exec "$@" ;; esac # Runs on any machine.
out=$(mktemp) err=$(mktemp)
trap 'rm -f "$out" "$err"' EXIT
# The program asks the system for memory less often this way: one heap that never shrinks, and threads reuse stacks.
export GLIBC_TUNABLES=glibc.malloc.arena_max=1:glibc.malloc.mmap_max=0:glibc.malloc.trim_threshold=4294967296:glibc.pthread.stack_cache_size=1073741824
# All hangs so far were with the address sanitizer, which stops the program to look for leaks
# when it ends. The machines with AVX-512 still look for leaks.
export ASAN_OPTIONS=detect_leaks=0
for try in 1 2 3; do
  timeout -k 10 500 "$SDE/sde64" -icx -- "$@" >"$out" 2>"$err"
  code=$?
  if [ $code = 124 ] || [ $code = 137 ]; then why="hung"
  elif [ $code != 0 ] && grep -q "overlapping with existing Pin mapping" "$out" "$err"; then why="gave up"
  else break; fi
  echo "::warning::The emulator $why in try $try of $(basename "$1")" >>"$RUNNER_TEMP/emulator.log"
done
cat "$out"
cat "$err" >&2
exit $code
