# Zippy

Zippy is a grammar-based lossless compressor. It builds a Re-Pair grammar (straight-line program) of the input,
writes each rule **inline at its first use** instead of in a separate dictionary, and codes the resulting token
stream with **one adaptive arithmetic model whose alphabet grows** as rules are defined. A byte delta filter is
chosen automatically for numeric data.

This repository holds the reference implementations, format specifications, benchmark scripts and raw results
for the paper:

> M. T. Büyükakkaşlar, "Zippy: A Compact Re-Pair Grammar Format with Random Access and No Stored Index,"
> submitted to *IEEE Access*, 2026.

## Versions

| Version | Magic | Content | Spec |
|---|---|---|---|
| **v1.0** | `ZP10` | Re-Pair + inline definitions + growing-alphabet order-0 coder + delta filter (subject of the paper) | [spec/ZIPPY-V10-SPEC.md](spec/ZIPPY-V10-SPEC.md) |
| v1.1 | `ZP11` | v1.0 + last-byte context blend, recency queue, cost-based Re-Pair, long copies | [spec/ZIPPY-V11-SPEC.md](spec/ZIPPY-V11-SPEC.md) |
| v1.2 | `ZP12` | v1.1 + bitwise literals, logistic mixing, n-ary rules (paper's extension section) | [spec/ZIPPY-V12-SPEC.md](spec/ZIPPY-V12-SPEC.md) |

All three formats are frozen. The Python and C++ codecs produce byte-identical streams.

## Layout

```
python/   reference codec (zippy10.py, zippy11.py, zippy12.py), CLI, tests, frozen v1.2 test vectors
cpp/      C++17 codecs (zippy10, zippy12) and the encoding ablation tool (ablate)
spec/     format specifications
bench/    benchmark scripts (whole-file corpora, v1.2 runs, random access / search studies in bench/niche)
results/  raw TSV results; results/paper/ = the data behind every table of the paper
```

## Quick start

```sh
# Python (3.8+, no dependencies)
cd python
python3 test_v10.py && python3 test_v12.py
python3 zippy_cli.py c input.txt input.zpy        # v1.2 by default; -v 10 for v1.0
python3 zippy_cli.py d input.zpy restored.txt

# C++ (g++ or clang++, C++17)
cd cpp
make            # builds zippy10, zippy12, ablate
make test       # checks C++ == Python on test inputs
python3 fuzz_cpp10.py 20000   # mutation fuzzing: both v1.0 decoders must agree, never crash or hang
./zippy10 c -m 2 -s sample input.txt input.zp10   # paper's default v1.0 preset
./zippy10 d input.zp10 restored.txt
./zippy12 c -v 12 input.txt input.zp12
./zippy12 d input.zp12 restored.txt
```

`zippy12` must be built with `-ffp-contract=off` (the Makefile does this) and without `-ffast-math`,
because the v1.2 mixer uses IEEE double arithmetic and must match bit for bit.

## Reproducing the results

Corpora: Silesia (github.com/MiloszKrajewski/SilesiaCorpus), Canterbury and Large Canterbury
(corpus.canterbury.ac.nz), enwik8 (mattmahoney.net/dc), Pizza&Chili repetitive collection (pizzachili.dcc.uchile.cl).

- `bench/bench_speed.py CORPUS_DIR OUT.tsv`: size, time and peak memory for Zippy and 11 other tools, round-trip checked.
- `bench/bench_ext.py`: sizes for LZW, PPMd, MR-RePair, paq8px and others.
- `bench/glza_options.sh`: GLZA with its transforms disabled one by one.
- `bench/v12/`: full-Silesia runs of v1.1/v1.2 and the LIT/MIX/NARY ablation (set `WORK` and `SILESIA`).
- `bench/niche/`: random access (`ra2.cpp`), date queries and text search on the grammar (`search/`).

Scripts expect the binaries in `~/work/cpp` and corpora in `~/data/...`; adjust the paths at the top of each script.
External tools used for comparison: izflare/RePair and MR-RePair, craignm/sequitur, GLZA, paq8px v218,
gzip, zstd, brotli, xz, bzip2, p7zip.

## Citation

Software DOI: [10.5281/zenodo.25191871](https://doi.org/10.5281/zenodo.25191871). See [CITATION.cff](CITATION.cff). Please cite the paper once it is published.

## License

MIT, see [LICENSE](LICENSE).
