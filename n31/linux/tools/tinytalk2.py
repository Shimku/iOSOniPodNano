#!/usr/bin/env python3
"""TinyTalk 2 (TheREZOR/TinyTalk-2, GPT-Neo 8 x 256, CC BY-NC-SA 4.0) for
Chat on the iPod nano: download it at a fixed commit, convert it to the
TTK2 file Chat reads (initramfs/tinytalk.c), and a numpy reference of the
same network to check the C engine against.

  tinytalk2.py fetch DIR                       the pinned files, checked
  tinytalk2.py convert DIR OUT.bin [--merges N] weights in int8 (one scale a
                                               row), the tokenizer; N merges
                                               kept (default all 50000; 12672
                                               gives 12929 tokens, smaller and
                                               faster, but some words go:
                                               "A dog says woof!" became
                                               "moo!" in the float reference)
  tinytalk2.py ref MODEL --prompt TEXT [--n N] [--greedy] [--logits]
                  [--temp T] [--top-p P] [--seed S]   (sampling: default 0.8, no top-p, seed 1)
                                               MODEL: DIR (float weights) or
                                               a TTK2 file (its int8 weights)

The weights are not in git: they keep their licence (CC BY-NC-SA 4.0,
non-commercial, share alike; attribution: TheREZOR, TinyStories, SODA,
DailyDialog, SciQ). Chat shows that licence line.

Keeping the first N merges only: GPT-2's ids are the 256 bytes, then one id
per merge in merge order, then <|endoftext|>. With the first N merges the
tokenizer can only make ids below 256 + N, so input and output stay in that
smaller vocabulary; the model's output is renormalised over it. Rare words
take more tokens.

TTK2 file (little-endian):
  "TTK2", u32 version 1, u32 layers, d, heads, d_ff, vocab, ctx, merges,
  eot id, u32 0
  vocab: per token u8 length + its bytes
  merges: per merge u16 left, u16 right (result: 256 + merge number)
  zero bytes up to a multiple of 4 (so every f32 below is aligned)
  tensors in order: wte (vocab x d), wpe (ctx x d), per layer: ln1 w, ln1 b,
  q, k, v, o, o bias, ln2 w, ln2 b, fc (d_ff x d), fc bias, proj (d x d_ff),
  proj bias; then ln_f w, ln_f b. A matrix is int8 rows, then one f32 scale
  per row (value = int8 * scale); vectors are f32.
  u32 CRC-32 of everything before it.
"""
import hashlib, json, os, re, struct, subprocess, sys, zlib

REPO = "TheREZOR/TinyTalk-2"
COMMIT = "2b55040281013975a4d97e3db8d634f78b31c6b1"
FILES = {
    "model.safetensors": "40e10ee793e157f09fb94d2926db9aa3f81d42814249f1c1db023b7027f17567",
    "vocab.json": "3ba3c3109ff33976c4bd966589c11ee14fcaa1f4c9e5e154c2ed7f99d80709e7",
    "merges.txt": "1ce1664773c50f3e0cc8842619a93edc4624525b728b188a9e0be33b7726adc5",
    "config.json": None,
}
CTX = 256          # trained to 256 tokens; the local window (256) is then the same as global
EOT = 50256


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def fetch(d):
    os.makedirs(d, exist_ok=True)
    for f, want in FILES.items():
        p = os.path.join(d, f)
        if not os.path.exists(p) or (want and sha(p) != want):
            url = "https://huggingface.co/%s/resolve/%s/%s" % (REPO, COMMIT, f)
            subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", p + ".part", url], check=True)
            os.replace(p + ".part", p)
        if want and sha(p) != want:
            sys.exit("tinytalk2: %s does not match its SHA-256" % f)
    print("tinytalk2: %s at %s in %s" % (REPO, COMMIT[:12], d))


# ---- GPT-2 byte-level BPE ----
def bytes_to_unicode():
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(ord("¡"), ord("¬") + 1)) + list(range(ord("®"), ord("ÿ") + 1))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return dict(zip(bs, (chr(c) for c in cs)))


# GPT-2's split pattern, for ASCII (what the iPod's keyboard types); other
# bytes are kept with their neighbours as "other" characters
PAT = re.compile(r"""'s|'t|'re|'ve|'m|'ll|'d| ?[A-Za-z]+| ?[0-9]+| ?[^\sA-Za-z0-9]+|\s+(?!\S)|\s+""")


class Tok:
    def __init__(self, d, n_merges):
        vocab = json.load(open(os.path.join(d, "vocab.json")))
        merges = [l.split() for l in open(os.path.join(d, "merges.txt"), encoding="utf-8").read().split("\n")[1:] if l.strip()]
        b2u = bytes_to_unicode()
        u2b = {v: k for k, v in b2u.items()}
        self.b2u = b2u
        # the 256 byte tokens are ids 0..255 in GPT-2; check, then the merges
        for b, u in b2u.items():
            assert vocab[u] < 256
        merges = merges[:n_merges]
        for i, (a, b) in enumerate(merges):
            assert vocab[a + b] == 256 + i, "merge %d is not id %d" % (i, 256 + i)
        self.n = 256 + len(merges)
        self.eot = self.n                    # <|endoftext|> right after the kept merges
        self.bytes = [None] * (self.n + 1)
        for s, i in vocab.items():
            if i < self.n:
                self.bytes[i] = bytes(u2b[c] for c in s)
        self.bytes[self.eot] = b""
        self.merges = [(vocab[a], vocab[b]) for a, b in merges]
        self.rank = {p: i for i, p in enumerate(self.merges)}
        self.orig = list(range(self.n)) + [EOT]   # new id -> GPT-2 id
        self.byte_id = {}
        for i in range(256):
            self.byte_id[self.bytes[i][0]] = i

    def encode(self, text):
        out = []
        for piece in PAT.findall(text):
            ids = [self.byte_id[b] for b in piece.encode("utf-8")]
            while len(ids) > 1:
                best = None
                for j in range(len(ids) - 1):
                    r = self.rank.get((ids[j], ids[j + 1]))
                    if r is not None and (best is None or r < best[0]):
                        best = (r, j)
                if best is None:
                    break
                r, j = best
                ids[j:j + 2] = [256 + r]
            out += ids
        return out

    def decode(self, ids):
        return b"".join(self.bytes[i] for i in ids).decode("utf-8", "replace")


# ---- weights ----
def load_safetensors(path):
    import numpy as np
    raw = open(path, "rb").read()
    n = struct.unpack("<Q", raw[:8])[0]
    h = json.loads(raw[8:8 + n])
    base = 8 + n
    t = {}
    for k, v in h.items():
        if k == "__metadata__":
            continue
        assert v["dtype"] == "F32", k
        a, b = v["data_offsets"]
        t[k] = np.frombuffer(raw, dtype="<f4", count=(b - a) // 4, offset=base + a).reshape(v["shape"])
    return t


def layout(cfg_layers):
    names = ["wte", "wpe"]
    for i in range(cfg_layers):
        p = "h.%d." % i
        names += [p + n for n in ("ln_1.weight", "ln_1.bias", "q", "k", "v", "o", "o.bias",
                                  "ln_2.weight", "ln_2.bias", "fc", "fc.bias", "proj", "proj.bias")]
    return names + ["ln_f.weight", "ln_f.bias"]


MATS = ("wte", "wpe", "q", "k", "v", "o", "fc", "proj")


def float_weights(d, tok):
    st = load_safetensors(os.path.join(d, "model.safetensors"))
    cfg = json.load(open(os.path.join(d, "config.json")))
    L = cfg["num_layers"]
    w = {"wte": st["transformer.wte.weight"][tok.orig], "wpe": st["transformer.wpe.weight"][:CTX],
         "ln_f.weight": st["transformer.ln_f.weight"], "ln_f.bias": st["transformer.ln_f.bias"]}
    for i in range(L):
        s = "transformer.h.%d." % i
        p = "h.%d." % i
        a = s + "attn.attention."
        w[p + "ln_1.weight"], w[p + "ln_1.bias"] = st[s + "ln_1.weight"], st[s + "ln_1.bias"]
        w[p + "q"], w[p + "k"], w[p + "v"] = st[a + "q_proj.weight"], st[a + "k_proj.weight"], st[a + "v_proj.weight"]
        w[p + "o"], w[p + "o.bias"] = st[a + "out_proj.weight"], st[a + "out_proj.bias"]
        w[p + "ln_2.weight"], w[p + "ln_2.bias"] = st[s + "ln_2.weight"], st[s + "ln_2.bias"]
        w[p + "fc"], w[p + "fc.bias"] = st[s + "mlp.c_fc.weight"], st[s + "mlp.c_fc.bias"]
        w[p + "proj"], w[p + "proj.bias"] = st[s + "mlp.c_proj.weight"], st[s + "mlp.c_proj.bias"]
    return cfg, w


def quant(m):
    import numpy as np
    m = m.astype(np.float32)
    s = np.abs(m).max(axis=1) / 127.0
    s[s == 0] = 1.0
    q = np.clip(np.rint(m / s[:, None]), -127, 127).astype(np.int8)
    return q, s.astype(np.float32)


def convert(d, out, n_merges):
    import numpy as np
    tok = Tok(d, n_merges)
    cfg, w = float_weights(d, tok)
    L, D, H = cfg["num_layers"], cfg["hidden_size"], cfg["num_heads"]
    F = w["h.0.fc"].shape[0]
    V = tok.n + 1
    b = bytearray(b"TTK2")
    b += struct.pack("<10I", 1, L, D, H, F, V, CTX, len(tok.merges), tok.eot, 0)
    for i in range(V):
        s = tok.bytes[i]
        b += struct.pack("<B", len(s)) + s
    for l, r in tok.merges:
        b += struct.pack("<HH", l, r)
    b += b"\0" * (-len(b) % 4)
    for name in layout(L):
        a = w[name]
        if name.split(".")[-1] in MATS or name in MATS:
            q, s = quant(a)
            b += q.tobytes() + s.astype("<f4").tobytes()
        else:
            b += np.asarray(a, dtype="<f4").tobytes()
    b += struct.pack("<I", zlib.crc32(bytes(b)) & 0xFFFFFFFF)
    open(out, "wb").write(b)
    print("tinytalk2: %s: %d bytes, %d layers, d %d, %d heads, d_ff %d, %d tokens (%d merges), ctx %d"
          % (out, len(b), L, D, H, F, V, len(tok.merges), CTX))


class TTK2File:
    """The int8 weights back as numpy floats, and the tokenizer, from a TTK2 file."""
    def __init__(self, path):
        import numpy as np
        b = open(path, "rb").read()
        assert b[:4] == b"TTK2" and struct.unpack("<I", b[-4:])[0] == zlib.crc32(b[:-4]) & 0xFFFFFFFF, "bad TTK2"
        v, L, D, H, F, V, C, M, eot, _ = struct.unpack("<10I", b[4:44])
        o = 44
        self.bytes = []
        for _ in range(V):
            n = b[o]
            self.bytes.append(b[o + 1:o + 1 + n])
            o += 1 + n
        self.merges = [struct.unpack("<HH", b[o + 4 * i:o + 4 * i + 4]) for i in range(M)]
        o += 4 * M
        o += -o % 4
        self.cfg = {"num_layers": L, "hidden_size": D, "num_heads": H}
        shapes = {"wte": (V, D), "wpe": (C, D), "q": (D, D), "k": (D, D), "v": (D, D), "o": (D, D), "fc": (F, D), "proj": (D, F)}
        self.w = {}
        for name in layout(L):
            key = name.split(".")[-1] if name.startswith("h.") else name
            if key in shapes:
                r, c = shapes[key]
                q = np.frombuffer(b, dtype=np.int8, count=r * c, offset=o).reshape(r, c)
                o += r * c
                s = np.frombuffer(b, dtype="<f4", count=r, offset=o)
                o += 4 * r
                self.w[name] = q.astype(np.float32) * s[:, None]
            else:
                n = F if name.endswith("fc.bias") else D
                self.w[name] = np.frombuffer(b, dtype="<f4", count=n, offset=o).copy()
                o += 4 * n
        self.n, self.eot = V - 1, eot


# ---- the network (numpy, float32) ----
def gelu_new(x):
    import numpy as np
    return 0.5 * x * (1.0 + np.tanh(0.7978845608028654 * (x + 0.044715 * x * x * x)))


def layernorm(x, g, b):
    import numpy as np
    m = x.mean(-1, keepdims=True)
    v = ((x - m) ** 2).mean(-1, keepdims=True)
    return (x - m) / np.sqrt(v + 1e-5) * g + b


def forward(w, cfg, ids):
    """logits for every position of ids (len <= CTX); GPT-Neo does not scale q.k"""
    import numpy as np
    np.seterr(all="ignore")   # macOS Accelerate warns on float32 matmul with nothing wrong
    L, D, H = cfg["num_layers"], cfg["hidden_size"], cfg["num_heads"]
    T = len(ids)
    x = w["wte"][ids] + w["wpe"][:T]
    mask = np.triu(np.full((T, T), -1e9, dtype=np.float32), 1)
    for i in range(L):
        p = "h.%d." % i
        a = layernorm(x, w[p + "ln_1.weight"], w[p + "ln_1.bias"])
        q = (a @ w[p + "q"].T).reshape(T, H, D // H).transpose(1, 0, 2)
        k = (a @ w[p + "k"].T).reshape(T, H, D // H).transpose(1, 0, 2)
        v = (a @ w[p + "v"].T).reshape(T, H, D // H).transpose(1, 0, 2)
        s = q @ k.transpose(0, 2, 1) + mask
        s = np.exp(s - s.max(-1, keepdims=True))
        s /= s.sum(-1, keepdims=True)
        y = (s @ v).transpose(1, 0, 2).reshape(T, D)
        x = x + y @ w[p + "o"].T + w[p + "o.bias"]
        m = layernorm(x, w[p + "ln_2.weight"], w[p + "ln_2.bias"])
        x = x + gelu_new(m @ w[p + "fc"].T + w[p + "fc.bias"]) @ w[p + "proj"].T + w[p + "proj.bias"]
    x = layernorm(x, w["ln_f.weight"], w["ln_f.bias"])
    return x @ w["wte"].T


def ref(model, prompt, n, greedy, show_logits):
    import numpy as np
    if os.path.isdir(model):
        tok = Tok(model, int(opt("--merges", "50000")))
        cfg, w = float_weights(model, tok)
        enc, dec, eot = tok.encode, tok.decode, tok.eot
    else:
        f = TTK2File(model)
        cfg, w, eot = f.cfg, f.w, f.eot
        t = Tok.__new__(Tok)
        t.bytes, t.merges = f.bytes, f.merges
        t.rank = {p: i for i, p in enumerate(f.merges)}
        t.byte_id = {f.bytes[i][0]: i for i in range(256)}
        enc, dec = t.encode.__get__(t), t.decode.__get__(t)
    ids = enc("User: %s\nBot:" % prompt)
    print("tokens:", ids)
    rng = np.random.default_rng(int(opt("--seed", "1")))
    temp, top_p = float(opt("--temp", "0.8")), float(opt("--top-p", "1"))
    out = []
    for _ in range(n):
        lg = forward(w, cfg, ids[-CTX:])[-1]
        if show_logits and not out:
            top = np.argsort(-lg)[:5]
            print("logits top5:", [(int(i), round(float(lg[i]), 4)) for i in top])
        if greedy:
            nxt = int(np.argmax(lg))
        else:
            pr = np.exp((lg - lg.max()) / temp)
            pr /= pr.sum()
            if top_p < 1:
                # nucleus: the smallest set of tokens whose probability reaches top_p
                order = np.argsort(-pr)
                keep = order[:int(np.searchsorted(np.cumsum(pr[order]), top_p)) + 1]
                q = np.zeros_like(pr)
                q[keep] = pr[keep]
                pr = q / q.sum()
            nxt = int(rng.choice(len(pr), p=pr))
        if nxt == eot:
            break
        ids.append(nxt)
        out.append(nxt)
    print("reply:", repr(dec(out)))


def opt(k, d):
    return sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "fetch":
        fetch(sys.argv[2])
    elif cmd == "convert":
        convert(sys.argv[2], sys.argv[3], int(opt("--merges", "50000")))
    elif cmd == "ref":
        ref(sys.argv[2], opt("--prompt", "hi"), int(opt("--n", "40")), "--greedy" in sys.argv, "--logits" in sys.argv)
    else:
        sys.exit(__doc__)
