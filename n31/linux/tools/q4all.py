#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turn a Tiny LLM model file (version 1 or 2) into version 3: every
weight matrix in 4 bits, not only the embedding table.

Version 3 is version 2 (the 4-bit embedding table of emb4.py) with each
layer matrix (wq, wk, wv, wo, w1, w2, w3) in the same 4-bit form: per row
one float scale s; per group of 32 values one byte m (1..255), padded with
zero bytes to a multiple of 4; then the values as signed 4-bit q (-7..7),
two per byte, low nibble first. A value is q * m * s. The row scale is the
row's largest value / (7 * 255) and m is rounded up, so nothing is clipped.
The input went through int8 once (mkmodel.py); this rounds again.

Every row length must be a multiple of 32. On the 110M model the file goes
from about 110 MB (int8) to about 59 MB. Needs numpy.

Usage: q4all.py IN.bin OUT.bin
"""
import struct
import sys
import zlib

import numpy as np

MAGIC = 0x314D4C54
G = 32


def q4(w):
    """w: rows x cols floats -> bytes of the 4-bit matrix form."""
    rows, cols = w.shape
    ng = cols // G
    a = np.abs(w)
    rmax = a.max(axis=1)
    rmax[rmax == 0] = 1.0
    s = rmax / (7 * 255)
    gmax = a.reshape(rows, ng, G).max(axis=2)
    m = np.clip(np.ceil(gmax / (7 * s[:, None]) - 1e-9), 1, 255)
    q = np.clip(np.rint(w.reshape(rows, ng, G) / (m[:, :, None] * s[:, None, None])), -7, 7)
    q = q.astype(np.int8).reshape(rows, cols)
    nib = (q[:, 0::2].astype(np.uint8) & 15) | ((q[:, 1::2].astype(np.uint8) & 15) << 4)
    mb = m.astype(np.uint8).tobytes()
    mb += bytes((-len(mb)) % 4)
    return s.astype("<f4").tobytes() + mb + nib.astype(np.uint8).tobytes()


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__.split("Usage: ")[1])
    data = open(sys.argv[1], "rb").read()
    h = list(struct.unpack("<16I", data[:64]))
    magic, ver, dim, hidden, layers, heads, kv_heads, vocab, seq = h[:9]
    if magic != MAGIC:
        raise SystemExit("not a Tiny LLM model file")
    if ver not in (1, 2):
        raise SystemExit("version %d: only version 1 or 2 files are converted" % ver)
    if dim % G or hidden % G:
        raise SystemExit("row lengths (%d, %d) are not multiples of %d" % (dim, hidden, G))
    if zlib.crc32(data[64:]) & 0xFFFFFFFF != h[11]:
        raise SystemExit("the file is damaged (CRC)")
    hs = dim // heads
    kv = hs * kv_heads
    p = 64 + 4 * ((2 * layers + 1) * dim + 2 * seq * (hs // 2))
    out = bytearray(data[64:p])

    def int8_mat(p, rows, cols):
        s = np.frombuffer(data, "<f4", rows, p).astype(np.float64)
        q = np.frombuffer(data, np.int8, rows * cols, p + rows * 4).reshape(rows, cols)
        return q.astype(np.float64) * s[:, None], p + rows * 4 + rows * cols

    if ver == 2:
        mb = (vocab * (dim // G) + 3) & ~3
        n = vocab * 4 + mb + vocab * dim // 2
        out += data[p:p + n]
        p += n
    else:
        w, p = int8_mat(p, vocab, dim)
        out += q4(w)
    for _ in range(layers):
        for rows, cols in ((dim, dim), (kv, dim), (kv, dim), (dim, dim),
                           (hidden, dim), (dim, hidden), (hidden, dim)):
            w, p = int8_mat(p, rows, cols)
            out += q4(w)
    out += data[p:]
    h[1] = 3
    h[10] = len(out)
    h[11] = zlib.crc32(out) & 0xFFFFFFFF
    open(sys.argv[2], "wb").write(struct.pack("<16I", *h) + bytes(out))
    print("wrote %s: %d bytes (was %d)" % (sys.argv[2], 64 + len(out), len(data)))


if __name__ == "__main__":
    main()
