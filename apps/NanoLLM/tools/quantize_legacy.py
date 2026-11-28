#!/usr/bin/env python3
"""Convert a llama2.c legacy fp32 checkpoint (stories15M.bin etc.) to the
llama2.c runq "version 2" Q8_0 format (magic "ak42"), without PyTorch.
Layout matches llama2.c export.py version2_export (MIT, Andrej Karpathy).
Optionally caps seq_len (KV-cache size) for small-RAM devices."""
import argparse, struct, numpy as np

def q80(w, gs):
    w = w.reshape(-1, gs)
    s = np.abs(w).max(axis=1) / 127.0
    s[s == 0] = 1.0
    q = np.round(w / s[:, None]).clip(-127, 127).astype(np.int8)
    err = np.abs(q.astype(np.float32) * s[:, None] - w).max()
    return q.reshape(-1), s.astype(np.float32), err

ap = argparse.ArgumentParser()
ap.add_argument('src'); ap.add_argument('dst')
ap.add_argument('--gs', type=int, default=64)
ap.add_argument('--max-seq', type=int, default=0)
a = ap.parse_args()
raw = open(a.src, 'rb').read()
dim, hidden, L, nh, nkv, vocab, seq = struct.unpack_from('7i', raw, 0)
shared = vocab > 0; vocab = abs(vocab)
f = np.frombuffer(raw, dtype=np.float32, offset=28)
hs = dim // nh; kvd = nkv * hs
o = 0
def take(n):
    global o
    t = f[o:o + n]; o += n; return t
tok = take(vocab * dim); rms_att = take(L * dim)
wq = take(L * dim * dim); wk = take(L * dim * kvd); wv = take(L * dim * kvd); wo = take(L * dim * dim)
rms_ffn = take(L * dim); w1 = take(L * hidden * dim); w2 = take(L * dim * hidden); w3 = take(L * hidden * dim)
rms_fin = take(dim); take(seq * hs // 2); take(seq * hs // 2)
wcls = None if shared else take(vocab * dim)
gs = a.gs
while dim % gs or hidden % gs: gs //= 2
oseq = min(seq, a.max_seq) if a.max_seq else seq
out = open(a.dst, 'wb')
hdr = struct.pack('Ii', 0x616b3432, 2) + struct.pack('7i', dim, hidden, L, nh, nkv, vocab, oseq) + struct.pack('B', int(shared)) + struct.pack('i', gs)
out.write(hdr + b'\0' * (256 - len(hdr)))
for t in (rms_att, rms_ffn, rms_fin): out.write(t.astype(np.float32).tobytes())
worst = 0
def emit(t, layers):
    global worst
    for chunk in np.split(t, layers):
        q, s, e = q80(chunk, gs); worst = max(worst, e)
        out.write(q.tobytes()); out.write(s.tobytes())
emit(tok, 1)
for t in (wq, wk, wv, wo, w1, w2, w3): emit(t, L)
if wcls is not None: emit(wcls, 1)
out.close()
print(f'dim={dim} hidden={hidden} layers={L} heads={nh} kv={nkv} vocab={vocab} seq={seq}->{oseq} gs={gs} shared={shared} max_err={worst:.5f}')
