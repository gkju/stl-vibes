"""Build-only edits to pinned upstream sources. Fail closed on drift."""
from pathlib import Path
import sys

vendor = Path(__file__).resolve().parents[1] / "vendor"
out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)


def replace_once(s, before, after):
    if s.count(before) != 1:
        raise ValueError(f"source mismatch for {before!r}")
    return s.replace(before, after)


# Keep the original API and compile a second, policy-parameterized overload.
# Both loops, including the std::sort fallback, come from the same SciPy file.
csr = (vendor / "scipy/csr.h").read_text()
start = csr.index("template<class I, class T>\nvoid csr_sort_indices")
end = csr.index("\n}", start) + 2
body = csr[start:end]
hooked = replace_once(body, "class T>", "class T, class Policy>")
hooked = replace_once(hooked, "T Ax[])", "T Ax[], Policy& policy)")
marker = "I row_end   = Ap[i+1];"
hooked = replace_once(hooked, marker, marker + """
        if (row_start == row_end ||
            policy(row_end - row_start, Aj + row_start, Ax + row_start)) continue;""")
csr = csr[:end] + "\n\n// vibes-stl row policy\n" + hooked + csr[end:]
# This standalone target instantiates only int/double, without NumPy's
# generated extern declarations and Python module initialization.
csr = replace_once(csr, "SPTOOLS_FOR_EACH_INDEX_DATA_TYPE_COMBINATION(SPTOOLS_CSR_EXTERN_TEMPLATE)", "")
(out / "sparse").mkdir(exist_ok=True)
(out / "sparse/csr.h").write_text(csr)

# Build isolated Zopfli variants. Its header is included via quotes, so make
# generated copies of the complete small source directory to bind the right util.h.
for f in (vendor / "zopfli").iterdir():
    if f.suffix not in (".h", ".c"):
        continue
    text = f.read_text(encoding="utf-8")
    if f.name == "util.h":
        text = replace_once(text, "#define ZOPFLI_CACHE_LENGTH 8",
                            "// vibes-stl cache experiment\n#define ZOPFLI_CACHE_LENGTH V_SLOTS")
    if f.name == "lz77.c":
        # Upstream casts byte pointers to possibly unaligned word pointers.
        # Keep identical loop bounds and a defined comparison for all capacities.
        text = "/* vibes-stl portability edits in GetMatch */\n#include <string.h>\n" + text
        text = replace_once(text, "*((size_t*)scan) == *((size_t*)match)",
                            "memcmp(scan, match, 8) == 0")
        text = replace_once(text, "*((unsigned int*)scan) == *((unsigned int*)match)",
                            "memcmp(scan, match, 4) == 0")
        text = replace_once(text, "arrayend_safe = arrayend - 8;",
                            "arrayend_safe = limit >= 8 ? arrayend - 8 : array + pos;")
    if f.name == "cache.c":
        mark = "if (length < 3) return;\n  for (i = 3;"
        text = replace_once(text, mark, """if (length < 3) return;
#ifdef V_TRACE
  /* vibes-stl. Count required distance runs BEFORE truncation. */
  {
    extern void v_record_runs(unsigned n);
    unsigned runs = 1;
    for (i = 3; i < length; ++i) runs += (sublen[i] != sublen[i+1]);
    v_record_runs(runs);
  }
#endif
  for (i = 3;""")
    (out / f.name).write_text(text, encoding="utf-8")
