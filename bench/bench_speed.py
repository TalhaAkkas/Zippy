"""bench_speed.py CORPUS_DIR OUT.tsv [tool names...] -- per file and tool: compressed size, compress and
decompress wall time (s) and peak RSS (KB), measured with /usr/bin/time, one process at a time.
Every tool's output is decompressed and compared with the input."""
import sys, os, subprocess as sp, tempfile, shutil, filecmp
E = os.path.expanduser("~/ext"); Z = os.path.expanduser("~/work/cpp/zippy10")
T = [
 ("Zippy v1.0", f"{Z} c -q -m 2 -s sample f o", f"{Z} d o u"),
 ("Zippy v1.0 max", f"{Z} c -q f o", f"{Z} d o u"),
 ("gzip -9", "gzip -9 -c f > o", "gzip -d -c o > u"),
 ("zstd -19", "zstd -q -19 -c f > o", "zstd -q -d -c o > u"),
 ("zstd -22 --long", "zstd -q --ultra -22 --long=27 -c f > o", "zstd -q -d --long=27 -c o > u"),
 ("brotli -q11 -w24", "brotli -q 11 -w 24 -c f > o", "brotli -d -c o > u"),
 ("xz -9e", "xz -9e -c f > o", "xz -d -c o > u"),
 ("bzip2 -9", "bzip2 -9 -c f > o", "bzip2 -d -c o > u"),
 ("PPMd o=8", "7z a -bd -m0=PPMd:o=8:mem=256m o.7z f >/dev/null && mv o.7z o", "mkdir -p x && cd x && 7z e -bd ../o >/dev/null && mv f ../u"),
 ("Re-Pair (rp)", f"{E}/izflare_RePair/target/release/rp -c -i f >/dev/null && mv f.rp o", f"cp o g.rp && {E}/izflare_RePair/target/release/rp -d -i g.rp >/dev/null && mv g.rp.dcp u"),
 ("Sequitur", f"{E}/craignm_sequitur/c++/sequitur -c -q < f > o", f"{E}/craignm_sequitur/c++/sequitur -u -q < o > u"),
 ("GLZA", f"{E}/kq_GLZA/GLZA c f o >/dev/null", f"{E}/kq_GLZA/GLZA d o u >/dev/null"),
]
def timed(cmd, cwd):
    r = sp.run(["/usr/bin/time", "-f", "%e %M", "-o", "tm", "sh", "-c", cmd], cwd=cwd, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    if r.returncode: raise RuntimeError(cmd)
    s, m = open(os.path.join(cwd, "tm")).read().split()[-2:]; return float(s), int(m)
corpus, outp = sys.argv[1], sys.argv[2]; pick = sys.argv[3:]
tools = [t for t in T if not pick or t[0] in pick]
files = sorted(f for f in os.listdir(corpus) if os.path.isfile(os.path.join(corpus, f)))
done = set()
if os.path.exists(outp):
    for l in open(outp).read().splitlines()[1:]:
        p = l.split("\t"); done.add((p[0], p[2]))
else: open(outp, "w").write("file\tsize\ttool\tbytes\tc_s\tc_kb\td_s\td_kb\tok\n")
with open(outp, "a") as o:
    for fn in files:
        for name, c, d in tools:
            if (fn, name) in done: continue
            if name == "Zippy v1.0 max" and os.path.getsize(os.path.join(corpus, fn)) > 60_000_000: continue
            w = tempfile.mkdtemp(dir="/tmp"); shutil.copy(os.path.join(corpus, fn), os.path.join(w, "f"))
            try:
                cs, ck = timed(c, w); ds, dk = timed(d, w)
                ok = filecmp.cmp(os.path.join(w, "f"), os.path.join(w, "u"), shallow=False)
                row = [fn, os.path.getsize(os.path.join(w, "f")), name, os.path.getsize(os.path.join(w, "o")), cs, ck, ds, dk, ok]
            except Exception as e:
                row = [fn, os.path.getsize(os.path.join(w, "f")), name, "ERR", "", "", "", "", False]
            o.write("\t".join(map(str, row)) + "\n"); o.flush(); print(*row, file=sys.stderr, flush=True)
            shutil.rmtree(w)
