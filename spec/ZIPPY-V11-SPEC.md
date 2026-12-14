# Zippy v1.1

> **Note (2026-12-13):** v1.2 (`ZIPPY-V12-SPEC.md`) = v1.1 with the three switches of section 3 always on. It is now the default.

Named by talha on 2026-12-13. v1.1 is v1.0 (`ZIPPY-V10-SPEC.md`) plus four mechanisms taken from stronger
compressors. During the experiment it was briefly called "v0.9". v1.0 files stay valid; `zippy_cli.py` now
writes v1.1 by default and reads both.

Code: `zippy11.py` (the file's docstring is the exact layout). Benchmarks: `v1plus/bench_v11_mechanisms.py`
(the four mechanisms one by one) and `v1plus/bench_v11.py` (the three experiment switches below).

## 1. What v1.1 adds to v1.0

| Mechanism | Taken from | What it does |
|---|---|---|
| LB, last-byte context | PPM, LZMA, brotli, GLZA | Each symbol is coded with a blend of the v1.0 order-0 model and a model chosen by the last byte produced so far: `p(s) = (c_ctx[s] + a*p0(s)) / (T_ctx + a)`, `a = 4 * (distinct symbols in that context + 1)`. The encoder tries LB on and off. |
| Q, recency queue | GLZA, LZMA rep-distances | The 16 most recently used branches. A branch in the queue is coded as its slot (16 extra symbols). Used = referenced or just completed. |
| COST, bit-cost rule selection | GLZA, LZMA optimal parsing | Re-Pair takes the pair with the largest estimated saving `(c-1)*(cost(a)+cost(b)-cost(new)) - 4` bits (`cost(x) = log2(N / count(x))`), and stops when nothing saves bits. Replaces the min-count search. |
| COPY, back-references | LZ77, xz, brotli | Repeats of at least 32 bytes become `COPY(distance, length)` before Re-Pair. Distance and length: bit-length bucket (adaptive model) + raw bits. The encoder tries with and without. |

## 2. File layout

```
'ZP11' | kind (0 stored, else 1 + delta stride, as in v1.0) | varint orig_len |
flags (bit0 LB, bit1 Q, bit2 COPY, bit3 LIT, bit4 MIX, bit5 NARY) | alpha (4) | varint B |
[COPY: varint Lmin] | range-coded stream
```

Symbols (MIX off): `0` NEW, `1..256` bytes, `257` COPY, `258..273` queue slots, `274 + k` branch k.
Everything else (inline definitions, numbering at NEW, delta filter, range coder) is as in v1.0.

## 3. Experiment switches on top of v1.1 (off by default)

| Switch | Idea | How |
|---|---|---|
| LIT | Separate literal coder | Bytes leave the token alphabet: one LIT symbol, then 8 bits coded with an adaptive bit model whose context is the previous byte (LZMA's literal coder). |
| MIX | Model mixing (paq style) | Each token is first coded as a class (REF, LIT, NEW, SLOT, COPY) by binary decisions; each decision's probability is a logistic mix of 4 contexts (last two classes, last byte, definition depth and fill, depth). Then the payload uses its own model. With LIT the literal bits are a logistic mix of order-0..3 byte contexts. Floating point: a real format would need fixed point. |
| NARY | Multi-child rules | A rule used only once is melted into its parent (or into the node list), so rules get 2..32 children and fewer NEW tokens. NEW is followed by the child count. |

## 4. Measurements

Ratio = compressed / original, geometric mean, first 256 KB of each file; every Zippy size decodes back.

| | Silesia (12) | XML (9) |
|---|---|---|
| v1.0 | 0.280 | 0.093 |
| v1.1 | 0.271 | 0.088 |
| v1.1 + LIT | 0.274 | 0.087 |
| v1.1 + MIX | 0.266 | 0.086 |
| v1.1 + NARY | 0.269 | 0.086 |
| **v1.1 + all three** | **0.263** | **0.084** |
| bzip2 -9 | 0.265 | 0.088 |
| xz -9 | 0.275 | 0.091 |

v1.1 mechanisms one at a time (Silesia / XML): LB 0.274 / 0.090, Q 0.277 / 0.090, COST 0.279 / 0.094,
COPY 0.280 / 0.093. COPY gains nothing at 256 KB and 0.5-1% on 2 MB slices (`v1plus/bench_v11_copy_2mb.tsv`).
