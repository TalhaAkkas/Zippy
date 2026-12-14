"""Check that the C++ v1.1/v1.2 encoder writes the same bytes as zippy11.py/zippy12.py (all LIT/MIX/NARY
combinations) and that the C++ decoder restores the input. Run from release/cpp after make:
  python3 test_cpp12.py [extra input files...]"""
import os, sys, subprocess, hashlib, tempfile, itertools
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.join(HERE, "..", "python")
sys.path.insert(0, ROOT)
import zippy11, zippy12
rnd = b"".join(hashlib.sha256(bytes([i])).digest() for i in range(64))
cases = [b"", b"a", b"ab", b"abababab", b"a" * 1000, bytes(5000), bytes(range(256)) * 8, rnd, rnd * 3,
         b"the quick brown fox jumps over the lazy dog. " * 150 + b"x",
         b"".join((1000 + 3 * i).to_bytes(2, "little") for i in range(4000)),
         open(os.path.join(ROOT, "zippy.py"), "rb").read()]
for p in sys.argv[1:]: cases.append(open(p, "rb").read())
d = tempfile.mkdtemp(); exe = os.path.join(HERE, "zippy12"); n = 0
for i, data in enumerate(cases):
    f = os.path.join(d, "in%d" % i)
    with open(f, "wb") as fh: fh.write(data)
    for lit, mix, nar in itertools.product((0, 1), repeat=3):
        args = ["-v", "11"] + [("+" if v else "-") + s for v, s in ((lit, "lit"), (mix, "mix"), (nar, "nary"))]
        subprocess.run([exe, "c", "-q"] + args + [f, f + ".zp"], check=True)
        with open(f + ".zp", "rb") as fh: c = fh.read()
        if lit and mix and nar: ref = zippy12.compress(data)
        else: ref = zippy11.compress(data, lit=bool(lit), mix=bool(mix), nary=bool(nar))
        assert c == ref, "C++ and Python differ: case %d lit %d mix %d nary %d (%d vs %d bytes)" % (i, lit, mix, nar, len(c), len(ref))
        subprocess.run([exe, "d", f + ".zp", f + ".out"], check=True, stderr=subprocess.DEVNULL)
        with open(f + ".out", "rb") as fh: assert fh.read() == data
        n += 1
    print("case", i, len(data), "ok", flush=True)
print("ok,", n, "streams identical")
