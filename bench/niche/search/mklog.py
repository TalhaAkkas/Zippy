import subprocess, sys, re
repo, out, patch = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
fmt = "ZZREC%cd %H%n  Author: %an <%ae>%n%w(0,2,2)%B"
args = ["git", "-C", repo, "log", "--no-color", "--date=iso-strict", "--format=" + fmt] + (["-p"] if patch else [])
data = subprocess.run(args, capture_output=True).stdout
recs = [r for r in data.split(b"ZZREC") if r]
recs.sort(key=lambda r: r[:25])           # stable sort by ISO timestamp -> time-ordered event log
open(out, "wb").write(b"".join(r if r.endswith(b"\n") else r + b"\n" for r in recs))
print(len(recs), sum(map(len, recs)))
