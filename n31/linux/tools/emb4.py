#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turn a Tiny LLM model file (version 1, all int8) into version 2: the
same model with the embedding table, which is also the classifier, in 4
bits. Everything else is copied unchanged.

Version 2 table, per row: one float scale s; then for every group of 32
values one byte m (1..255); then the values as signed 4-bit q (-7..7), two
per byte, low nibble first. A value is q * m * s. The row scale is the
row's largest value / (7 * 255) and m is rounded up, so no value is clipped.
The input already went through int8 once (mkmodel.py); this rounds again.

On the 42M model (32000 x 512 table) the file shrinks from 42.4 MB to
about 34.7 MB. Uses numpy when it is there, otherwise only the standard
library (slower, about a minute).

Usage: emb4.py IN.bin OUT.bin
"""
import math
import struct
import sys
import zlib

MAGIC = 0x314D4C54
G = 32


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__.split("Usage: ")[1])
    data = open(sys.argv[1], "rb").read()
    h = list(struct.unpack("<16I", data[:64]))
    magic, ver, dim, hidden, layers, heads, kv_heads, vocab, seq = h[:9]
    if magic != MAGIC:
        raise SystemExit("not a Tiny LLM model file")
    if ver != 1:
        raise SystemExit("version %d: only version 1 files are converted" % ver)
    if dim % G:
        raise SystemExit("the width (%d) is not a multiple of %d" % (dim, G))
    if zlib.crc32(data[64:]) & 0xFFFFFFFF != h[11]:
        raise SystemExit("the file is damaged (CRC)")
    hs = dim // heads
    off = 64 + 4 * ((2 * layers + 1) * dim + 2 * seq * (hs // 2))
    end = off + vocab * 4 + vocab * dim
    scales = struct.unpack("<%df" % vocab, data[off:off + vocab * 4])
    q8 = data[off + vocab * 4:end]
    ng = dim // G
    out_s, out_m, out_q = bytearray(), bytearray(), bytearray()
    try:
        import numpy as np
    except ImportError:
        np = None
    if np is not None:
        w = np.frombuffer(q8, dtype=np.int8).reshape(vocab, dim).astype(np.float64)
        w *= np.array(scales, dtype=np.float64)[:, None]
        a = np.abs(w)
        rmax = a.max(axis=1)
        rmax[rmax == 0] = 1.0
        s = rmax / (7 * 255)
        gmax = a.reshape(vocab, ng, G).max(axis=2)
        m = np.clip(np.ceil(gmax / (7 * s[:, None]) - 1e-9), 1, 255)
        q = np.clip(np.rint(w.reshape(vocab, ng, G) / (m[:, :, None] * s[:, None, None])), -7, 7)
        q = q.astype(np.int8).reshape(vocab, dim)
        nib = (q[:, 0::2].astype(np.uint8) & 15) | ((q[:, 1::2].astype(np.uint8) & 15) << 4)
        out_s = s.astype("<f4").tobytes()
        out_m = bytearray(m.astype(np.uint8).tobytes())
        out_q = nib.astype(np.uint8).tobytes()
    else:
        for r in range(vocab):
            row = [(b - 256 if b > 127 else b) * scales[r] for b in q8[r * dim:(r + 1) * dim]]
            rmax = max(abs(v) for v in row) or 1.0
            s = rmax / (7 * 255)
            out_s += struct.pack("<f", s)
            qs = []
            for g in range(ng):
                grp = row[g * G:(g + 1) * G]
                gm = max(abs(v) for v in grp)
                m = min(255, max(1, math.ceil(gm / (7 * s) - 1e-9)))
                out_m.append(m)
                for v in grp:
                    n = int(round(v / (m * s)))
                    qs.append(7 if n > 7 else (-7 if n < -7 else n))
            for j in range(0, dim, 2):
                out_q.append((qs[j] & 15) | ((qs[j + 1] & 15) << 4))
    out_m += bytes((-len(out_m)) % 4)
    payload = data[64:off] + bytes(out_s) + bytes(out_m) + bytes(out_q) + data[end:]
    h[1] = 2
    h[10] = len(payload)
    h[11] = zlib.crc32(payload) & 0xFFFFFFFF
    open(sys.argv[2], "wb").write(struct.pack("<16I", *h) + payload)
    print("wrote %s: %d bytes (was %d)" % (sys.argv[2], 64 + len(payload), len(data)))


if __name__ == "__main__":
    main()
