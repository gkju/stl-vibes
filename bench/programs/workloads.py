"""What each program is run on. W is the work folder, T a scratch folder in memory, D and O data and outputs in W."""
import os

# How often a short program runs in one timed run, so that it takes about a third of a second.
REPEATS = {
    "symengine": {"expand2": 2, "expand6": 20, "expand7": 12, "series": 5},
    "draco": {"decode": 4},
    "bedtools": {"sort": 6, "merge": 15, "intersect": 8, "closest": 12, "cluster": 12, "jaccard": 12},
    "onednn": {"conv shapes_auto": 2, "ip shapes_1d": 2},
    "highs": {"large-int-bounds.lp": 2, "bell5.mps": 2},
}

def workloads(W, T):
    """{group: {item: command after the build directory, or (command, folder)}} for the programs whose containers are swapped."""
    D, O, S = W + "/data", W + "/out", W + "/src"
    ply, gerp = D + "/dragon_recon/dragon_vrip.ply", D + "/gerp.chr1.bed"
    bt, fst = "bedtools/bin/bedtools ", "openfst/src/bin/.libs/"
    google = " --benchmark_format=csv --benchmark_filter="
    lib = S + "/cppcheck/lib"
    return {
        "symengine": {n: f"symengine/benchmarks/{n}" for n in ("expand2", "expand6", "expand7", "symbench", "series")},
        "geos": {"coverage union": "geos/bin/perf_coverage_union" + google + "/(32768|1000000)$",
                 "grid intersection": "geos/bin/perf_grid_intersection" + google + "/(32768|1000000)$",
                 "Voronoi": "geos/bin/perf_voronoi" + google + "VoronoiFromGeom/(32768|262144)$",
                 "iterated buffer": "geos/bin/perf_iterated_buffer"},
        "openfst": {"determinise": fst + f"fstdeterminize {O}/lex.fst {T}/o",
                    "minimise": fst + f"fstminimize {O}/check/v0-g++/det.fst {T}/o",
                    "compose": fst + f"fstcompose {O}/lstar2.fst {O}/gram.fst {T}/o"},
        "draco": {"encode": f"draco/draco_encoder -i {ply} -o {T}/o",
                  "decode": f"draco/draco_decoder -i {O}/check/v0-g++/d.drc -o {T}/o.ply"},
        "assimp": {"PLY to OBJ": f"assimp/bin/assimp export {ply} {T}/o.obj -cfull",
                   "OBJ to GLB": f"assimp/bin/assimp export {O}/check/v0-g++/dragon.obj {T}/o.glb -fglb2 -cfull"},
        "bedtools": {"sort": bt + f"sort -i {gerp}", "merge": bt + f"merge -i {gerp}",
                     "intersect": bt + f"intersect -a {gerp} -b {D}/simpleRepeats.chr1.bed",
                     "closest": bt + f"closest -a {D}/refseq.sorted.bed -b {D}/aluY.sorted.bed",
                     "cluster": bt + f"cluster -i {gerp}",
                     "jaccard": bt + f"jaccard -a {gerp} -b {D}/simpleRepeats.chr1.bed"},
        "clipper2": {"complex polygons": "drv/clipper2"},
        "gmsh": {n: f"gmsh/gmsh -3 -nt 1 -v 1 -o {T}/o.msh {S}/gmsh/benchmarks/3d/{n}.geo"
                 for n in ("PHX", "vulp5", "CoilAboveACrack", "eddyblade3d-1", "lam3d_shell2_indxz")},
        "cppcheck": {"every 8th file of its lib": "cppcheck/bin/cppcheck --enable=all --inconclusive -q -j1 -Ilib "
                     "-Iexternals/simplecpp -Iexternals/tinyxml2 " + " ".join(sorted(
                         "lib/" + f for f in os.listdir(lib) if f.endswith(".cpp"))[7::8])},
        "highs": {n: f"highs/bin/highs {S}/highs/check/instances/{n} --parallel off --options_file {O}/check/hopt"
                  for n in ("large-int-bounds.lp", "bell5.mps", "gesa2.mps", "dcmulti.mps", "issue-3451.mps")},
        "learnbpe": {"learnbpe": f"fastbpe/fast learnbpe 40000 {D}/enwik8"},
        "applybpe": {"applybpe": f"fastbpe/fast applybpe {T}/o {D}/enwik8 {O}/codes40k"},
    }

def new_workloads(W, T):
    """The programs of new-programs.md: {program: {input: (command after the build directory, folder to run in, (pattern of the rate that it reports, file with it or None for stdout) or None)}}.
    BUILD/ is the program's build directory. W/data holds the inputs of the test profiles."""
    D = W + "/data"
    return {
        "stressapptest": {f"{m} MB": (f"src/stressapptest -m 1 -M {m} -s 5", "BUILD/", (r"Stats: Completed: .* ([0-9.]+)MB/s", None)) for m in (64, 256, 1024)},
        # The input files with fewer steps, since they overrule the command line, and a tenth of the usual particles
        "quicksilver": {n: (f"src/qs -n 100000 -i {D}/quicksilver/{i}.inp", "BUILD/src/", None) for n, i in (("CORAL2 P1", "Coral2_P1"), ("CORAL2 P2", "Coral2_P2"), ("CTS2", "CTS2"))},
        "tungsten": {n: (f"tungsten -t 1 --spp {spp} -r -d {T} {D}/scenes/{n}/scene.json", "BUILD/", None) for n, spp in (("hair", 1), ("non-exponential", 1), ("volumetric-caustic", 1))},
        "z3": {n: (f"build/z3 {D}/z3/{n}", "BUILD/", None) for n in ("1.smt2", "2.smt2")},
        "jpegxl": {f"{n} -q {q}": (f"tools/cjxl {o}{D}/jxl/{f} {T}/o.jxl -q {q} --num_reps 1 --num_threads 0", "BUILD/", None)
                   for n, f, o in (("JPEG", "sample-photo-6000x4000.JPG", "--lossless_jpeg=0 "), ("PNG", "sample-4.png", "")) for q in (80, 90, 100)},
        "onednn": {n: (f"tests/benchdnn/benchdnn --engine=cpu --mode=P --fix-times-per-prb=1 --{o}", "BUILD/tests/benchdnn/", None)
                   for n, o in (("conv shapes_auto", "conv --batch=inputs/conv/shapes_auto"), ("ip shapes_1d", "ip --batch=inputs/ip/shapes_1d"), ("ip shapes_3d", "ip --batch=inputs/ip/shapes_3d"))},
        "hpcg": {f"{n}^3": (f"bin/xhpcg --nx={n} --ny={n} --nz={n} --rt=5", "BUILD/bin/", (r"GFLOP/s rating of=([0-9.]+)", "HPCG-Benchmark*.txt")) for n in (32, 56, 80)},
        "tnn": {n: (f"test/TNNTest -wc 0 -ic {times} -th 1 -mt TNN -dt NAIVE -mp {W}/src/tnn/x/TNN-0.3.0/benchmark/benchmark-model/{n}.tnnproto", "BUILD/", None) for n, times in (("densenet", 1), ("squeezenet_v1.1", 10), ("shufflenet_v2", 30))},
    }
