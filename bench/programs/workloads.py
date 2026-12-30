"""What each program is run on. W is the work folder, T a scratch folder in memory, D and O data and outputs in W."""
import os

# How often a short program runs in one timed run, so that it takes about a third of a second.
REPEATS = {
    "symengine": {"expand2": 2, "expand6": 20, "expand7": 12, "series": 5},
    "draco": {"decode": 4},
    "bedtools": {"sort": 6, "merge": 15, "intersect": 8, "closest": 12, "cluster": 12, "jaccard": 12},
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
