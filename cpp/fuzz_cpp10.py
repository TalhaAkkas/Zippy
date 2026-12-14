"""Mutation fuzzing of the v1.0 decoders: random byte flips, truncations and insertions of valid files.
Both decoders must never crash or hang, and must accept/reject the same inputs with the same output.
Both decoders get the same caller output limit (1 MiB), so forged lengths are rejected, not skipped.
Usage: python3 fuzz_cpp10.py [N] [decoder binary, default zippy10]   (needs ./zippy10 built)"""
import os, sys, random, subprocess, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, "..", "python"))
import zippy10
N = int(sys.argv[1]) if len(sys.argv) > 1 else 2000
exe_name = sys.argv[2] if len(sys.argv) > 2 else "zippy10"   # e.g. a sanitizer build
LIMIT = 1 << 20                                                # caller output limit given to both decoders
rng = random.Random(1)
seeds = [zippy10.compress(d) for d in (b"abcabcabcab" * 50, bytes(range(256)) * 8, open(os.path.join(HERE, "..", "python", "zippy.py"), "rb").read()[:20000],
                                       bytes((i * 7) & 255 for i in range(3000)))]
d = tempfile.mkdtemp(); exe = os.path.join(HERE, exe_name); stats = {"both_ok": 0, "both_reject": 0}
for i in range(N):
    z = bytearray(rng.choice(seeds)); op = rng.randrange(3)
    if op == 0:
        for _ in range(rng.randint(1, 4)): j = rng.randrange(len(z)); z[j] ^= 1 << rng.randrange(8)
    elif op == 1: z = z[:rng.randrange(len(z))]
    else: j = rng.randrange(len(z)); z[j:j] = bytes(rng.randrange(256) for _ in range(rng.randint(1, 8)))
    try: py = zippy10.decompress(bytes(z), max_out=LIMIT); pok = True
    except Exception: py = None; pok = False
    f = os.path.join(d, "in.zp"); o = os.path.join(d, "out"); open(f, "wb").write(z)
    try:
        r = subprocess.run([exe, "d", "-l", str(LIMIT), f, o], capture_output=True, timeout=20)
    except subprocess.TimeoutExpired:
        print("C++ hang on case", i); open(os.path.join(d, "hang%d" % i), "wb").write(z); sys.exit(1)
    if r.returncode < 0: print("C++ crash (signal)", -r.returncode, "case", i); sys.exit(1)
    cok = r.returncode == 0
    if pok != cok or (pok and open(o, "rb").read() != py):
        print("decoders disagree on case", i, "python ok" if pok else "python rejects", "c++ ok" if cok else "c++ rejects"); sys.exit(1)
    stats["both_ok" if pok else "both_reject"] += 1
    if i % 1000 == 0: print(i, stats, flush=True)
print("ok,", N, "mutants:", stats, "(output limit %d bytes)" % LIMIT)
