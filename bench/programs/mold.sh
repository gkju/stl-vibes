#!/bin/bash
# mold.sh WORK build|time [OUT.csv ROUNDS CPU]: mold 2.40.4 with std (0), with our sets and maps through the drop-in tool (2), and also with our
# search in MergeableSection::get_fragment (3), a call of std::ranges that tools/pointers would switch.
# It links itself with debug information on one thread, like in the study of the branch blind-study. WORK/src/mold-2.40.4 is the unpacked source.
set -eo pipefail; H=$(cd "$(dirname "$0")" && pwd); W=$(cd "$1" && pwd); S=$W/src/mold-2.40.4; M="-march=x86-64-v3 -w -g"; export CC=gcc CXX=g++ XDG_CACHE_HOME=$W/cache
case $2 in
  build) for v in ${VERSIONS:-0 2 3}; do [ $v = 0 ] && D= || D="python3 $H/../../tools/drop-in/drop_in.py --unordered"; B=$W/v$v; rm -rf $B; I=$S
      [ $v != 3 ] || { I=$W/src/ours; rm -rf $I; cp -r $S $I; sed -i "s/auto it = ranges::upper_bound(frag_offsets, offset);/auto it = vibes::ranges::upper_bound(frag_offsets, offset);/; 0,/^#include </s//#include <vibes\/algorithm.hpp>\n#include </" $I/src/mold.h; M="$M -I$H/../../include"; }
      CFLAGS=$M CXXFLAGS=$M $D cmake -G Ninja -S $I -B $B -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF > $B.log 2>&1; $D cmake --build $B -j${J:-8} --target mold >> $B.log 2>&1; done
    cd $W/v0; c=$(ninja -t commands mold | tail -1 | sed 's/^: && //; s/ && :$//'); eval "$c -###" 2>&1 | grep collect2 | tail -1 | python3 -c '
import shlex,sys; a=shlex.split(sys.stdin.read())[1:]; out=[]; i=0
while i < len(a):
    if a[i] in ("-plugin", "-o"): i += 2; continue
    if not a[i].startswith("-plugin-opt"): out.append(a[i])
    i += 1
print(" ".join(shlex.quote(x) for x in out))' > $W/link;;
  time) out=$(realpath -m $3); rounds=$4; cpu=$5; [ -e $out ] || echo "version,round,seconds,user,system,peak_kb,faults,bad,busy" > $out; T=$(mktemp -d /dev/shm/mold.XXXX); trap "rm -r $T" EXIT; cd $W/v0
    for r in $(seq $rounds); do for x in $(shuf -e std again ours search std-thp); do v=0; [[ $x = ours* ]] && v=2; [ $x != search ] || v=3; g=; [[ $x = *thp ]] && g=glibc.malloc.hugetlb=1
      echo "$x,$r,$(GLIBC_TUNABLES=$g MIMALLOC_ALLOW_LARGE_OS_PAGES=0 $W/../tools/launch $cpu ${N:-5} $T/o $W/v$v/mold --no-threads --no-fork @$W/link -o $T/out | tr ' ' ,)" >> $out; done; done;;
esac
