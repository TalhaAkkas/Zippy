"""Tests for Zippy v1.2 (zippy12.py). Run: python3 test_v12.py"""
import os, sys, hashlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zippy12 as z
here = os.path.dirname(os.path.abspath(__file__))
rnd = b"".join(hashlib.sha256(bytes([i])).digest() for i in range(64))
ramp = b"".join((1000 + 3 * i).to_bytes(2, "little") for i in range(3000))
cases = [b"", b"a", b"ab", b"abababab", b"a" * 1000, bytes(3000), rnd, rnd * 3, ramp,
         b"the quick brown fox jumps over the lazy dog. " * 80 + b"x", open(os.path.join(here, "zippy.py"), "rb").read()]
for d in cases:
    c = z.compress(d); assert c[:4] == b"ZP12" and z.decompress(c) == d, len(d)
assert z.compress(rnd)[4] == 0                                  # incompressible -> stored
assert z.compress(ramp)[4] == 3                                 # 16-bit ramp -> delta stride 2
import zippy11
try: z.decompress(b"ZP12" + zippy11.compress(cases[9])[4:]); raise SystemExit("accepted a v1.1 stream")
except AssertionError: pass
# frozen format: stored vectors must decode, and the encoder must still produce them byte for byte
V = os.path.join(here, "v12-vectors"); nv = 0
for line in open(os.path.join(V, "MANIFEST.tsv")).read().splitlines()[1:]:
    name, n, h, zn, zh = line.split("\t"); d = open(os.path.join(V, name), "rb").read()
    zz = open(os.path.join(V, name + ".zp12"), "rb").read()
    assert hashlib.sha256(d).hexdigest() == h and hashlib.sha256(zz).hexdigest() == zh, name
    assert z.decompress(zz) == d, "decode changed: " + name
    assert z.compress(d) == zz, "encoder output changed: " + name
    nv += 1
print("ok,", len(cases) + 3 + nv, "checks (" + str(nv) + " frozen vectors)")
