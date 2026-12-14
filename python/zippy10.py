"""Zippy v1.0 (standard Zippy, fixed by talha 2026-12-12). Spec: ZIPPY-V10-SPEC.md.
(Called "v0.1+" while it was an experiment.) Same idea as v0.1: implicit byte leaves 0..255, binary branch
nodes, a node list. What v1.0 fixes on top:

  1. Builder: true Re-Pair (always the single most frequent pair, priority queue).
  2. Inline definitions: no separate branch section. The first time a branch appears in the node list
     (or inside another branch), the stream holds  NEW <left> <right>  in its place. The decoder gives
     the branch the next free ID at that moment. Later uses are plain IDs.
  3. One adaptive order-0 arithmetic model over {NEW, 256 bytes, branches defined so far}.
  4. Delta filter: before the tree is built each byte may be replaced by its difference from the byte
     1, 2 or 4 positions earlier. The encoder tries off/1/2/4 and keeps the smallest.

Container:  'ZP10' | kind (0 stored, 1 + stride otherwise: 1, 2, 3, 5) | varint orig_len |
            [kind > 0: varint B | range-coded tokens]
compress(data, min_count=None, delta="auto") -> bytes ; decompress(buf) -> bytes
min_count None = try 2,3,4,6 and keep the smallest. delta: "auto", or 0 / 1 / 2 / 4 to force.
"""
import sys, os, heapq, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import entropy, zippy
MAGIC = b"ZP10"

def repair(data, min_count=3):
    n = len(data); sym = list(data)
    nxt = list(range(1, n + 1)); prv = list(range(-1, n - 1))
    occ = collections.defaultdict(set)
    for i in range(n - 1): occ[(sym[i], sym[i + 1])].add(i)
    heap = [(-len(s), p) for p, s in occ.items() if len(s) >= min_count]
    heapq.heapify(heap); rules = []; nid = 256
    while heap:
        negc, pair = heapq.heappop(heap)
        s = occ.get(pair); c = len(s) if s else 0
        if c != -negc:
            if c >= min_count: heapq.heappush(heap, (-c, pair))
            continue
        a, b = pair; touched = set(); done = []
        for i in sorted(s):                       # find the real, non-overlapping occurrences first
            if sym[i] != a: continue
            j = nxt[i]
            if j >= n or sym[j] != b: continue
            if done and nxt[done[-1]] == i and a == b: continue
            done.append(i)
        if len(done) < 2:                         # e.g. runs like aaa counted twice
            del occ[pair]; continue
        for i in done:
            j = nxt[i]; p = prv[i]; q = nxt[j]
            if p >= 0: pp = (sym[p], a); occ[pp].discard(p); touched.add(pp)
            if q < n: qq = (b, sym[q]); occ[qq].discard(j); touched.add(qq)
            sym[i] = nid; sym[j] = -1; nxt[i] = q
            if q < n: prv[q] = i
            if p >= 0: pp = (sym[p], nid); occ[pp].add(p); touched.add(pp)
            if q < n: qq = (nid, sym[q]); occ[qq].add(i); touched.add(qq)
        occ.pop(pair, None); rules.append(pair); nid += 1
        for t in touched:
            if t in occ and len(occ[t]) >= min_count: heapq.heappush(heap, (-len(occ[t]), t))
    seq = []; i = 0
    while i < n: seq.append(sym[i]); i = nxt[i]
    return rules, seq

def inline_tokens(rules, seq):
    """Token stream: 0 = NEW, 1..256 = byte+1, 257+k = k-th defined branch."""
    newid = {}; out = []
    for s0 in seq:
        stack = [s0]
        while stack:
            s = stack.pop()
            if s < 256: out.append(s + 1)
            elif s in newid: out.append(newid[s])
            else:
                newid[s] = 257 + len(newid); out.append(0)
                a, b = rules[s - 256]; stack.append(b); stack.append(a)
    return out, len(newid)

class GrowModel(entropy.Model):
    def __init__(self, nrules):
        super().__init__(257 + nrules)
        self.f = [1] * 257 + [0] * nrules; self._rebuild()

def _encode(tokens, nrules):
    enc = entropy.Encoder(); m = GrowModel(nrules); k = 257
    for t in tokens:
        m.put(enc, t)
        if t == 0: m._add(k, m.INC); k += 1
    return enc.finish()

def _delta(d, s): return bytes((d[i] - (d[i - s] if i >= s else 0)) & 255 for i in range(len(d)))
def _undelta(d, s):
    o = bytearray(d)
    for i in range(s, len(o)): o[i] = (o[i] + o[i - s]) & 255
    return bytes(o)

def compress(data, min_count=None, delta="auto", builder="repair"):
    """delta: 0 = off, 1/2/4 = stride, "auto" = try off,1,2,4 (with min_count 3) and keep the smallest,
    then tune min_count for the winner. The chosen stride is stored in the kind byte (1 + stride)."""
    if delta == "auto":
        best = min((0, 1, 2, 4), key=lambda s: (len(compress(data, 3, s, builder)), s))
        return compress(data, min_count, best, builder)
    best = None
    src = _delta(data, delta) if delta else data
    for mc in ([min_count] if min_count else [2, 3, 4, 6]):
        if builder == "repair": rules, seq = repair(src, mc)
        else: rules, seq = zippy.build_branches(list(src), 256)      # old v0.1 builder (min count fixed at 3)
        toks, B = inline_tokens(rules, seq)
        body = bytearray(); zippy.put_varint(body, B); body += _encode(toks, B)
        if best is None or len(body) < len(best): best = body
        if builder != "repair": break
    out = bytearray(MAGIC); 
    if len(best) >= len(data):
        out.append(0); zippy.put_varint(out, len(data)); return bytes(out) + data
    out.append(1 + delta); zippy.put_varint(out, len(data))
    return bytes(out + best)

def _varint(buf, pos):                       # LEB128, at most 10 bytes, value < 2^64 (as in the C++ decoder)
    v = shift = 0
    while True:
        if pos >= len(buf) or shift > 63: raise ValueError("bad varint")
        b = buf[pos]; pos += 1; v |= (b & 0x7F) << shift; shift += 7
        if not b & 0x80:
            if v >> 64: raise ValueError("bad varint")
            return v, pos

def decompress(buf, max_out=None):          # max_out: caller's output limit (reject longer files)
    if len(buf) < 6 or buf[:4] != MAGIC: raise ValueError("bad magic")
    kind = buf[4]; n, pos = _varint(buf, 5)
    if max_out is not None and n > max_out: raise ValueError("output limit exceeded")
    if kind not in (0, 1, 2, 3, 5): raise ValueError("bad kind")
    if kind == 0:
        if len(buf) - pos < n: raise ValueError("truncated")
        return bytes(buf[pos:pos + n])
    B, pos = _varint(buf, pos)
    if B > 1 << 31 or B > max(n - 1, 0): raise ValueError("bad B")   # n bytes need at most n - 1 binary rules
    dec = entropy.Decoder(buf, pos); m = GrowModel(B); k = 257
    ex = [None] + [bytes([i]) for i in range(256)] + [None] * B
    out = bytearray(); stack = []
    while len(out) < n:
        t = m.get(dec)
        if dec.pos > len(buf): raise ValueError("stream ends early")   # a valid stream never reads past its end
        if t == 0:
            assert k < 257 + B, "more NEW tokens than B"
            m._add(k, m.INC); stack.append([k, None]); k += 1; continue
        assert ex[t] is not None, "reference to an undefined branch"
        while True:
            if not stack: out += ex[t]; break
            fr = stack[-1]
            if fr[1] is None: fr[1] = t; break
            stack.pop(); ex[fr[0]] = ex[fr[1]] + ex[t]; t = fr[0]
            if len(ex[t]) > n - len(out): raise ValueError("output too long")   # every rule's expansion is part of the output
    assert len(out) == n and not stack
    out = bytes(out)
    return _undelta(out, kind - 1) if kind > 1 else out


# ---- benchmark helper, not part of v1.0: v0.1+E (old v0.1 file + entropy.py) with the same delta filter in front: 1 stride byte + entropy stream
def compress_v01e(data, delta="auto"):
    if delta == "auto":
        if len(data) <= 65536: return min((compress_v01e(data, s) for s in (0, 1, 2, 4)), key=len)
        delta = stride_of(compress(data, 3, "auto"))      # large input: reuse the stride v1.0 picked (old builder is slow)
    return bytes([delta]) + entropy.compress(_delta(data, delta) if delta else data, "v1")
def decompress_v01e(buf):
    d = entropy.decompress(buf[1:]); return _undelta(d, buf[0]) if buf[0] else d
def stride_of(z): return max(0, z[4] - 1)

if __name__ == "__main__":
    for p in sys.argv[1:]:
        d = open(p, "rb").read(); z = compress(d); assert decompress(z) == d
        print(p, len(d), len(z), "%.4f" % (len(z) / max(1, len(d))), "stride", stride_of(z))
