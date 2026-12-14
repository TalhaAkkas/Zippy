"""bench_ext.py SLICE|full OUT.tsv [heavy] -- compressed sizes in bytes of literature compressors on Silesia.
Research codecs (Re-Pair, MR-RePair, Sequitur, GLZA) are round-trip checked."""
import sys, os, subprocess as sp, tempfile, shutil, filecmp
from multiprocessing import Pool
E = os.path.expanduser("~/ext"); S = os.path.expanduser("~/data/silesia")
FILES = "dickens mozilla mr nci ooffice osdb reymont samba sao webster x-ray xml".split()
def sh(c, cwd): sp.run(c, shell=True, cwd=cwd, check=True, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
def sz(p): return os.path.getsize(p)
TOOLS = [
 ("compress (LZW)", "compress -c f > o", None),
 ("gzip -9", "gzip -9 -c f > o", None),
 ("zstd -19", "zstd -q -19 -c f > o", None),
 ("zstd --ultra -22 --long", "zstd -q --ultra -22 --long=27 -c f > o", None),
 ("brotli -q11 -w24", "brotli -q 11 -w 24 -c f > o", None),
 ("xz -9e", "xz -9e -c f > o", None),
 ("bzip2 -9", "bzip2 -9 -c f > o", None),
 ("PPMd (7z o=8)", "7z a -bd -m0=PPMd:o=8:mem=256m o.7z f >/dev/null && mv o.7z o", None),
 ("PPMd (7z o=32)", "7z a -bd -m0=PPMd:o=32:mem=1g o.7z f >/dev/null && mv o.7z o", None),
 ("Re-Pair (rp PS+PGE)", f"{E}/izflare_RePair/target/release/rp -c -i f && mv f.rp o", f"cp o f.rp && {E}/izflare_RePair/target/release/rp -d -i f.rp && mv f.rp.dcp u"),
 ("MR-RePair (mrrp)", f"{E}/izflare_MR-RePair/target/release/mrrp -c -i f && mv f.mrrp o", f"cp o f.mrrp && {E}/izflare_MR-RePair/target/release/mrrp -d -i f.mrrp && mv f.mrrp.dcp u"),
 ("Sequitur -c", f"{E}/craignm_sequitur/c++/sequitur -c -q < f > o", f"{E}/craignm_sequitur/c++/sequitur -u -q < o > u"),
 ("GLZA", f"{E}/kq_GLZA/GLZA c f o", f"{E}/kq_GLZA/GLZA d o u"),
]
HEAVY = [("paq8px -8", f"{E}/hxim_paq8px/build/paq8px -8 f o", None),
        ]
def run(a):
    name, n, tools = a; d = tempfile.mkdtemp(dir="/tmp")
    data = open(f"{S}/{name}", "rb").read(); data = data if n == 0 else data[:n]
    open(f"{d}/f", "wb").write(data); r = {"file": name, "size": len(data)}
    for t, c, dc in tools:
        try:
            for x in ("o", "u"): 
                if os.path.exists(f"{d}/{x}"): os.remove(f"{d}/{x}")
            sh(c, d); r[t] = sz(f"{d}/o")
            if dc:
                sh(dc, d)
                if not filecmp.cmp(f"{d}/f", f"{d}/u", shallow=False): r[t] = "FAIL"
        except Exception as e: r[t] = "ERR"
        print(name, t, r[t], file=sys.stderr, flush=True)
    shutil.rmtree(d); return r
if __name__ == "__main__":
    n = 0 if sys.argv[1] == "full" else int(sys.argv[1]); heavy = len(sys.argv) > 3
    tools = HEAVY if heavy else TOOLS
    with Pool(int(os.environ.get("J", 2))) as p: rows = p.map(run, [(f, n, tools) for f in FILES])
    ks = [t for t, _, _ in tools]
    with open(sys.argv[2], "w") as o:
        o.write("\t".join(["file", "size"] + ks) + "\n")
        for r in rows: o.write("\t".join([r["file"], str(r["size"])] + [str(r[k]) for k in ks]) + "\n")
