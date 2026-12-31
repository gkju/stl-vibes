#!/bin/bash
# new.sh WORK PROGRAM VERSION: builds one of the programs of new-programs.md in WORK/v<version>/<program>, from the sources in WORK/src.
#   VERSION  0 std, 2 ours, with a letter for the allocator: p pool_allocator, h huge_allocator, l local_allocator
# Every version is compiled as C++20 through tools/drop-in. KEEP names containers that stay in std.
set -eo pipefail; H=$(cd "$(dirname "$0")" && pwd); W=$(cd "$1" && pwd); n=$2; v=$3; D="python3 $H/../../tools/drop-in/drop_in.py --keep-algorithms"
case $v in 0*) D="$D --original";; esac
case $v in ?p) D="$D --allocator pool";; ?h) D="$D --allocator huge";; ?l) D="$D --allocator local";; esac
if [ $v = 0 ]; then D="$D --keep map,set"; else D="$D --unordered ${KEEP:+--keep $KEEP}"; fi
M="-march=x86-64-v3 -w"; B=$W/v$v/$n; J=${J:-8}; export CC=gcc CXX=g++ CMAKE_POLICY_VERSION_MINIMUM=3.5 XDG_CACHE_HOME=$W/cache
rm -rf $B; mkdir -p $B; S=$(echo $W/src/$n/x/*); [ -d "$S" ] || S=$W/src/$n/x
cm(){ local t=$1; shift; CFLAGS="$M" CXXFLAGS="$M" $D cmake -G Ninja -S $S -B $B -DCMAKE_BUILD_TYPE=Release "$@"; $D cmake --build $B -j$J --target $t; }
case $n in
  quicksilver) cp -r $S/. $B; cd $B/src; sed -i '/^ROCM_ROOT\|^CXX = \|^CXXFLAGS = \|^CPPFLAGS = \|^LDFLAGS = /d' Makefile; for f in EnergySpectrum.hh MC_Cell_State.hh; do sed -i '0,/#include/s//#include <cstdint>\n#include/' $f; done; sed -i '0,/#include/s//#include <cstdint>\n#include/' *.hh
    $D make -j$J CXX=g++ CXXFLAGS="-std=c++11 -O3 $M" CPPFLAGS= LDFLAGS=;;
  bullet) cm AppBenchmarks -DUSE_GRAPHICAL_BENCHMARK=OFF -DUSE_GLUT=OFF -DBUILD_EXTRAS=OFF;;
  tungsten) cm tungsten;;
  z3) cp -r $S/. $B; cd $B; CXXFLAGS="$M" $D env PYTHON=/usr/bin/python3 ./configure; cd build; $D make -j$J z3;;
  *) echo "unknown program $n"; exit 2;;
esac
