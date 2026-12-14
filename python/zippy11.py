"""Zippy v1.1 (talha, 2026-12-13). v1.1 is what was briefly called "v0.9": v1.0 plus four mechanisms,
all on by default. v1.0 is unchanged. On top of v1.1 there are three EXPERIMENT switches (off by default).

v1.1 mechanisms (default on):
  LB    last-byte context: every symbol is coded with a blend of an order-0 model and a model chosen by the
        last byte produced so far: p(s) = (c_ctx[s] + a*p0(s)) / (T_ctx + a), a = alpha*(distinct in ctx + 1),
        alpha = 4. The encoder tries LB on and off.
  Q     recency queue: the 16 most recently used branches; a branch in the queue is coded as its slot.
  COST  bit-cost rule selection: Re-Pair takes the pair with the largest estimated bit saving
        (c-1)*(cost(a)+cost(b)-cost(new)) - cost(NEW) and stops when nothing saves bits.
  COPY  back-references: repeats of >= 32 bytes become COPY(distance, length) before Re-Pair; the encoder
        tries with and without.
Experiment switches (default off):
  LIT   literal bytes leave the token alphabet: one LIT symbol, then the byte is coded bit by bit with an
        adaptive model whose context is the previous byte (like LZMA's literal coder); a new context starts
        from the order-0 bit probability.
  MIX   model mixing (paq style): each token is first coded as a class (REF, LIT, NEW, SLOT, COPY) by binary
        decisions whose probability is a logistic mix of several contexts (previous classes, last byte,
        definition depth). Then the class payload is coded with its own model. With LIT, the literal bits
        are also a logistic mix of order-0..3 byte contexts.
  NARY  multi-child rules: a rule used only once is melted into its parent (or into the node list), so rules
        get 2..32 children and fewer NEW tokens. NEW is followed by the child count.

Layout: 'ZP11' | kind (0 stored, else 1 + delta stride) | varint orig_len |
        flags (bit0 LB, 1 Q, 2 COPY, 3 LIT, 4 MIX, 5 NARY) | alpha | varint B | [COPY: varint Lmin] | stream
Token symbols (without MIX): 0 NEW, 1..256 bytes (with LIT only 1 = LIT), 257 COPY, 258..273 queue slots,
274 + k branch k. Note: MIX uses floating point (math.log/exp); a real format would need fixed point.
"""
import sys, os, heapq, collections, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import entropy, zippy, zippy10

MAGIC = b"ZP11"
NEW, COPY, QBASE, Q = 0, 257, 258, 16
BASE = QBASE + Q
F_LB, F_Q, F_COPY, F_LIT, F_MIX, F_NARY = 1, 2, 4, 8, 16, 32
BARRIER = 1 << 40
NEWTAG = 1 << 20
MAXLEN = 32
C_REF, C_LIT, C_NEW, C_SLOT, C_COPY = range(5)
LR_CLASS, LR_LIT, LIM_CLASS, LIM_LIT = 0.005, 0.005, 60, 30

# ---------------- COST: Re-Pair by estimated bit saving ----------------
def repair_cost(seq0, new_bits=4.0):
    n = len(seq0); sym = list(seq0)
    nxt = list(range(1, n + 1)); prv = list(range(-1, n - 1))
    occ = collections.defaultdict(set)
    for i in range(n - 1): occ[(sym[i], sym[i + 1])].add(i)
    cnt = collections.Counter(sym); N = n; lg = math.log2
    def score(p, c):
        if c < 2: return -1.0
        a, b = p
        return (c - 1) * (lg(N / max(1, cnt[a])) + lg(N / max(1, cnt[b])) - lg(N / (c - 1))) - new_bits
    heap = []
    for p, s in occ.items():
        if len(s) >= 2:
            sc = score(p, len(s))
            if sc > 0: heap.append((-sc, p))
    heapq.heapify(heap); rules = []; nid = 256
    while heap:
        _, pair = heapq.heappop(heap)
        s = occ.get(pair); c = len(s) if s else 0
        sc = score(pair, c)
        if sc <= 0: continue
        if heap and sc < -heap[0][0] - 1e-9:
            heapq.heappush(heap, (-sc, pair)); continue
        a, b = pair; touched = set(); done = []
        for i in sorted(s):
            if sym[i] != a: continue
            j = nxt[i]
            if j >= n or sym[j] != b: continue
            if done and nxt[done[-1]] == i and a == b: continue
            done.append(i)
        if len(done) < 2:
            del occ[pair]; continue
        for i in done:
            j = nxt[i]; p = prv[i]; q = nxt[j]
            if p >= 0: pp = (sym[p], a); occ[pp].discard(p); touched.add(pp)
            if q < n: qq = (b, sym[q]); occ[qq].discard(j); touched.add(qq)
            sym[i] = nid; sym[j] = -1; nxt[i] = q
            if q < n: prv[q] = i
            if p >= 0: pp = (sym[p], nid); occ[pp].add(p); touched.add(pp)
            if q < n: qq = (nid, sym[q]); occ[qq].add(i); touched.add(qq)
        k = len(done); cnt[a] -= k; cnt[b] -= k; cnt[nid] = k; N -= k
        occ.pop(pair, None); rules.append(pair); nid += 1
        for t in touched:
            if t in occ and len(occ[t]) >= 2:
                s2 = score(t, len(occ[t]))
                if s2 > 0: heapq.heappush(heap, (-s2, t))
    seq = []; i = 0
    while i < n: seq.append(sym[i]); i = nxt[i]
    return rules, seq

# ---------------- COPY: greedy LZ77 parse for long repeats ----------------
def lz_parse(src, Lmin, K=8, chain=16):
    n = len(src); table = {}; seq = []; copies = []; i = 0
    def ins(p):
        if p + K <= n:
            key = src[p:p + K]; l = table.get(key)
            if l is None: table[key] = [p]
            else:
                l.append(p)
                if len(l) > chain: del l[0]
    while i < n:
        best = 0; bpos = 0
        if i + Lmin <= n:
            l = table.get(src[i:i + K])
            if l:
                head = src[i:i + Lmin]
                for j in reversed(l):
                    if src[j:j + Lmin] != head: continue
                    L = Lmin; step = 64
                    while i + L < n:
                        e = min(n, i + L + step)
                        if src[j + L:j + L + (e - i - L)] == src[i + L:e]: L = e - i; step *= 2
                        else:
                            while i + L < n and src[j + L] == src[i + L]: L += 1
                            break
                    if L > best: best, bpos = L, j
        if best >= Lmin:
            copies.append((i - bpos, best)); seq.append(BARRIER + len(copies) - 1)
            for p in range(i, i + best): ins(p)
            i += best
        else:
            seq.append(src[i]); ins(i); i += 1
    return seq, copies


# ---------------- NARY: melt single-use rules into their parent ----------------
def nary(rules, seq, maxlen=MAXLEN):
    R = len(rules); cnt = [0] * R
    for rhs in rules:
        for c in rhs:
            if 256 <= c < BARRIER: cnt[c - 256] += 1
    for c in seq:
        if 256 <= c < BARRIER: cnt[c - 256] += 1
    new = []
    for r in range(R):
        rhs = rules[r]; out = []
        for i, c in enumerate(rhs):
            rest = len(rhs) - i - 1
            if 256 <= c < BARRIER and cnt[c - 256] == 1 and len(out) + len(new[c - 256]) + rest <= maxlen:
                out.extend(new[c - 256])
            else: out.append(c)
        new.append(out)
    seq2 = []
    for c in seq:
        if 256 <= c < BARRIER and cnt[c - 256] == 1: seq2.extend(new[c - 256])
        else: seq2.append(c)
    return new, seq2

def inline11(rules, seq, nary_on):
    newid = {}; out = []
    for s0 in seq:
        if s0 >= BARRIER: out.append(-1 - (s0 - BARRIER)); continue
        stack = [s0]
        while stack:
            s = stack.pop()
            if s < 256: out.append(s + 1)
            elif s in newid: out.append(newid[s])
            else:
                newid[s] = BASE + len(newid); rhs = rules[s - 256]
                out.append(-(NEWTAG + len(rhs)) if nary_on else NEW)
                stack.extend(reversed(rhs))
    return out, len(newid)

# ---------------- models ----------------
class Ctx:
    __slots__ = ("f", "tree", "T", "d")
    def __init__(self, size): self.f = [0] * size; self.tree = [0] * (size + 1); self.T = 0; self.d = 0

class Freq:
    """Adaptive frequency model, optionally blended with a per-context model (LB)."""
    def __init__(self, finit, use_ctx, alpha):
        m = entropy.Model(len(finit)); m.f = list(finit); m._rebuild(); self.m = m
        self.use = use_ctx; self.alpha = alpha; self.ctx = {}
    def enable(self, s): self.m._add(s, self.m.INC)
    def _c(self, key):
        c = self.ctx.get(key)
        if c is None: c = self.ctx[key] = Ctx(self.m.size)
        return c
    def _upd(self, c, s):
        if c.f[s] == 0: c.d += 1
        c.f[s] += 1; c.T += 1; i = s + 1; t = c.tree; size = len(t) - 1
        while i <= size: t[i] += 1; i += i & -i
        self.m._add(s, self.m.INC)
    def put(self, ec, s, key):
        m = self.m
        if not self.use: m.put(ec, s); return
        c = self._c(key); T0 = m.total; a = self.alpha * (c.d + 1)
        cum1, i, t = 0, s, c.tree
        while i: cum1 += t[i]; i -= i & -i
        ec.encode(cum1 * T0 + a * m._cum(s), c.f[s] * T0 + a * m.f[s], (c.T + a) * T0)
        self._upd(c, s)
    def get(self, dc, key):
        m = self.m
        if not self.use: return m.get(dc)
        c = self._c(key); T0 = m.total; a = self.alpha * (c.d + 1)
        tg = dc.target((c.T + a) * T0)
        pos, rem, step, t1, t0, size = 0, tg, m.size, c.tree, m.tree, m.size
        while step:
            nx = pos + step
            if nx <= size:
                v = t1[nx] * T0 + a * t0[nx]
                if v <= rem: pos = nx; rem -= v
            step >>= 1
        dc.consume(tg - rem, c.f[pos] * T0 + a * m.f[pos]); self._upd(c, pos)
        return pos

def _ebit(ec, bit, P):
    if bit: ec.encode(65536 - P, P, 65536)
    else: ec.encode(0, 65536 - P, 65536)
def _dbit(dc, P):
    t = dc.target(65536)
    if t >= 65536 - P: dc.consume(65536 - P, P); return 1
    dc.consume(0, 65536 - P); return 0
def _P(p):
    v = int(p * 65536)
    return 1 if v < 1 else (65535 if v > 65535 else v)
def _st(p):
    if p < 1e-4: p = 1e-4
    elif p > 1 - 1e-4: p = 1 - 1e-4
    return math.log(p / (1 - p))
def _cupd(e, bit, limit):
    if e[1] < limit: e[1] += 1
    e[0] += (bit - e[0]) / (e[1] + 0.5)
class Counters(dict):
    def p(self, k):
        e = self.get(k)
        if e is None: e = self[k] = [0.5, 0]
        return e
class Mixer:
    def __init__(self, n, sets, lr): self.w = [[0.3] * n for _ in range(sets)]; self.lr = lr
    def mix(self, xs, s):
        w = self.w[s]; dot = 0.0
        for a, b in zip(w, xs): dot += a * b
        dot = 30.0 if dot > 30 else (-30.0 if dot < -30 else dot)
        p = 1.0 / (1.0 + math.exp(-dot)); self.cur = (xs, w, p); return p
    def update(self, bit):
        xs, w, p = self.cur; e = (bit - p) * self.lr
        for i in range(len(w)): w[i] += e * xs[i]

# ---------------- shared coder state (encoder and decoder run the same steps) ----------------
class Coder:
    def __init__(self, B, flags, alpha, Lmin, ec=None, dc=None):
        self.flags = flags; self.Lmin = Lmin; self.ec = ec; self.dc = dc
        lb = bool(flags & F_LB); self.lit = bool(flags & F_LIT); self.mixf = bool(flags & F_MIX)
        self.nary = bool(flags & F_NARY); self.q = bool(flags & F_Q); self.cp = bool(flags & F_COPY)
        if self.mixf:
            self.fref = Freq([0] * max(1, B), lb, alpha)
            self.fbyte = None if self.lit else Freq([1] * 256, lb, alpha)
            self.mslot = entropy.Model(Q)
            self.cc = Counters(); self.cmix = Mixer(5, 20, LR_CLASS); self.hc = (5, 5)
        else:
            fb = ([1] + [0] * 255) if self.lit else [1] * 256
            self.fmain = Freq([1] + fb + [1 if self.cp else 0] + [1 if self.q else 0] * Q + [0] * B, lb, alpha)
        if self.lit:
            self.lc = Counters(); self.lmix = Mixer(5, 8, LR_LIT) if self.mixf else None
        self.mlen = entropy.Model(MAXLEN - 1) if self.nary else None
        self.mL = entropy.Model(48); self.mD = entropy.Model(48)
        self.h = 0; self.queue = []
        self.ex = [b""] + [bytes([i]) for i in range(256)] + [b""] * (1 + Q) + [None] * B
        self.k = BASE; self.kmax = BASE + B; self.done = 0; self.stack = []; self.out = bytearray()
    # --- helpers
    def _feed(self, e):
        if len(e) >= 4: self.h = int.from_bytes(e[-4:], "big")
        else:
            h = self.h
            for b in e: h = ((h << 8) | b) & 0xFFFFFFFF
            self.h = h
    def _num(self, model, v):
        nb = v.bit_length(); model.put(self.ec, nb)
        if nb > 1: self.ec.bits(v - (1 << (nb - 1)), nb - 1)
    def _gnum(self, model):
        nb = model.get(self.dc)
        return nb if nb <= 1 else (1 << (nb - 1)) + self.dc.bits(nb - 1)
    def _touch(self, t):
        if self.q:
            q = self.queue
            if t in q: q.remove(t)
            q.insert(0, t)
            if len(q) > Q: q.pop()
    def _lit(self, byte=None):
        h = self.h; c1 = h & 255; c2 = h & 0xFFFF; c3 = h & 0xFFFFFF; cnt = self.lc; node = 1
        for i in range(8):
            if self.mixf:
                es = (cnt.p((0, node)), cnt.p((1, c1, node)), cnt.p((2, c2, node)), cnt.p((3, c3, node)))
                p = self.lmix.mix([_st(es[0][0]), _st(es[1][0]), _st(es[2][0]), _st(es[3][0]), 0.3], i)
            else:                                  # LIT alone: order-1 counter, born from the order-0 one
                k1 = (1, c1, node); e1 = cnt.get(k1); e0 = cnt.p((0, node))
                if e1 is None: e1 = cnt[k1] = [e0[0], 0]
                es = (e0, e1); p = e1[0] if e1[1] >= 2 else (e0[0] + e1[0]) / 2
            P = _P(p)
            if byte is not None: bit = (byte >> (7 - i)) & 1; _ebit(self.ec, bit, P)
            else: bit = _dbit(self.dc, P)
            if self.mixf: self.lmix.update(bit)
            for e in es: _cupd(e, bit, LIM_LIT)
            node = node * 2 + bit
        return node - 256
    def _cls(self, cls=None):
        avail = (self.done > 0, True, self.k < self.kmax, self.q and len(self.queue) > 0, self.cp and not self.stack)
        d = min(len(self.stack), 3); fill = min(len(self.stack[-1][2]), 2) if self.stack else 3
        h1, h2 = self.hc; lb = self.h & 255; cc = self.cc; res = None
        for idx in range(5):
            if not avail[idx]: continue
            if not any(avail[idx + 1:]): res = idx; break
            es = (cc.p((0, idx, h1, h2)), cc.p((1, idx, lb)), cc.p((2, idx, d, fill, h1)), cc.p((3, idx, d)))
            p = self.cmix.mix([_st(es[0][0]), _st(es[1][0]), _st(es[2][0]), _st(es[3][0]), 0.3], idx * 4 + d)
            P = _P(p)
            if cls is not None: bit = 1 if cls == idx else 0; _ebit(self.ec, bit, P)
            else: bit = _dbit(self.dc, P)
            self.cmix.update(bit)
            for e in es: _cupd(e, bit, LIM_CLASS)
            if bit: res = idx; break
        assert res is not None, "no class"
        self.hc = (res, h1)
        return res
    # --- tokens
    def encode_tok(self, tok, copy=None, nlen=2):
        ec = self.ec; key = self.h & 255
        if self.mixf:
            if tok == NEW: cls = C_NEW
            elif tok == COPY: cls = C_COPY
            elif tok <= 256: cls = C_LIT
            elif self.q and tok in self.queue: cls = C_SLOT
            else: cls = C_REF
            self._cls(cls)
            if cls == C_LIT:
                if self.lit: self._lit(tok - 1)
                else: self.fbyte.put(ec, tok - 1, key)
            elif cls == C_REF: self.fref.put(ec, tok - BASE, key)
            elif cls == C_SLOT: self.mslot.put(ec, self.queue.index(tok))
        else:
            if self.lit and 1 <= tok <= 256: s = 1
            elif tok >= BASE and self.q and tok in self.queue: s = QBASE + self.queue.index(tok)
            else: s = tok
            self.fmain.put(ec, s, key)
            if self.lit and s == 1: self._lit(tok - 1)
        if tok == NEW and self.nary: self.mlen.put(ec, nlen - 2)
        if tok == COPY: self._num(self.mD, copy[0] - 1); self._num(self.mL, copy[1] - self.Lmin)
        self._after(tok, copy, nlen)
    def decode_tok(self):
        dc = self.dc; key = self.h & 255; copy = None; nlen = 2
        if self.mixf:
            cls = self._cls()
            if cls == C_LIT: tok = 1 + (self._lit() if self.lit else self.fbyte.get(dc, key))
            elif cls == C_REF: tok = BASE + self.fref.get(dc, key)
            elif cls == C_SLOT: tok = self.queue[self.mslot.get(dc)]
            elif cls == C_NEW: tok = NEW
            else: tok = COPY
        else:
            s = self.fmain.get(dc, key)
            if self.lit and s == 1: tok = 1 + self._lit()
            elif QBASE <= s < BASE: tok = self.queue[s - QBASE]
            else: tok = s
        if tok == NEW and self.nary: nlen = self.mlen.get(dc) + 2
        if tok == COPY:
            assert self.cp, "COPY not enabled"
            copy = (self._gnum(self.mD) + 1, self._gnum(self.mL) + self.Lmin)
        self._after(tok, copy, nlen)
    def _after(self, tok, copy, nlen):
        if tok == NEW:
            assert self.k < self.kmax, "more NEW tokens than B"
            if self.mixf: self.fref.enable(self.k - BASE)
            else: self.fmain.enable(self.k)
            self.stack.append([self.k, nlen, []]); self.k += 1; return
        if tok == COPY:
            assert not self.stack, "COPY inside a definition"
            d, L = copy; o = self.out; st = len(o) - d
            assert st >= 0, "copy before start"
            if d >= L: o += o[st:st + L]
            else:
                for i in range(L): o.append(o[st + i])
            self._feed(bytes(o[-4:])); return
        t = tok; ex = self.ex; e = ex[t]
        assert e, "undefined node"
        if t >= BASE: self._touch(t)
        self._feed(e)
        while True:
            if not self.stack: self.out += ex[t]; break
            fr = self.stack[-1]; fr[2].append(t)
            if len(fr[2]) < fr[1]: break
            self.stack.pop(); ex[fr[0]] = b"".join([ex[c] for c in fr[2]]); t = fr[0]
            self.done += 1; self._touch(t)

# ---------------- encode / decode ----------------
def _body(src, flags, alpha, cost, mc, Lmin):
    seq, copies = lz_parse(src, Lmin) if Lmin else (list(src), [])
    rules, s = repair_cost(seq) if cost else zippy10.repair(seq, mc)
    if flags & F_NARY: rules, s = nary(rules, s)
    toks, B = inline11(rules, s, flags & F_NARY)
    out = bytearray([flags, alpha]); zippy.put_varint(out, B)
    if Lmin: zippy.put_varint(out, Lmin)
    enc = entropy.Encoder(); c = Coder(B, flags, alpha, Lmin, ec=enc)
    for t in toks:
        if t <= -NEWTAG: c.encode_tok(NEW, nlen=-t - NEWTAG)
        elif t < 0: c.encode_tok(COPY, copies[-1 - t])
        else: c.encode_tok(t)
    return bytes(out + enc.finish())

def compress(data, lb="auto", queue=True, cost=True, copy=True, lit=False, mix=False, nary=False,
             delta="auto", alpha=4, lmins=(32,), mcs=(2, 3)):
    """v1.1 = the defaults. lit / mix / nary switch on the experiments. lb="auto" tries LB on and off."""
    if delta == "auto": delta = zippy10.stride_of(zippy10.compress(data, 3, "auto"))
    src = zippy10._delta(data, delta) if delta else data
    extra = (F_LIT if lit else 0) | (F_MIX if mix else 0) | (F_NARY if nary else 0)
    best = None
    for lbv in ((True, False) if lb == "auto" else (lb,)):
        base = (F_LB if lbv else 0) | (F_Q if queue else 0) | extra
        for L in ((0,) + tuple(lmins) if copy else (0,)):
            flags = base | (F_COPY if L else 0)
            for mc in ((0,) if cost else mcs):
                b = _body(src, flags, alpha, cost, mc, L)
                if best is None or len(b) < len(best): best = b
    out = bytearray(MAGIC)
    if len(best) >= len(data):
        out.append(0); zippy.put_varint(out, len(data)); return bytes(out) + data
    out.append(1 + delta); zippy.put_varint(out, len(data)); return bytes(out + best)

def decompress(buf):
    assert buf[:4] == MAGIC, "bad magic"
    kind = buf[4]; assert kind in (0, 1, 2, 3, 5), "bad kind"
    n, pos = zippy.get_varint(buf, 5)
    if kind == 0: return bytes(buf[pos:pos + n])
    flags, alpha = buf[pos], buf[pos + 1]; pos += 2
    B, pos = zippy.get_varint(buf, pos); Lmin = 0
    if flags & F_COPY: Lmin, pos = zippy.get_varint(buf, pos)
    c = Coder(B, flags, alpha, Lmin, dc=entropy.Decoder(buf, pos))
    while len(c.out) < n: c.decode_tok()
    assert len(c.out) == n and not c.stack, "bad stream"
    out = bytes(c.out)
    return zippy10._undelta(out, kind - 1) if kind > 1 else out
