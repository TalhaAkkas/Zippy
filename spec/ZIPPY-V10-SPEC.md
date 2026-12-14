# Zippy v1.0 (standard Zippy)

> **Note (2026-12-13):** v1.1 and v1.2 (`ZIPPY-V11-SPEC.md`, `ZIPPY-V12-SPEC.md`) build on this format; v1.2 is the default in `zippy_cli.py`. v1.0 files stay valid and readable.

Fixed by talha on 2026-12-12. v1.0 is the format that was called "v0.1+" during the experiments, with the
delta filter built in. It keeps the v0.1 idea (the 256 byte values are built-in leaves, every other node is a
branch with exactly two children, the file is a list of nodes) and changes how that tree is written.
Earlier versions (v0.1-v0.5, Zippy B+) are kept only as benchmarks.

Code: `zippy10.py` (compress / decompress), tests `test_v10.py`, command line `zippy_cli.py` (default).
Benchmarks: `v1plus/bench_delta.py` and the TSV files in `v1plus/`.

## 1. File layout

```
offset  field
0       magic      "ZP10" (4 bytes)
4       kind       1 byte:  0 = stored
                            1 = coded, delta filter off
                            2 = coded, delta stride 1
                            3 = coded, delta stride 2
                            5 = coded, delta stride 4      (kind = 1 + stride; other values are invalid)
5       orig_len   varint (LEB128: 7 bits per byte, high bit = more bytes follow)
-- kind 0: orig_len raw bytes follow, end of file --
        B          varint, number of branches defined in the stream
        tokens     range-coded token stream (section 3), to the end of the file
```

There is no branch section, no node count and no end marker. The decoder stops when it has produced
`orig_len` bytes.

## 2. Nodes and the token stream

- **Leaves**: the 256 byte values. Never stored.
- **Branch**: two children, each a leaf or an earlier-defined branch. A branch stands for "left's bytes
  followed by right's bytes".
- **Token alphabet** (model indices): `0` = NEW, `1..256` = leaf for byte value `index - 1`,
  `257 + k` = the k-th branch defined in the stream (k = 0..B-1).

The stream is the node list, read left to right. Where a branch is used for the **first time**, in the node
list or inside another branch, the stream holds its definition instead of its ID:

```
NEW <left> <right>
```

`<left>` and `<right>` are again one node each: a leaf, a branch ID, or a nested `NEW ...`. The branch gets
its number **when NEW is read** (before its children), so numbers follow the order of the NEW tokens. Every
later use is the plain ID. A branch can only name branches whose NEW came earlier, so there are no cycles.

Example, input `abababab`. The tree: X = (a, b), Y = (X, X), node list = [Y, Y]. The stream is

```
NEW NEW 'a' 'b' 258 257
```

The first NEW opens Y and gives it index 257. Its left child is the second NEW, which opens X with index 258
and reads its two children `a` and `b`. Y's right child is the plain ID 258. That completes Y, the first
entry of the node list. The second entry is the plain ID 257. Here B = 2.

### Decoding

```
stack = []                      # open definitions: [branch index, left child or none]
repeat until orig_len bytes are out:
    t = next token
    if t is NEW:  give the next branch index k to this definition, push [k, none], continue
    loop:
        if stack is empty:  output expand(t); break
        top = last of stack
        if top has no left child:  top.left = t; break
        pop top; expand(top.k) = expand(top.left) + expand(t); t = top.k     # definition complete
```

A decoder must reject: a file shorter than 6 bytes, a bad magic or kind, a varint longer than 10 bytes or
with a value of 2^64 or more, a stored file with fewer than `orig_len` bytes after the header, an ID whose
definition is not complete yet (this includes a branch whose NEW is still open), more than B NEW tokens, output
longer than `orig_len`, and a stream that still has open definitions when `orig_len` bytes are out. Bytes left
after the last token are ignored. A stream that needs a byte beyond the end of the file is rejected (the
encoder's 8-byte flush means a valid stream never does). B must satisfy B <= max(orig_len - 1, 0): orig_len
bytes leave room for at most orig_len - 1 binary rules, and every rule's expansion is part of the output. Decoding ends after at most `orig_len + B` tokens, because every token except
NEW outputs at least one byte.

## 3. Entropy coding

One adaptive order-0 model over the `257 + B` token indices, coded with a range coder (`entropy.py`).

**Model.** A frequency per index. Start: `1` for indices 0..256, `0` for every branch. After each coded
token add `24` to its frequency. Right after a NEW token is coded, also add `24` to the frequency of the
branch it defines, so a branch can be coded from that moment on and costs nothing before it exists.
Whenever the total passes `2^24` (checked after every single addition), replace every frequency `f` by
`(f + 1) >> 1`. A token is coded with cumulative frequency = sum of the frequencies of all lower indices.

**Range coder.** 64-bit `low`, `range` starts at `2^64 - 1`. To code (cum, freq, total):
`r = range / total` (integer), `low += r * cum`, `range = r * freq`; while `range < 2^56`: shift out the top
byte of `low` (with carry propagation, as in LZMA) and `range <<= 8`. At the end 9 bytes are shifted out;
the very first output byte is always 0 and is dropped. The decoder reads 8 bytes to start (a valid file always has them). To decode: `r = range / total`, `v = min(code / r, total - 1)`, the token is the
index t with cum(t) <= v < cum(t) + f(t), then `code -= r * cum(t)`, `range = r * f(t)` and the same
renormalisation, shifting the next byte into `code`.

## 4. Delta filter

With stride `s` (1, 2 or 4) the encoder first replaces every byte by its difference from the byte `s`
positions earlier, mod 256 (the first `s` bytes are kept), and builds the tree on the result:

```
encode:  y[i] = (x[i] - x[i-s]) mod 256      (i >= s),   y[i] = x[i]  (i < s)
decode:  x[i] = (y[i] + x[i-s]) mod 256      in increasing i
```

This helps data made of numeric samples (16-bit images pick stride 2). On text it hurts, so the choice is
per file and stored in the kind byte.

## 5. Reference encoder (not part of the format)

Any encoder that writes a valid stream is a v1.0 encoder. `zippy10.py` does this:

1. **Tree**: true Re-Pair. Repeatedly take the single most frequent adjacent pair of nodes (priority queue),
   make it a branch, replace every occurrence. Stop when no pair occurs at least `min_count` times.
2. **min_count**: try 2, 3, 4 and 6, keep the smallest output.
3. **Delta**: try off, 1, 2, 4 (with min_count 3), keep the smallest, then do step 2 for the winner.
4. **Stored**: if the coded body is not smaller than the input, write kind 0.

## 6. Measurements

Ratio = compressed / original, geometric mean, first 256 KB of each file. All Zippy sizes are real files
that decode back to the input.

| | Silesia (12 files) | XML (9 files) |
|---|---|---|
| v0.1 (bit-packed) | 0.403 | 0.153 |
| v0.1 + entropy coding | 0.352 | 0.142 |
| **v1.0** | **0.280** | **0.093** |
| v1.0 with the delta filter forced off | 0.290 | 0.093 |
| gzip -9 | 0.327 | 0.109 |
| xz -9 | 0.275 | 0.091 |
| bzip2 -9 | 0.265 | 0.088 |

The delta filter is chosen for `mr` and `x-ray` (stride 2) and stays off for every other test file.
v1.0 is still behind gzip on `mozilla` (0.476 vs 0.460) and `samba` (0.669 vs 0.622).

## 7. Known limits

- The reference code is a Python prototype: whole file in memory, no block mode, no checksum.
- Small files pay about 9 bytes for the range coder flush.
- The model description in section 3 must be followed exactly; encoder and decoder that differ in one
  addition produce different streams.
- Implementation limits (allowed, not part of the format): a decoder may reject files whose `orig_len` or B
  exceeds what it supports. The reference C++ decoder rejects B > 2^31 and never reserves more than 64 MiB of
  output ahead of the decoded data, so a forged `orig_len` cannot exhaust memory. Both reference decoders
  accept a caller output limit (`decompress(buf, max_out)`, C++ CLI `zippy10 d -l BYTES`) and reject a file
  whose `orig_len` exceeds it before decoding. The paper's Appendix A
  restates these rules in normative form.
