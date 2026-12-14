"""Zippy prototype: binary-tree (grammar) compression.

Two variants of the same file layout:
  explicit : talha's draft. Input is cut into 2-byte chunks; each distinct chunk
             is a stored LEAF (2 bytes). BRANCH nodes join two nodes.
  implicit : the 256 single bytes are leaves that are never stored (IDs 0..255);
             only BRANCH nodes are stored. Avoids the even/odd alignment problem.

File layout (v0.1, see SPEC.md):
  magic 'ZPY1' | mode byte | varint orig_len | varint L | varint B | varint N | width byte
  [section 1] B branches, each = left id, right id   (width bits each)
  [section 2] L leaves, each = 2 raw bytes           (explicit mode only)
  [section 3] N node ids                             (width bits each)
Node IDs: leaves get 0..L-1, branches get L..L+B-1, in the order stored.
A branch may only point to a smaller ID, so there are no cycles.
"""
import sys, collections

MAGIC = b"ZPY1"

# ---------- helpers ----------
def put_varint(out, v):
    while True:
        b = v & 0x7F; v >>= 7
        if v: out.append(b | 0x80)
        else: out.append(b); return

def get_varint(buf, pos):
    v = shift = 0
    while True:
        b = buf[pos]; pos += 1
        v |= (b & 0x7F) << shift; shift += 7
        if not b & 0x80: return v, pos

class BitWriter:
    def __init__(self): self.acc = 0; self.n = 0; self.out = bytearray()
    def write(self, v, w):
        self.acc = (self.acc << w) | v; self.n += w
        while self.n >= 8:
            self.n -= 8; self.out.append((self.acc >> self.n) & 0xFF)
        self.acc &= (1 << self.n) - 1
    def flush(self):
        if self.n: self.out.append((self.acc << (8 - self.n)) & 0xFF)
        self.acc = self.n = 0
        res = bytes(self.out); self.out = bytearray()
        return res

class BitReader:
    def __init__(self, buf, pos): self.buf = buf; self.pos = pos; self.acc = 0; self.n = 0
    def read(self, w):
        while self.n < w:
            self.acc = (self.acc << 8) | self.buf[self.pos]; self.pos += 1; self.n += 8
        self.n -= w; v = (self.acc >> self.n) & ((1 << w) - 1)
        self.acc &= (1 << self.n) - 1
        return v

# ---------- dictionary builder (Re-Pair style) ----------
def build_branches(seq, first_id, max_rounds=100000):
    """Repeatedly replace frequent adjacent pairs with a new branch node.
    Each round takes the top pairs that share no symbol, so rounds don't interfere."""
    branches = []
    nxt = first_id
    for _ in range(max_rounds):
        counts = collections.Counter(zip(seq, seq[1:]))
        picked, used = {}, set()
        for pair, c in counts.most_common(4096):
            if c < 3: break            # a branch costs ~2 ids; need >=3 uses to pay off reliably
            a, b = pair
            if a in used or b in used: continue
            picked[pair] = nxt; nxt += 1; used.update(pair)
            branches.append(pair)
        if not picked: break
        out, i, n = [], 0, len(seq)
        while i < n:
            if i + 1 < n and (seq[i], seq[i+1]) in picked:
                out.append(picked[(seq[i], seq[i+1])]); i += 2
            else:
                out.append(seq[i]); i += 1
        seq = out
    return branches, seq

# ---------- encode / decode ----------
def compress(data, mode="implicit"):
    orig_len = len(data)
    if mode == "explicit":
        d = data + (b"\0" if len(data) % 2 else b"")
        chunks = [d[i:i+2] for i in range(0, len(d), 2)]
        leaf_ids, leaves = {}, []
        for c in chunks:
            if c not in leaf_ids: leaf_ids[c] = len(leaves); leaves.append(c)
        seq = [leaf_ids[c] for c in chunks]
        L = len(leaves)
    else:
        leaves, seq, L = [], list(data), 256
    branches, seq = build_branches(seq, L)
    total = L + len(branches)
    width = max(1, (total - 1).bit_length())
    out = bytearray(MAGIC); out.append(0 if mode == "explicit" else 1)
    for v in (orig_len, len(leaves) if mode == "explicit" else 0, len(branches), len(seq)):
        put_varint(out, v)
    out.append(width)
    bw = BitWriter()
    for a, b in branches: bw.write(a, width); bw.write(b, width)
    out += bw.flush()
    for c in leaves: out += c
    for s in seq: bw.write(s, width)
    out += bw.flush()
    if len(out) > orig_len + 6:      # incompressible: store raw (mode 2)
        raw = bytearray(MAGIC); raw.append(2); put_varint(raw, orig_len)
        return bytes(raw) + data
    return bytes(out)

def entropy_estimate(data):
    """Bytes the implicit layout would take if branch and node-list IDs were
    entropy coded (order-0), instead of fixed width. Estimate only."""
    import math
    branches, seq = build_branches(list(data), 256)
    syms = [x for ab in branches for x in ab] + seq
    c = collections.Counter(syms); n = len(syms)
    bits = -sum(v * math.log2(v / n) for v in c.values()) if n else 0
    return bits / 8 + 16

def decompress(buf):
    assert buf[:4] == MAGIC, "bad magic"
    mode = buf[4]; pos = 5
    orig_len, pos = get_varint(buf, pos)
    if mode == 2: return bytes(buf[pos:pos + orig_len])
    nleaf, pos = get_varint(buf, pos)
    B, pos = get_varint(buf, pos)
    N, pos = get_varint(buf, pos)
    width = buf[pos]; pos += 1
    br = BitReader(buf, pos)
    branches = [(br.read(width), br.read(width)) for _ in range(B)]
    pos = br.pos
    if mode == 0:
        L = nleaf
        expand = [buf[pos + 2*i: pos + 2*i + 2] for i in range(L)]; pos += 2 * L
    else:
        L = 256
        expand = [bytes([i]) for i in range(256)]
    for a, b in branches:            # children always have smaller IDs
        assert a < len(expand) and b < len(expand), "forward pointer"
        expand.append(expand[a] + expand[b])
    br = BitReader(buf, pos)
    out = b"".join(expand[br.read(width)] for _ in range(N))
    return out[:orig_len]

if __name__ == "__main__":
    import zlib, lzma, time
    for path in sys.argv[1:]:
        data = open(path, "rb").read()
        row = [path.split("/")[-1], len(data)]
        for mode in ("explicit", "implicit"):
            t = time.time(); c = compress(data, mode); dt = time.time() - t
            assert decompress(c) == data, f"round-trip failed {mode}"
            row.append(f"{len(c)/max(1,len(data)):.3f}")
        row.append(f"{entropy_estimate(data)/max(1,len(data)):.3f}")
        row.append(f"{len(zlib.compress(data, 9))/max(1,len(data)):.3f}")
        row.append(f"{len(lzma.compress(data))/max(1,len(data)):.3f}")
        print("\t".join(map(str, row)))
