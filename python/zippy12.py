"""Zippy v1.2 (fixed by talha, 2026-12-13) = Zippy v1.1 with its three experiment switches always on:
FORMAT FROZEN by talha 2026-12-13 (without the node-list self-loop).
LIT (separate literal coder), MIX (paq-style model mixing) and NARY (multi-child rules). Spec: ZIPPY-V12-SPEC.md.

The stream is exactly a v1.1 stream (zippy11.py) with LIT, MIX and NARY set in its flags byte; only the magic
differs ('ZP12'). The encoder still picks LB on/off, COPY on/off and the delta stride per file.
compress(data) -> bytes ; decompress(buf) -> bytes
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import zippy11
MAGIC = b"ZP12"
REQUIRED = zippy11.F_LIT | zippy11.F_MIX | zippy11.F_NARY

def compress(data, delta="auto"):
    z = zippy11.compress(data, lit=True, mix=True, nary=True, delta=delta)
    return MAGIC + z[4:]

def decompress(buf):
    assert buf[:4] == MAGIC, "bad magic"
    if buf[4] != 0:                                   # coded: the flags byte follows kind and varint orig_len
        pos = 5
        while buf[pos] & 0x80: pos += 1
        assert buf[pos + 1] & REQUIRED == REQUIRED, "not a v1.2 stream"
    return zippy11.decompress(zippy11.MAGIC + bytes(buf[4:]))
