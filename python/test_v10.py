"""Tests for Zippy v1.0 (zippy10.py). Run: python3 test_v10.py"""
import os, sys, hashlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zippy10 as z
def rt(d, **kw):
    c = z.compress(d, **kw); assert c[:4] == b"ZP10" and z.decompress(c) == d, (len(d), kw); return c
n = 0
rnd = b"".join(hashlib.sha256(bytes([i])).digest() for i in range(64))
ramp16 = b"".join((1000 + 3 * i).to_bytes(2, "little") for i in range(4000))
cases = [b"", b"a", b"ab", b"abababab", b"a" * 1000, bytes(5000), bytes(range(256)) * 8, rnd,
         b"the quick brown fox jumps over the lazy dog. " * 150 + b"x", ramp16,
         open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "zippy.py"), "rb").read()]
for d in cases:
    rt(d); n += 1
    for s in (0, 1, 2, 4):
        c = rt(d, delta=s); n += 1
        assert c[4] in (0, 1 + s)
    for mc in (2, 3, 4, 6): rt(d, min_count=mc, delta=0); n += 1
assert rt(rnd)[4] == 0 and len(rt(rnd)) == len(rnd) + 7                     # incompressible -> stored
assert z.stride_of(rt(ramp16)) == 2 and len(rt(ramp16)) < len(rt(ramp16, delta=0)) / 4   # 16-bit ramp picks stride 2
assert len(rt(b"a" * 1000)) < 40
assert z.stride_of(rt(cases[8])) == 0                                        # text: filter stays off
bads = (b"XXXX\x01\x05", b"ZP10\x04\x05abc", b"ZP10\x00\x05abc",            # bad magic, bad kind, truncated stored file
        b"ZP10\x00" + b"\xff" * 10 + b"\x01", b"ZP10\x01\x05\xff\xff\xff\xff\x7f")     # varint >= 2^64, B > 2^31
for bad in bads:
    try: z.decompress(bad); raise SystemExit("accepted a bad file")
    except (AssertionError, ValueError): pass
print("ok,", n + 4 + len(bads), "checks")
