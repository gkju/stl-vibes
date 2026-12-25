# Sources and data ledger

The repository includes only the subset of upstream library code required for the experiment. No global installation is patched. [datasets.json](../datasets.json) records every external input URL, compressed byte count and SHA-256. [The data verifier](../lab/data.py) reads members by name, checks dimensions and compares two independent encodings of New York. The accompanying local cache is for reproducibility. It is ignored by Git. Preserve upstream notices and verify reuse terms before republishing data.

## Source code

- [SciPy 1.16.3](https://github.com/scipy/scipy/blob/v1.16.3/scipy/sparse/sparsetools/csr.h) from the [PyPI source distribution](https://files.pythonhosted.org/packages/source/s/scipy/scipy-1.16.3.tar.gz), SHA-256 `01e87659402762f43bd2fee13370553a17ada367d42e7487800bf2916535aecb`. Files in [vendor/scipy](../vendor/scipy) retain the [BSD notice](../vendor/scipy/LICENSE.txt). The installed [sort_indices method](https://docs.scipy.org/doc/scipy/reference/generated/scipy.sparse.csr_matrix.sort_indices.html) dispatches through [the compressed sparse module](https://github.com/scipy/scipy/blob/v1.16.3/scipy/sparse/_compressed.py).
- [Google Zopfli 1.0.3](https://github.com/google/zopfli/tree/zopfli-1.0.3/src/zopfli) from the [tag archive](https://codeload.github.com/google/zopfli/tar.gz/refs/tags/zopfli-1.0.3), SHA-256 `e955a7739f71af37ef3349c4fa141c648e8775bceb2195be07e86f8e638814bd`. Library C sources and headers are in [vendor/zopfli](../vendor/zopfli) with [Apache 2.0 terms](../vendor/zopfli/COPYING). Command-line and PNG tools are omitted.
- [Build-time source edits](../tools/patch_sources.py) are applied in a generated directory. SciPy gains a row-policy overload. Zopfli gains a cache-size parameter, optional run histogram, safe word comparisons and a lower bound on the short-tail pointer. The vendored source files remain unchanged.

## SuiteSparse

The [SuiteSparse Matrix Collection](https://sparse.tamu.edu/) provides the following Matrix Market inputs. See [Davis and Hu, The University of Florida Sparse Matrix Collection](https://doi.org/10.1145/2049662.2049663). Counts below are from the locally loaded, symmetry-expanded CSR matrices and actual computed products. Duplicate coordinates are summed during conversion. Real numeric coefficients and pattern entries are retained.

| Matrix | Use | Rows | nnz(A) | nnz(A²) |
|---|---|---:|---:|---:|
| [AG-Monien/3elt](https://sparse.tamu.edu/AG-Monien/3elt) | General matrix training | 4,720 | 27,444 | 85,858 |
| [Bai/dw2048](https://sparse.tamu.edu/Bai/dw2048) | Waveguide training | 2,048 | 10,114 | 26,154 |
| [DIMACS10/fe_4elt2](https://sparse.tamu.edu/DIMACS10/fe_4elt2) | Evaluation | 11,143 | 65,636 | 212,095 |
| [DIMACS10/cti](https://sparse.tamu.edu/DIMACS10/cti) | Evaluation | 16,840 | 96,464 | 295,182 |
| [Bai/dw8192](https://sparse.tamu.edu/Bai/dw8192) | Evaluation under two training choices | 8,192 | 41,746 | 110,650 |
| [HB/bcsstk18](https://sparse.tamu.edu/HB/bcsstk18) | Evaluation | 11,948 | 149,090 | 712,188 |
| [Schmid/thermal1](https://sparse.tamu.edu/Schmid/thermal1) | Evaluation | 82,654 | 574,458 | 1,602,342 |

The two DIMACS10 matrix entries are separate from the ninth challenge road inputs. Only the larger waveguide problem is used for testing. The alternate names dw1024 and dw4096 duplicate numerical content and are excluded.

## Shortest paths

- [Ninth DIMACS Implementation Challenge](https://www.diag.uniroma1.it/~challenge9/download.shtml), TIGER/Line US distance networks. The New York City file comes from [this pinned mirror](https://github.com/Nigamkumarsingh/DAA_LAB09_ASSIGNMENT/tree/eb9c12c8101d89857cbc84868fc6ffb2622bd8ec/data). New York and Colorado CSR arrays come from [this second pinned mirror](https://github.com/sengorajkumar/gpu_graph_algorithms/tree/8840345b327dfb27ca672f9d6491a861316c4f2a/input). NY has 264,346 nodes and 733,846 arcs. COL has 435,666 and 1,057,066. Preserve integer edge units as supplied. The New York cross-check validates the CSV interpretation. An original Colorado file was unavailable for a second content check.
- [Mapzen Terrain Tiles](https://registry.opendata.aws/terrain-tiles/) accessed 2026-12-25 through the public AWS Skadi archive. See [source attribution](https://github.com/tilezen/joerd/blob/master/docs/attribution.md). European elevations use Copernicus data and information funded by the European Union, EU-DEM layers. Austrian terrain credit goes to offene Daten Österreichs, Digitales Geländemodell Österreich. Global SRTM and GMTED2010 data courtesy of USGS. Tiles N46E007 and N47E011 each contain 3,601² signed big-endian samples. The graph is a derived four-neighbor grid with edge cost 1 + absolute elevation change. It is a computational workload, with no routing or travel-time interpretation.

## Compression

Project Gutenberg's [Alice’s Adventures in Wonderland, Lewis Carroll, ebook 11](https://www.gutenberg.org/ebooks/11) supplies two disjoint byte ranges from the cached UTF-8 edition. The full original file includes the Project Gutenberg terms. The download URL can change content over time. The verifier rejects changed bytes. Other training and evaluation inputs use different files of the pinned Zopfli source tree, a deterministic periodic string and NumPy-generated bytes.
