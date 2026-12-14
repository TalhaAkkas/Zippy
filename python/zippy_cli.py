#!/usr/bin/env python3
"""Zippy command line (Python reference codec).

  python3 zippy_cli.py c [-v 10|11|12] input output   compress (default: v1.2)
  python3 zippy_cli.py d input output                 decompress (format detected from the magic bytes)
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zippy10, zippy11, zippy12

ENC = {"10": zippy10.compress, "11": zippy11.compress, "12": zippy12.compress}
DEC = {b"ZP10": zippy10.decompress, b"ZP11": zippy11.decompress, b"ZP12": zippy12.decompress}

def main(a):
    if len(a) >= 3 and a[0] == "c":
        v = "12"
        if a[1] == "-v": v = a[2].replace(".", ""); a = a[:1] + a[3:]
        if v not in ENC or len(a) != 3: sys.exit(__doc__)
        open(a[2], "wb").write(ENC[v](open(a[1], "rb").read()))
    elif len(a) == 3 and a[0] == "d":
        z = open(a[1], "rb").read()
        if z[:4] not in DEC: sys.exit("not a Zippy v1.0/v1.1/v1.2 file")
        open(a[2], "wb").write(DEC[z[:4]](z))
    else:
        sys.exit(__doc__)

if __name__ == "__main__":
    main(sys.argv[1:])
