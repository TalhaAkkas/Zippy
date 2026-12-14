import sys,glob,os
rows={}
for f in sorted(glob.glob(os.path.expanduser('~/work/res/*.tsv'))):
    for l in open(f).read().splitlines()[1:]:
        p=l.split('\t')
        if p[3]=='ERR': continue
        rows.setdefault(p[0],{})[p[2]]=(int(p[1]),int(p[3]),float(p[4]),float(p[6]))
print("| file | MB | v1.0 | v1.2 | gzip | zstd-19 | zstd-long | brotli | xz | bzip2 | best | Zippy rank | v1.0 dec MB/s | zstd-19 dec | xz dec |")
for fn,t in rows.items():
    n=next(iter(t.values()))[0]
    r=lambda k: f"{t[k][1]/n:.4f}" if k in t else "-"
    rank=sorted(t.items(), key=lambda kv: kv[1][1]); names=[k for k,_ in rank]
    zr=min(names.index(k) for k in names if k.startswith('Zippy'))+1
    d=lambda k: f"{n/1e6/max(t[k][3],0.01):.0f}" if k in t else "-"
    print(f"| {fn} | {n/1e6:.1f} | {r('Zippy v1.0')} | {r('Zippy v1.2')} | {r('gzip -9')} | {r('zstd -19')} | {r('zstd -22 --long')} | {r('brotli -q11 -w24')} | {r('xz -9e')} | {r('bzip2 -9')} | {names[0]} | {zr}/{len(names)} | {d('Zippy v1.0')} | {d('zstd -19')} | {d('xz -9e')} |")
