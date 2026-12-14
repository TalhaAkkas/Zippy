"""Adaptive order-0 range coder used by Zippy v1.0-v1.2 (Encoder, Decoder, Model).

This is the coder part of the research module entropy.py; the front end that wrapped the
earlier experimental formats (v0.2-v0.5) is not part of this release.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zippy

MASK64 = (1 << 64) - 1
TOP = 1 << 56

# ---------------- range coder (64-bit, carry propagation as in LZMA) ----------------
class Encoder:
    def __init__(self):
        self.low = 0; self.range = MASK64; self.cache = 0; self.pending = 1; self.out = bytearray()
    def _shift(self):
        if self.low < 0xFF << 56 or self.low > MASK64:
            carry = self.low >> 64
            c = self.cache
            while self.pending:
                self.out.append((c + carry) & 0xFF); c = 0xFF; self.pending -= 1
            self.cache = (self.low >> 56) & 0xFF
        self.pending += 1
        self.low = (self.low << 8) & MASK64
    def encode(self, cum, freq, tot):
        r = self.range // tot
        self.low += r * cum; self.range = r * freq
        while self.range < TOP:
            self.range <<= 8; self._shift()
    def bits(self, v, n):                       # n raw bits, uniform
        while n > 16:
            n -= 16; self.encode((v >> n) & 0xFFFF, 1, 1 << 16)
        if n: self.encode(v & ((1 << n) - 1), 1, 1 << n)
    def finish(self):
        for _ in range(9): self._shift()
        return bytes(self.out[1:])              # the first byte is always 0

class Decoder:
    def __init__(self, buf, pos=0):
        self.buf = buf; self.pos = pos; self.range = MASK64; self.code = 0
        for _ in range(8): self.code = (self.code << 8) | self._byte()
    def _byte(self):
        b = self.buf[self.pos] if self.pos < len(self.buf) else 0
        self.pos += 1; return b
    def target(self, tot):
        self.r = self.range // tot
        return min(self.code // self.r, tot - 1)
    def consume(self, cum, freq):
        self.code -= self.r * cum; self.range = self.r * freq
        while self.range < TOP:
            self.range <<= 8; self.code = ((self.code << 8) | self._byte()) & MASK64
    def bits(self, n):
        v = 0
        while n > 16:
            n -= 16; t = self.target(1 << 16); self.consume(t, 1); v = (v << 16) | t
        if n:
            t = self.target(1 << n); self.consume(t, 1); v = (v << n) | t
        return v

# ---------------- adaptive order-0 model over 0..n-1 (Fenwick tree) ----------------
class Model:
    INC, LIMIT = 24, 1 << 24
    def __init__(self, n):
        self.n = n; self.size = 1
        while self.size < n: self.size <<= 1
        self.f = [1] * n; self.tree = [0] * (self.size + 1); self.total = 0
        self._rebuild()
    def _rebuild(self):
        t = [0] * (self.size + 1)
        for i, v in enumerate(self.f, 1): t[i] = v
        for i in range(1, self.size + 1):
            j = i + (i & -i)
            if j <= self.size: t[j] += t[i]
        self.tree = t; self.total = sum(self.f)
    def _cum(self, s):                          # sum of f[0..s-1]
        c, i = 0, s
        while i: c += self.tree[i]; i -= i & -i
        return c
    def _add(self, s, d):
        i = s + 1
        while i <= self.size: self.tree[i] += d; i += i & -i
        self.f[s] += d; self.total += d
        if self.total > self.LIMIT:
            self.f = [(v + 1) >> 1 for v in self.f]; self._rebuild()
    def put(self, enc, s):
        enc.encode(self._cum(s), self.f[s], self.total); self._add(s, self.INC)
    def get(self, dec):
        t = dec.target(self.total)
        pos, rem, step = 0, t, self.size     # find s with cum(s) <= t < cum(s+1)
        while step:
            nxt = pos + step
            if nxt <= self.size and self.tree[nxt] <= rem: pos = nxt; rem -= self.tree[nxt]
            step >>= 1
        s = pos
        dec.consume(t - rem, self.f[s]); self._add(s, self.INC)
        return s

def put_num(enc, v):                            # any non-negative integer: 6-bit length + bits
    n = v.bit_length(); enc.bits(n, 6); enc.bits(v, n)
def get_num(dec):
    return dec.bits(dec.bits(6))

