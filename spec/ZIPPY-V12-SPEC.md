# Zippy v1.2 (current Zippy)

Fixed by talha on 2026-12-13. v1.2 = v1.1 (`ZIPPY-V11-SPEC.md`) with its three switches always on:

- **LIT**: literal bytes leave the token alphabet and are coded bit by bit.
- **MIX**: paq-style logistic mixing: each token is coded as a class (REF, LIT, NEW, SLOT, COPY) by mixed
  binary decisions, then its payload with its own model; literal bits mix order-0..3 byte contexts.
- **NARY**: single-use rules are melted into their parent, so rules have 2..32 children.

Everything else is as in v1.1 and v1.0: implicit byte leaves, inline definitions, true Re-Pair with bit-cost
selection, last-byte context, recency queue, COPY back-references, delta filter, range coder.

**Status: FROZEN** (talha, 2026-12-13). The v1.2 stream format and encoder output are fixed. The node-list
self-loop (both variants: dictionary split with a from-scratch inner run, and the same-dictionary loop) was
measured and is NOT part of v1.2; see the self-loop section below. Reference vectors: `v12-vectors/`
(inputs, their `.zp12` files and `MANIFEST.tsv` with SHA-256); `test_v12.py` checks that they still decode and
that the encoder still produces them byte for byte. `zippy12.py` reuses `zippy11.py`, so any change to
`zippy11.py` must keep these vectors passing.

Code: `zippy12.py`, tests `test_v12.py`, default in `zippy_cli.py`.

## File layout

Byte for byte a v1.1 stream (see the docstring of `zippy11.py`) with magic `ZP12` instead of `ZP11`. The flags
byte must have LIT, MIX and NARY set (bits 3, 4, 5); LB and COPY are chosen per file by the encoder.

Known limit: MIX uses floating point (`math.log`, `math.exp`). Encoder and decoder agree on the same machine
and Python; a portable format needs the mixer in fixed point.

## Measurements (first 256 KB of each file, geometric mean of compressed / original)

| | Silesia (12) | XML (9) |
|---|---|---|
| Zippy v1.0 | 0.280 | 0.093 |
| Zippy v1.1 | 0.271 | 0.088 |
| **Zippy v1.2** | **0.263** | **0.084** |
| bzip2 -9 | 0.265 | 0.088 |
| xz -9 | 0.273 | 0.091 |
| GLZA | 0.262 | n/a |
| PPMd (7z, order 32) | 0.258 | n/a |
| paq8px -8 | 0.158 | n/a |

Full tables: `v1plus/bench_v12_vs_others_silesia.tsv`, `v1plus/bench_v12_vs_others_xml.tsv`.

## Node-list self-loop (measured, rejected)

- Split dictionary + node list re-compressed from scratch, recursively: never smaller. 256 KB Silesia 0.263 -> 0.323;
  full files <=10 MB 0.272 -> 0.332; webster 0.177 -> 0.217; mozilla 0.317 -> 0.416. The separate dictionary loses the
  inline-definition gain and the node list has no repeated pairs left.
- Same dictionary (old nodes as leaves, new rules added): 256 KB Silesia 0.2630 -> 0.2629; full files 0 change except
  nci -0.03%. Re-Pair has already used every repeated pair.
- Tables: `v1plus/bench_selfloop_*.tsv`.
