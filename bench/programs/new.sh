#!/bin/bash
# new.sh WORK PROGRAM VERSION: builds one of the programs of new-programs.md in WORK/v<version>/<program>, from the sources in WORK/src.
#   VERSION  0 std, 2 ours, with a letter for the allocator: p pool_allocator, h huge_allocator, l local_allocator
# Every version is compiled as C++20 through tools/drop-in. KEEP names containers that stay in std.
set -eo pipefail; H=$(cd "$(dirname "$0")" && pwd); W=$(cd "$1" && pwd); n=$2; v=$3; D="python3 $H/../../tools/drop-in/drop_in.py --keep-algorithms"
case $v in 0*) D="$D --original";; esac
case $v in ?p) D="$D --allocator pool";; ?h) D="$D --allocator huge";; ?l) D="$D --allocator local";; esac
if [ $v = 0 ]; then D="$D --keep map,set"; else D="$D --unordered ${KEEP:+--keep $KEEP}"; fi
M="-march=x86-64-v3 -w"; B=$W/v$v/$n; J=${J:-8}; export CC=gcc CXX=g++ CMAKE_POLICY_VERSION_MINIMUM=3.5 XDG_CACHE_HOME=$W/cache
rm -rf $B; mkdir -p $B; S=$(ls -d $W/src/$n/x/*/ | head -1); S=${S%/}; [ -d "$S" ] || S=$W/src/$n/x
cm(){ local t=$1; shift; CFLAGS="$M $XC" CXXFLAGS="$M $X" $D cmake -G Ninja -S $S -B $B -DCMAKE_BUILD_TYPE=Release "$@"; [ -z "$FIRST" ] || $D cmake --build $B --target $FIRST; $D cmake --build $B -j$J --target $t; }
case $n in
  quicksilver) cp -r $S/. $B; cd $B/src; sed -i '/^ROCM_ROOT\|^CXX = \|^CXXFLAGS = \|^CPPFLAGS = \|^LDFLAGS = /d' Makefile;
    $D make -j$J CXX=g++ CXXFLAGS="-std=c++11 -O3 $M -include cstdint" CPPFLAGS= LDFLAGS=;;
  bullet) cm AppBenchmarks -DUSE_GRAPHICAL_BENCHMARK=OFF -DUSE_GLUT=OFF -DBUILD_EXTRAS=OFF;;
  z3) cp -r $S/. $B; cd $B; CXXFLAGS="$M -Wno-template-body" $D env PYTHON=/usr/bin/python3 ./configure; cd build; $D make -j$J z3;;
  stressapptest) cp -r $S/. $B; cd $B; CXXFLAGS="-O3 $M -include cstdint" $D ./configure; $D make -j$J;;
  jpegxl) FIRST=pnglibconf_h; X="-I$B/third_party/libpng"; cm cjxl -DBUILD_TESTING=OFF -DJPEGXL_ENABLE_BENCHMARK=OFF -DJPEGXL_ENABLE_EXAMPLES=OFF -DJPEGXL_ENABLE_MANPAGES=OFF -DJPEGXL_ENABLE_DOXYGEN=OFF -DJPEGXL_BUNDLE_LIBPNG=ON -DJPEGXL_ENABLE_OPENEXR=OFF -DJPEGXL_ENABLE_SJPEG=OFF;;
  onednn) cm benchdnn -DDNNL_CPU_RUNTIME=SEQ -DDNNL_ARCH_OPT_FLAGS= -DDNNL_BUILD_EXAMPLES=OFF;;
  hpcg) cp -r $S/. $B; cd $B; sed -i "s|^CXX .*|CXX = g++|; s|^CXXFLAGS .*|CXXFLAGS = \$(HPCG_DEFS) -fomit-frame-pointer -O3 -funroll-loops $M|" setup/Make.Linux_Serial; $D make -j$J arch=Linux_Serial;;
  tnn) X="-include cstdint"; cm TNNTest -DTNN_TEST_ENABLE=ON -DTNN_CPU_ENABLE=ON -DTNN_X86_ENABLE=OFF -DTNN_BENCHMARK_MODE=ON -DTNN_OPENMP_ENABLE=OFF -DTNN_OPENCL_ENABLE=OFF;;
  palabos) S=$S/examples/benchmarks/cavity3d; echo "add_compile_options(${M// /;};-Wno-template-body)" > $W/v$v/$n.cmake; cm cavity3d -DENABLE_MPI=OFF -DCMAKE_PROJECT_INCLUDE=$W/v$v/$n.cmake; mv $B/../cavity3d $B/;; # it sets its own flags
  *) echo "unknown program $n"; exit 2;;
esac
