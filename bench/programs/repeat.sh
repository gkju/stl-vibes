#!/bin/bash
# repeat.sh WORK LIBRARY STEP...: the 11 projects with std and with stl-vibes, on any x86-64 Linux with AVX-512 or AVX2.
#   WORK     an empty folder with about 10 GB free
#   LIBRARY  the folder "include" of an stl-vibes checkout (the published numbers: commit 61e7db0)
#   STEP     fetch, build, inputs, check, time, or nothing for all of them in this order. Steps go on where they stopped.
# MARCH is the processor to build for (native, or znver5 for the published flags), J the number of compilers, CPU the core to time on, ROUNDS the rounds.
# Needs g++ 15 (CXX picks another), cmake, ninja, make, git, curl, rsync, python3, and the packages libgmp-dev zlib1g-dev liblzma-dev libbenchmark-dev.
set -o pipefail; H=$(cd "$(dirname "$0")" && pwd); W=$(mkdir -p "$1" && cd "$1" && pwd) || exit 1; L=$(cd "$2" && pwd) || exit 1; shift 2
CXX=${CXX:-g++}; CC=${CC:-gcc}; J=${J:-$(nproc)}; C="-O3 -march=${MARCH:-native} -DNDEBUG"; S=$W/src; D=$W/data; O=$W/out; STD=$W/build/v0-g++; export PYTHONDONTWRITEBYTECODE=1
mkdir -p $W/{src,swap,data,dl,dep,out/check,build/checks}; cd $W || exit 1; [ $# -gt 0 ] || set -- fetch build inputs check time
get(){ [ -s dl/$2 ] || { curl -fsSL --retry 3 -o dl/$2.part "$1" && mv dl/$2.part dl/$2; } || echo "FAIL $1"; }

fetch(){ local n url commit p # renames the containers, then applies the other changes
  while read -r n url commit _; do [ $url = - ] || [ -d src/$n ] || { git init -q src/$n.part && git -C src/$n.part fetch -q --depth 1 $url $commit && git -C src/$n.part checkout -q FETCH_HEAD && mv src/$n.part src/$n || echo "FAIL $n"; }; done < $H/projects.txt
  get https://www.openfst.org/twiki/pub/FST/FstDownload/openfst-1.8.4.tar.gz openfst.tar.gz; get https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz bzip2.tar.gz
  get http://mattmahoney.net/dc/enwik8.zip enwik8.zip; get http://graphics.stanford.edu/pub/3Dscanrep/dragon/dragon_recon.tar.gz dragon.tar.gz
  get https://raw.githubusercontent.com/cmusphinx/cmudict/master/cmudict.dict cmudict.dict
  [ -d src/openfst-1.8.4 ] || tar xzf dl/openfst.tar.gz -C src; [ -d dep/bzip2-1.0.8 ] || tar xzf dl/bzip2.tar.gz -C dep; [ -d data/dragon_recon ] || tar xzf dl/dragon.tar.gz -C data
  [ -f data/enwik8 ] || python3 -I -c 'import zipfile; zipfile.ZipFile("dl/enwik8.zip").extract("enwik8", "data")'; cp dl/cmudict.dict data/
  while read -r n url commit p; do [ -e swap/$n.ok ] || { rsync -a --delete --exclude=/.git src/$n/ swap/$n/ && python3 $H/rename.py swap/$n $p && { [ $n != bedtools ] || sed -i 's/\r$//' swap/bedtools/src/utils/NewChromsweep/CloseSweep.cpp swap/bedtools/src/utils/RecordOutputMgr/RecordOutputMgr.cpp; } &&
    { [ ! -e $H/patches/$n.patch ] || patch -s -d swap/$n -p1 < $H/patches/$n.patch; } && touch swap/$n.ok; } || echo "FAIL patch $n"; done < $H/projects.txt; }

cm(){ local n=$1 tg=$2; shift 2; cmake -G Ninja -S swap/$n -B $B/$n -DCMAKE_C_COMPILER=$CC -DCMAKE_CXX_COMPILER=$CXX -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_FLAGS="$F" -DCMAKE_C_FLAGS="$C -w" "$@" && cmake --build $B/$n -j$J --target $tg; }
one(){ # program, version: 0 is std, 2 ours, 0nc and 6nc the same for Gmsh, whose mesh depends on fused multiply-add and on the order of std's hash tables
  # A letter at the end picks the allocator of the containers: p pool_allocator, h huge_allocator, l local_allocator (swap.hpp).
  local a=0; case $2 in *p) a=1;; *h) a=2;; *l) a=3;; esac
  B=$W/build/v$2-g++; mkdir -p $B; F="$C -w -DSWAP=${2:0:1} -DSWAP_ALLOC=$a -I$L -include $H/swap.hpp"; [ $1 = gmsh ] && F="$F -ffp-contract=off"
  case $1 in
    draco) cm draco "draco_encoder draco_decoder";;
    geos) cm geos "perf_coverage_union perf_grid_intersection perf_iterated_buffer perf_voronoi geos_c" -DBUILD_BENCHMARKS=ON -DBUILD_SHARED_LIBS=OFF -DBUILD_GEOSOP=OFF;;
    gmsh) cm gmsh gmsh -DENABLE_FLTK=0 -DENABLE_OCC=0 -DENABLE_OPENMP=0 -DENABLE_BUILD_LIB=0;;
    assimp) cm assimp assimp_cmd -DASSIMP_BUILD_ASSIMP_TOOLS=ON -DASSIMP_BUILD_TESTS=OFF -DASSIMP_WARNINGS_AS_ERRORS=OFF -DBUILD_SHARED_LIBS=OFF;;
    symengine) cm symengine "expand2 expand6 expand7 symbench series" -DBUILD_TESTS=OFF -DBUILD_BENCHMARKS=ON;;
    highs) cm highs highs-bin -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF -DZLIB=OFF;;
    cppcheck) cm cppcheck cppcheck -DUSE_MATCHCOMPILER=Auto;;
    fastbpe) mkdir -p $B/fastbpe && $CXX -std=gnu++20 -pthread $F swap/fastbpe/fastBPE/main.cc -Iswap/fastbpe/fastBPE -o $B/fastbpe/fast;;
    clipper2) mkdir -p $B/drv && $CXX -std=gnu++20 $F -Iswap/clipper2/CPP/Clipper2Lib/include $H/inputs/clipper2.cpp swap/clipper2/CPP/Clipper2Lib/src/*.cpp -o $B/drv/clipper2;;
    openfst) mkdir -p $B/openfst && cd $B/openfst && { [ -f Makefile ] || $W/swap/openfst-1.8.4/configure CC=$CC CXX=$CXX CFLAGS="$C -w" CXXFLAGS="-std=gnu++20 $F" --enable-shared --disable-static > /dev/null; } && make -j$J;;
    bedtools) make -s -C dep/bzip2-1.0.8 libbz2.a CC=$CC && mkdir -p $B/bedtools && rsync -a swap/bedtools/ $B/bedtools/ && cd $B/bedtools && make -j$J CC=$CC CXX=$CXX CPPFLAGS="-I$W/dep/bzip2-1.0.8" CXXFLAGS="$F" CFLAGS="$C -w" LDFLAGS="-L$W/dep/bzip2-1.0.8";;
  esac; }
build(){ # PROGRAMS and VERSIONS pick some, such as VERSIONS="0 0p 2 2p"
  local n v vs s; for n in ${PROGRAMS:-draco geos assimp symengine highs cppcheck fastbpe clipper2 openfst bedtools gmsh}; do vs=${VERSIONS:-0 2}; [ $n = gmsh ] && vs=$(echo $vs | sed -E 's/\b2/6/g; s/\b([06])/\1nc/g'); for v in $vs; do [ -e build/$n-$v.ok ] && continue
  s=$SECONDS; (one $n $v) > build/$n-$v.log 2>&1 && touch build/$n-$v.ok && echo "built $n $v in $((SECONDS - s)) s" || echo "FAIL $n $v, see $W/build/$n-$v.log"; done; done; }

fst(){ local b=$1 t=$2; shift 2; LD_LIBRARY_PATH=$b/openfst/src/lib/.libs:$b/openfst/src/script/.libs $b/openfst/src/bin/.libs/$t "$@"; }
inputs(){ # Made with the std builds only. The BED files are bedtools' own.
  local bt=$STD/bedtools/bin/bedtools f; echo "threads = 1" > out/check/hopt
  for f in aluY.chr1 gerp.chr1 refseq.chr1.exons simpleRepeats.chr1; do [ -s data/$f.bed ] || gunzip -c src/bedtools/data/$f.bed.gz > data/$f.bed || echo "FAIL $f.bed"; done
  $bt sort -i data/aluY.chr1.bed > data/aluY.sorted.bed; $bt sort -i data/refseq.chr1.exons.bed > data/refseq.sorted.bed
  python3 -I $H/inputs/lex.py data/cmudict.dict out > /dev/null; python3 -I $H/inputs/gram.py data/cmudict.dict data/enwik8 out > /dev/null
  fst $STD fstcompile out/lex.txt out/lex.fst; fst $STD fstclosure out/lex.fst | fst $STD fstarcsort --sort_type=olabel - out/lstar2.fst; fst $STD fstcompile out/gram.txt | fst $STD fstarcsort --sort_type=ilabel - out/gram.fst
  [ -s out/codes40k ] || $STD/fastbpe/fast learnbpe 40000 data/enwik8 > out/codes40k 2> /dev/null; outputs 0; }

outputs(){ # version: what each program writes, into out/check/v<version>-g++
  local v=$1 b=$W/build/v$1-g++ o=$O/check/v$1-g++ g=$W/build/v6nc${1:1}-g++ x=$W/build/checks/$1 bt m; [ ${v:0:1} != 0 ] || g=$W/build/v0nc${1:1}-g++; bt=$b/bedtools/bin/bedtools; mkdir -p $o
  local sa=0; case $v in *p) sa=1;; *h) sa=2;; *l) sa=3;; esac
  $b/draco/draco_encoder -i $D/dragon_recon/dragon_vrip.ply -o $o/d.drc > /dev/null; $b/draco/draco_decoder -i $o/d.drc -o $o/d.ply > /dev/null
  $b/assimp/bin/assimp export $D/dragon_recon/dragon_vrip.ply $o/dragon.obj -cfull > /dev/null; $b/assimp/bin/assimp export $o/dragon.obj $o/dragon.glb -fglb2 -cfull > /dev/null
  (cd data; $bt sort -i gerp.chr1.bed > $o/sort; $bt merge -i gerp.chr1.bed > $o/merge; $bt intersect -a gerp.chr1.bed -b simpleRepeats.chr1.bed > $o/intersect; $bt closest -a refseq.sorted.bed -b aluY.sorted.bed > $o/closest; $bt cluster -i gerp.chr1.bed > $o/cluster; $bt jaccard -a gerp.chr1.bed -b simpleRepeats.chr1.bed > $o/jaccard)
  fst $b fstdeterminize out/lex.fst $o/det.fst; fst $b fstminimize $o/det.fst $o/min.fst; fst $b fstcompose out/lstar2.fst out/gram.fst $o/LG.fst; $b/drv/clipper2 > $o/clipper2.txt 2> /dev/null
  $CXX -O2 -I$b/geos/capi -Iswap/geos/include -I$b/geos/include $H/inputs/geos.cpp $b/geos/lib/libgeos_c.a $b/geos/lib/libgeos.a -o $x-geos && $x-geos > $o/geos.txt
  $CXX -std=gnu++20 -O2 -w -DSWAP=${v:0:1} -DSWAP_ALLOC=$sa -I$L -include $H/swap.hpp -Iswap/symengine -I$b/symengine -Iswap/symengine/symengine/utilities/teuchos -I$b/symengine/symengine/utilities/teuchos $H/inputs/sym.cpp $b/symengine/symengine/libsymengine.a -lgmp -o $x-sym && $x-sym > $o/sym.txt
  (cd src/cppcheck; ls lib/*.cpp | awk 'NR % 8 == 0' | xargs $b/cppcheck/bin/cppcheck --enable=all --inconclusive -q -j1 -Ilib -Iexternals/simplecpp -Iexternals/tinyxml2 > $o/cppcheck.txt 2>&1)
  for m in PHX vulp5 CoilAboveACrack eddyblade3d-1 lam3d_shell2_indxz; do $g/gmsh/gmsh -3 -nt 1 -v 1 -o $o/$m.msh src/gmsh/benchmarks/3d/$m.geo > /dev/null 2>&1; done
  for m in large-int-bounds.lp bell5.mps gesa2.mps dcmulti.mps issue-3451.mps; do $b/highs/bin/highs src/highs/check/instances/$m --parallel off --options_file out/check/hopt --solution_file $o/$m.sol > /dev/null; done
  $b/fastbpe/fast applybpe $o/applied data/enwik8 out/codes40k > /dev/null 2>&1; }
check(){ # learnbpe is left out: it breaks ties in the order of its hash tables, so with another table some of its 40,000 pairs come in another order.
  # VERSIONS picks others than 2, and FILES some of the outputs
  local v files=${FILES:-$(ls out/check/v0-g++)}; for v in ${VERSIONS:-2}; do outputs $v
  python3 $H/same_output.py out/check/v0-g++ out/check/v$v-g++ $files && echo "$v: all $(echo $files | wc -w) outputs are the same as with std"; done; }
time_(){ python3 $H/compare.py $W ${CPU:-2} ${ROUNDS:-7} $W/times.csv; }
for s; do case $s in time) time_;; fetch|build|inputs|check) $s;; *) echo "no step $s"; exit 1;; esac; done
