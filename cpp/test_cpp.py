"""Check that the C++ encoder writes the same bytes as zippy10.py and that both decoders agree. Run from release/cpp after make."""
import os, sys, subprocess, hashlib, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, "..", "python"))
import zippy10 as z
rnd = b"".join(hashlib.sha256(bytes([i])).digest() for i in range(64))
cases = [b"", b"a", b"ab", b"abababab", b"a" * 1000, bytes(5000), bytes(range(256)) * 8, rnd,
         b"the quick brown fox jumps over the lazy dog. " * 150 + b"x",
         b"".join((1000 + 3 * i).to_bytes(2, "little") for i in range(4000)),
         open(os.path.join(HERE, "..", "python", "zippy.py"), "rb").read()]
d = tempfile.mkdtemp(); exe = os.path.join(HERE, "zippy10"); n = 0
for i, data in enumerate(cases):
    f = os.path.join(d, "in%d" % i); open(f, "wb").write(data)
    subprocess.run([exe, "c", "-q", f, f + ".zp"], check=True)
    c = open(f + ".zp", "rb").read()
    assert c == z.compress(data), "C++ and Python streams differ on case %d" % i
    subprocess.run([exe, "d", f + ".zp", f + ".out"], check=True)
    assert open(f + ".out", "rb").read() == data and z.decompress(c) == data; n += 1
print("ok,", n, "cases identical")
