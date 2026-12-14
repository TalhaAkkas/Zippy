"""b.py CORPUS_DIR OUT.tsv -- size, compress/decompress wall s and peak RSS KB per tool; round-trip checked."""
import sys, os, subprocess as sp, tempfile, shutil, filecmp
Z = os.path.expanduser("~/work/cpp")
T = [
 ("Zippy v1.0", f"{Z}/zippy10 c -q -m 2 -s sample f o", f"{Z}/zippy10 d o u", 1e12),
 ("Zippy v1.2", f"{Z}/zippy12 c -q f o", f"{Z}/zippy12 d o u", 50e6),
 ("gzip -9", "gzip -9 -c f > o", "gzip -d -c o > u", 1e12),
 ("zstd -3", "zstd -q -3 -c f > o", "zstd -q -d -c o > u", 1e12),
 ("zstd -19", "zstd -q -19 -c f > o", "zstd -q -d -c o > u", 1e12),
 ("zstd -22 --long", "zstd -q --ultra -22 --long=27 -c f > o", "zstd -q -d --long=27 -c o > u", 1e12),
 ("brotli -q11 -w24", "brotli -q 11 -w 24 -c f > o", "brotli -d -c o > u", 1e12),
 ("xz -9e", "xz -9e -c f > o", "xz -d -c o > u", 1e12),
 ("bzip2 -9", "bzip2 -9 -c f > o", "bzip2 -d -c o > u", 1e12),
]
def timed(cmd, cwd):
    r = sp.run(["timeout", "2400", "/usr/bin/time", "-f", "%e %M", "-o", "tm", "sh", "-c", cmd], cwd=cwd, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    if r.returncode: raise RuntimeError(cmd)
    s, m = open(os.path.join(cwd, "tm")).read().split()[-2:]; return float(s), int(m)
corpus, outp = sys.argv[1], sys.argv[2]; pick = sys.argv[3:]
files = sorted(f for f in os.listdir(corpus) if os.path.isfile(os.path.join(corpus, f)))
done = set()
if os.path.exists(outp):
    for l in open(outp).read().splitlines()[1:]:
        p = l.split("\t"); done.add((p[0], p[2]))
else: open(outp, "w").write("file\tsize\ttool\tbytes\tc_s\tc_kb\td_s\td_kb\tok\n")
for fn in files:
    sz = os.path.getsize(os.path.join(corpus, fn))
    for name, c, d, lim in T:
        if pick and name not in pick: continue
        if (fn, name) in done or sz > lim: continue
        w = tempfile.mkdtemp(dir="/tmp"); shutil.copy(os.path.join(corpus, fn), os.path.join(w, "f"))
        try:
            cs, ck = timed(c, w); ds, dk = timed(d, w)
            ok = filecmp.cmp(os.path.join(w, "f"), os.path.join(w, "u"), shallow=False)
            line = f"{fn}\t{sz}\t{name}\t{os.path.getsize(os.path.join(w,'o'))}\t{cs}\t{ck}\t{ds}\t{dk}\t{ok}\n"
        except Exception as e:
            line = f"{fn}\t{sz}\t{name}\tERR\t\t\t\t\tFalse\n"
        shutil.rmtree(w)
        with open(outp, "a") as o: o.write(line)
        print(line, end="", flush=True)
