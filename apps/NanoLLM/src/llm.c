/* NanoLLM engine. Based on llama2.c runq.c by Andrej Karpathy (MIT licence,
 * https://github.com/karpathy/llama2.c). Changes for a 64 MB device:
 *  - token embeddings are dequantized one row per step instead of into a
 *    vocab x dim float table (37 MB for the 15M model),
 *  - optional fp16 KV cache and a seq_len cap,
 *  - the weight file is validated (magic, version, shape, exact size) before
 *    use, so a damaged or truncated file gives a message instead of a crash,
 *  - no stdio, so the same file builds for iPhone OS without an SDK,
 *  - ARMv6 SIMD (SMLAD) int8 dot product on ARM. */
#include "llm_sys.h"
#include "llm.h"

typedef struct { int8_t *q; float *s; } qt_t;

typedef struct { char *str; int id; } tokidx_t;

struct llm {
    int dim, hidden, layers, heads, kv_heads, vocab, seq, gs, gs_shift, shared;
    int kv_fp16;
    /* weights (point into the mapping) */
    float *rms_att, *rms_ffn, *rms_final;
    qt_t tok, *wq, *wk, *wv, *wo, *w1, *w2, *w3, wcls;
    void *map; size_t map_len; int fd;
    /* run state */
    float *x, *xb, *xb2, *hb, *hb2, *q, *k, *v, *att, *logits;
    qt_t xq, hq;
    void *kc, *vc;
    /* tokenizer */
    char **vocab_str; float *vocab_score; char *tok_blob; int max_tok_len;
    tokidx_t *sorted;
    unsigned char byte_pieces[512];
    /* sampler */
    struct { float prob; int index; } *probidx;
    size_t heap_bytes, kv_bytes;
};

static void err_set(char *err, size_t n, const char *msg)
{
    size_t i = 0;
    if (!err || !n) return;
    for (; msg[i] && i + 1 < n; i++) err[i] = msg[i];
    err[i] = 0;
}

double llm_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, 0);
    return (double)tv.tv_sec + (double)tv.tv_usec * 1e-6;
}

/* ---------------------------------------------------------------- fp16 */
static inline uint16_t f2h(float f)
{
    union { float f; uint32_t u; } v = { f };
    uint32_t x = v.u, sign = (x >> 16) & 0x8000u;
    int32_t e = (int32_t)((x >> 23) & 0xff) - 127 + 15;
    uint32_t m = x & 0x7fffffu;
    if (e <= 0) {
        if (e < -10) return (uint16_t)sign;
        m |= 0x800000u;
        uint32_t sh = (uint32_t)(14 - e);
        uint32_t r = m >> sh;
        if ((m >> (sh - 1)) & 1u) r++;
        return (uint16_t)(sign | r);
    }
    if (e >= 31) return (uint16_t)(sign | 0x7c00u);
    uint32_t h = sign | ((uint32_t)e << 10) | (m >> 13);
    if (m & 0x1000u) h++;                 /* round half up; carry is fine */
    return (uint16_t)h;
}

static inline float h2f(uint16_t h)
{
    uint32_t sign = ((uint32_t)h & 0x8000u) << 16;
    uint32_t e = (h >> 10) & 0x1f, m = h & 0x3ffu, u;
    if (e == 0) {
        if (!m) u = sign;
        else { e = 1; while (!(m & 0x400u)) { m <<= 1; e--; } m &= 0x3ffu;
               u = sign | ((e + 112u) << 23) | (m << 13); }
    } else if (e == 31) u = sign | 0x7f800000u | (m << 13);
    else u = sign | ((e + 112u) << 23) | (m << 13);
    union { uint32_t u; float f; } v = { u };
    return v.f;
}

/* ---------------------------------------------------------------- math */
static void rmsnorm(float *o, const float *x, const float *w, int n)
{
    float ss = 0.0f;
    for (int j = 0; j < n; j++) ss += x[j] * x[j];
    ss = 1.0f / sqrtf(ss / (float)n + 1e-5f);
    for (int j = 0; j < n; j++) o[j] = w[j] * (ss * x[j]);
}

static void softmax(float *x, int n)
{
    float mx = x[0], sum = 0.0f;
    for (int i = 1; i < n; i++) if (x[i] > mx) mx = x[i];
    for (int i = 0; i < n; i++) { x[i] = expf(x[i] - mx); sum += x[i]; }
    for (int i = 0; i < n; i++) x[i] /= sum;
}

static void quantize(qt_t *qx, const float *x, int n, int gs)
{
    for (int g = 0; g * gs < n; g++) {
        float wmax = 0.0f;
        for (int i = 0; i < gs; i++) {
            float v = x[g * gs + i]; if (v < 0) v = -v;
            if (v > wmax) wmax = v;
        }
        float scale = wmax / 127.0f;
        qx->s[g] = scale;
        float inv = scale ? 1.0f / scale : 0.0f;
        for (int i = 0; i < gs; i++) {
            float qv = x[g * gs + i] * inv;
            qx->q[g * gs + i] = (int8_t)(qv >= 0 ? (int)(qv + 0.5f) : -(int)(-qv + 0.5f));
        }
    }
}

/* int8 dot product of one group. gs is a multiple of 4 and both pointers are
 * 4-byte aligned (checked at load). */
static inline int32_t dot_i8(const int8_t *a, const int8_t *b, int gs)
{
#if defined(__arm__) && !defined(__thumb__)
    const uint32_t *pa = (const uint32_t *)(const void *)a;
    const uint32_t *pb = (const uint32_t *)(const void *)b;
    int32_t acc = 0, acc2 = 0;
    int n = gs >> 2, i = 0;
    /* two words per pass: fewer loop branches and two independent accumulators */
    for (; i + 1 < n; i += 2) {
        uint32_t x = pa[i], y = pb[i], u = pa[i + 1], v = pb[i + 1];
        uint32_t x0, x1, y0, y1, u0, u1, v0, v1;
        __asm__("sxtb16 %0, %1" : "=r"(x0) : "r"(x));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(x1) : "r"(x));
        __asm__("sxtb16 %0, %1" : "=r"(y0) : "r"(y));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(y1) : "r"(y));
        __asm__("sxtb16 %0, %1" : "=r"(u0) : "r"(u));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(u1) : "r"(u));
        __asm__("sxtb16 %0, %1" : "=r"(v0) : "r"(v));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(v1) : "r"(v));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc) : "r"(x0), "r"(y0));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc2) : "r"(x1), "r"(y1));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc) : "r"(u0), "r"(v0));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc2) : "r"(u1), "r"(v1));
    }
    for (; i < n; i++) {
        uint32_t x = pa[i], y = pb[i], x0, x1, y0, y1;
        __asm__("sxtb16 %0, %1" : "=r"(x0) : "r"(x));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(x1) : "r"(x));
        __asm__("sxtb16 %0, %1" : "=r"(y0) : "r"(y));
        __asm__("sxtb16 %0, %1, ror #8" : "=r"(y1) : "r"(y));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc) : "r"(x0), "r"(y0));
        __asm__("smlad %0, %1, %2, %0" : "+r"(acc2) : "r"(x1), "r"(y1));
    }
    acc += acc2;
    return acc;
#else
    int32_t acc = 0;
    for (int i = 0; i < gs; i++) acc += (int32_t)a[i] * (int32_t)b[i];
    return acc;
#endif
}

/* W (d,n) @ x (n,) -> xout (d,) */
static void matmul(float *xout, const qt_t *x, const qt_t *w, int n, int d, int gs)
{
    /* n and gs are multiples of 4 and gs divides n, so walk by pointer and
     * avoid integer division (armv6 has no divide instruction) */
    const int8_t *wr = w->q;
    const float *ws = w->s;
    for (int i = 0; i < d; i++) {
        float val = 0.0f;
        const int8_t *xq = x->q;
        const float *xs = x->s;
        for (int j = 0; j < n; j += gs) {
            val += (float)dot_i8(xq, wr, gs) * (*ws++) * (*xs++);
            xq += gs; wr += gs;
        }
        xout[i] = val;
    }
}

static float *forward(llm_t *m, int token, int pos)
{
    int dim = m->dim, kv_dim = (m->dim * m->kv_heads) / m->heads;
    int kv_mul = m->heads / m->kv_heads, hidden = m->hidden, hs = dim / m->heads;
    int gs = m->gs;
    float *x = m->x;

    /* dequantize just this token's embedding row */
    {
        const int8_t *q = m->tok.q + (size_t)token * dim;
        const float *s = m->tok.s + (((size_t)token * dim) >> m->gs_shift);
        for (int i = 0; i < dim; i++) x[i] = (float)q[i] * s[i >> m->gs_shift];
    }

    for (int l = 0; l < m->layers; l++) {
        rmsnorm(m->xb, x, m->rms_att + l * dim, dim);
        quantize(&m->xq, m->xb, dim, gs);
        matmul(m->q, &m->xq, m->wq + l, dim, dim, gs);
        matmul(m->k, &m->xq, m->wk + l, dim, kv_dim, gs);
        matmul(m->v, &m->xq, m->wv + l, dim, kv_dim, gs);

        for (int i = 0; i < dim; i += 2) {
            int head_dim = i % hs;
            float freq = 1.0f / powf(10000.0f, head_dim / (float)hs);
            float val = pos * freq, fcr = cosf(val), fci = sinf(val);
            int rotn = i < kv_dim ? 2 : 1;
            for (int vv = 0; vv < rotn; vv++) {
                float *vec = vv == 0 ? m->q : m->k;
                float v0 = vec[i], v1 = vec[i + 1];
                vec[i] = v0 * fcr - v1 * fci;
                vec[i + 1] = v0 * fci + v1 * fcr;
            }
        }

        size_t loff = (size_t)l * m->seq * kv_dim;
        if (m->kv_fp16) {
            uint16_t *kc = (uint16_t *)m->kc + loff + (size_t)pos * kv_dim;
            uint16_t *vc = (uint16_t *)m->vc + loff + (size_t)pos * kv_dim;
            for (int i = 0; i < kv_dim; i++) { kc[i] = f2h(m->k[i]); vc[i] = f2h(m->v[i]); }
        } else {
            memcpy((float *)m->kc + loff + (size_t)pos * kv_dim, m->k, kv_dim * sizeof(float));
            memcpy((float *)m->vc + loff + (size_t)pos * kv_dim, m->v, kv_dim * sizeof(float));
        }

        float inv_sqrt = 1.0f / sqrtf((float)hs);
        for (int h = 0; h < m->heads; h++) {
            float *q = m->q + h * hs;
            float *att = m->att + h * m->seq;
            int koff = (h / kv_mul) * hs;
            for (int t = 0; t <= pos; t++) {
                float score = 0.0f;
                if (m->kv_fp16) {
                    const uint16_t *k = (const uint16_t *)m->kc + loff + (size_t)t * kv_dim + koff;
                    for (int i = 0; i < hs; i++) score += q[i] * h2f(k[i]);
                } else {
                    const float *k = (const float *)m->kc + loff + (size_t)t * kv_dim + koff;
                    for (int i = 0; i < hs; i++) score += q[i] * k[i];
                }
                att[t] = score * inv_sqrt;
            }
            softmax(att, pos + 1);
            float *xb = m->xb + h * hs;
            memset(xb, 0, hs * sizeof(float));
            for (int t = 0; t <= pos; t++) {
                float a = att[t];
                if (m->kv_fp16) {
                    const uint16_t *v = (const uint16_t *)m->vc + loff + (size_t)t * kv_dim + koff;
                    for (int i = 0; i < hs; i++) xb[i] += a * h2f(v[i]);
                } else {
                    const float *v = (const float *)m->vc + loff + (size_t)t * kv_dim + koff;
                    for (int i = 0; i < hs; i++) xb[i] += a * v[i];
                }
            }
        }

        quantize(&m->xq, m->xb, dim, gs);
        matmul(m->xb2, &m->xq, m->wo + l, dim, dim, gs);
        for (int i = 0; i < dim; i++) x[i] += m->xb2[i];

        rmsnorm(m->xb, x, m->rms_ffn + l * dim, dim);
        quantize(&m->xq, m->xb, dim, gs);
        matmul(m->hb, &m->xq, m->w1 + l, dim, hidden, gs);
        matmul(m->hb2, &m->xq, m->w3 + l, dim, hidden, gs);
        for (int i = 0; i < hidden; i++) {
            float val = m->hb[i];
            val *= 1.0f / (1.0f + expf(-val));
            m->hb[i] = val * m->hb2[i];
        }
        quantize(&m->hq, m->hb, hidden, gs);
        matmul(m->xb, &m->hq, m->w2 + l, hidden, dim, gs);
        for (int i = 0; i < dim; i++) x[i] += m->xb[i];
    }
    rmsnorm(x, x, m->rms_final, dim);
    quantize(&m->xq, x, dim, gs);
    matmul(m->logits, &m->xq, &m->wcls, dim, m->vocab, gs);
    return m->logits;
}

/* ---------------------------------------------------------------- load */
static void *heap(llm_t *m, size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (p) m->heap_bytes += n;
    return p;
}

static int map_tensors(llm_t *m, qt_t **out, int count, size_t each, uint8_t **pp, uint8_t *end)
{
    qt_t *t = (qt_t *)heap(m, sizeof(qt_t) * (size_t)count);
    if (!t) return -1;
    for (int i = 0; i < count; i++) {
        size_t sc = (each >> m->gs_shift) * 4;
        if ((size_t)(end - *pp) < each + sc) return -2;
        t[i].q = (int8_t *)*pp; *pp += each;
        t[i].s = (float *)(void *)*pp; *pp += sc;
        if (((uintptr_t)t[i].q & 3u) || ((uintptr_t)t[i].s & 3u)) return -3;
    }
    *out = t;
    return 0;
}

static int load_tokenizer(llm_t *m, const char *path, char *err, size_t errlen)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { err_set(err, errlen, "Tokenizer file is missing."); return -1; }
    llm_off_t sz = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, 0);
    if (sz < 8 || sz > (64 << 20)) { close(fd); err_set(err, errlen, "Tokenizer file is damaged."); return -1; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { close(fd); err_set(err, errlen, "Not enough memory for the tokenizer."); return -1; }
    size_t got = 0;
    while (got < (size_t)sz) {
        long r = read(fd, buf + got, (size_t)sz - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    close(fd);
    if (got != (size_t)sz) { free(buf); err_set(err, errlen, "Could not read the tokenizer."); return -1; }

    m->vocab_str = (char **)heap(m, sizeof(char *) * m->vocab);
    m->vocab_score = (float *)heap(m, sizeof(float) * m->vocab);
    /* strings: total <= sz bytes, plus a NUL each */
    m->tok_blob = (char *)heap(m, (size_t)sz + (size_t)m->vocab);
    if (!m->vocab_str || !m->vocab_score || !m->tok_blob) { free(buf); err_set(err, errlen, "Not enough memory for the tokenizer."); return -1; }
    size_t p = 0, bo = 0;
    memcpy(&m->max_tok_len, buf, 4); p = 4;
    for (int i = 0; i < m->vocab; i++) {
        int32_t len;
        if (p + 8 > (size_t)sz) { free(buf); err_set(err, errlen, "Tokenizer file is damaged."); return -1; }
        memcpy(&m->vocab_score[i], buf + p, 4); memcpy(&len, buf + p + 4, 4); p += 8;
        if (len < 0 || p + (size_t)len > (size_t)sz) { free(buf); err_set(err, errlen, "Tokenizer file is damaged."); return -1; }
        m->vocab_str[i] = m->tok_blob + bo;
        memcpy(m->tok_blob + bo, buf + p, (size_t)len);
        m->tok_blob[bo + len] = 0;
        bo += (size_t)len + 1; p += (size_t)len;
    }
    free(buf);
    if (m->max_tok_len <= 0 || m->max_tok_len > 512) { err_set(err, errlen, "Tokenizer file is damaged."); return -1; }
    for (int i = 0; i < 256; i++) { m->byte_pieces[i * 2] = (unsigned char)i; m->byte_pieces[i * 2 + 1] = 0; }
    return 0;
}

llm_t *llm_open(const char *model_path, const char *tokenizer_path,
                int kv_fp16, int max_seq, char *err, size_t errlen)
{
    llm_t *m = (llm_t *)calloc(1, sizeof(llm_t));
    if (!m) { err_set(err, errlen, "Not enough memory."); return 0; }
    m->fd = -1; m->map = MAP_FAILED;
    m->kv_fp16 = kv_fp16 ? 1 : 0;

    m->fd = open(model_path, O_RDONLY);
    if (m->fd < 0) { err_set(err, errlen, "Model file is missing."); goto fail; }
    llm_off_t fsz = lseek(m->fd, 0, SEEK_END);
    if (fsz < 256) { err_set(err, errlen, "Model file is damaged (too short)."); goto fail; }
    m->map_len = (size_t)fsz;
    m->map = mmap(0, m->map_len, PROT_READ, MAP_PRIVATE, m->fd, 0);
    if (m->map == MAP_FAILED) { err_set(err, errlen, "Could not map the model file."); goto fail; }

    uint8_t *base = (uint8_t *)m->map, *end = base + m->map_len;
    uint32_t magic; int32_t ver, cfg[7], gs;
    memcpy(&magic, base, 4); memcpy(&ver, base + 4, 4); memcpy(cfg, base + 8, 28);
    memcpy(&gs, base + 37, 4);
    if (magic != 0x616b3432u || ver != 2) { err_set(err, errlen, "Not a NanoLLM model file (bad header)."); goto fail; }
    m->dim = cfg[0]; m->hidden = cfg[1]; m->layers = cfg[2]; m->heads = cfg[3];
    m->kv_heads = cfg[4]; m->vocab = cfg[5]; m->seq = cfg[6];
    m->shared = base[36]; m->gs = gs;
    if (m->dim <= 0 || m->dim > 8192 || m->hidden <= 0 || m->hidden > 32768 ||
        m->layers <= 0 || m->layers > 64 || m->heads <= 0 || m->kv_heads <= 0 ||
        m->heads % m->kv_heads || m->dim % m->heads || m->vocab <= 0 || m->vocab > 200000 ||
        m->seq <= 0 || m->seq > 8192 || m->gs <= 0 || m->gs % 4 ||
        (m->gs & (m->gs - 1)) || m->dim % m->gs || m->hidden % m->gs || m->shared > 1) {
        err_set(err, errlen, "Model file is damaged (bad shape)."); goto fail;
    }
    while ((1 << m->gs_shift) < m->gs) m->gs_shift++;
    if (max_seq > 0 && max_seq < m->seq) m->seq = max_seq;

    /* exact size check: catches truncated downloads before any pointer use */
    {
        int64_t dim = m->dim, hid = m->hidden, L = m->layers, V = m->vocab;
        int64_t kvd = dim * m->kv_heads / m->heads;
        int64_t qn = V * dim + L * (dim * dim + 2 * dim * kvd + dim * dim + 3 * dim * hid);
        if (!m->shared) qn += V * dim;
        int64_t want = 256 + (2 * L * dim + dim) * 4 + qn + qn / m->gs * 4;
        if (want != (int64_t)m->map_len) { err_set(err, errlen, "Model file is damaged (wrong size)."); goto fail; }
    }

    uint8_t *p = base + 256;
    m->rms_att = (float *)(void *)p; p += (size_t)m->layers * m->dim * 4;
    m->rms_ffn = (float *)(void *)p; p += (size_t)m->layers * m->dim * 4;
    m->rms_final = (float *)(void *)p; p += (size_t)m->dim * 4;
    {
        int hs = m->dim / m->heads, kvd = m->kv_heads * hs;
        qt_t *tok = 0, *cls = 0;
        if (map_tensors(m, &tok, 1, (size_t)m->vocab * m->dim, &p, end) ||
            map_tensors(m, &m->wq, m->layers, (size_t)m->dim * m->dim, &p, end) ||
            map_tensors(m, &m->wk, m->layers, (size_t)m->dim * kvd, &p, end) ||
            map_tensors(m, &m->wv, m->layers, (size_t)m->dim * kvd, &p, end) ||
            map_tensors(m, &m->wo, m->layers, (size_t)m->dim * m->dim, &p, end) ||
            map_tensors(m, &m->w1, m->layers, (size_t)m->dim * m->hidden, &p, end) ||
            map_tensors(m, &m->w2, m->layers, (size_t)m->hidden * m->dim, &p, end) ||
            map_tensors(m, &m->w3, m->layers, (size_t)m->dim * m->hidden, &p, end) ||
            (!m->shared && map_tensors(m, &cls, 1, (size_t)m->dim * m->vocab, &p, end))) {
            err_set(err, errlen, "Model file is damaged (layout)."); goto fail;
        }
        m->tok = *tok;
        m->wcls = m->shared ? *tok : *cls;
    }

    {
        int dim = m->dim, kvd = m->dim * m->kv_heads / m->heads;
        size_t kv = (size_t)m->layers * m->seq * kvd * (m->kv_fp16 ? 2 : 4);
        m->x = (float *)heap(m, dim * 4); m->xb = (float *)heap(m, dim * 4);
        m->xb2 = (float *)heap(m, dim * 4); m->hb = (float *)heap(m, m->hidden * 4);
        m->hb2 = (float *)heap(m, m->hidden * 4);
        m->xq.q = (int8_t *)heap(m, dim); m->xq.s = (float *)heap(m, dim * 4);
        m->hq.q = (int8_t *)heap(m, m->hidden); m->hq.s = (float *)heap(m, m->hidden * 4);
        m->q = (float *)heap(m, dim * 4); m->k = (float *)heap(m, kvd * 4); m->v = (float *)heap(m, kvd * 4);
        m->att = (float *)heap(m, (size_t)m->heads * m->seq * 4);
        m->logits = (float *)heap(m, (size_t)m->vocab * 4);
        m->kc = heap(m, kv); m->vc = heap(m, kv);
        m->kv_bytes = kv * 2;
        m->probidx = heap(m, sizeof(*m->probidx) * (size_t)m->vocab);
        if (!m->x || !m->xb || !m->xb2 || !m->hb || !m->hb2 || !m->xq.q || !m->xq.s ||
            !m->hq.q || !m->hq.s || !m->q || !m->k || !m->v || !m->att || !m->logits ||
            !m->kc || !m->vc || !m->probidx) {
            err_set(err, errlen, "Not enough memory to run this model."); goto fail;
        }
    }
    if (load_tokenizer(m, tokenizer_path, err, errlen)) goto fail;
    return m;
fail:
    llm_close(m);
    return 0;
}

void llm_close(llm_t *m)
{
    if (!m) return;
    if (m->map != MAP_FAILED && m->map) munmap(m->map, m->map_len);
    if (m->fd >= 0) close(m->fd);
    void *ptrs[] = { m->wq, m->wk, m->wv, m->wo, m->w1, m->w2, m->w3, m->x, m->xb, m->xb2,
                     m->hb, m->hb2, m->xq.q, m->xq.s, m->hq.q, m->hq.s, m->q, m->k, m->v,
                     m->att, m->logits, m->kc, m->vc, m->probidx, m->vocab_str,
                     m->vocab_score, m->tok_blob, m->sorted };
    for (size_t i = 0; i < sizeof ptrs / sizeof ptrs[0]; i++) free(ptrs[i]);
    free(m);
}

void llm_info(const llm_t *m, llm_info_t *o)
{
    o->dim = m->dim; o->hidden_dim = m->hidden; o->n_layers = m->layers;
    o->n_heads = m->heads; o->n_kv_heads = m->kv_heads; o->vocab_size = m->vocab;
    o->seq_len = m->seq; o->group_size = m->gs;
    o->model_bytes = m->map_len; o->heap_bytes = m->heap_bytes; o->kv_bytes = m->kv_bytes;
}

/* ---------------------------------------------------------------- tokenizer */
static int cmp_tok(const void *a, const void *b)
{
    return strcmp(((const tokidx_t *)a)->str, ((const tokidx_t *)b)->str);
}

static int lookup(llm_t *m, const char *s)
{
    tokidx_t key = { (char *)s, 0 };
    tokidx_t *r = (tokidx_t *)bsearch(&key, m->sorted, m->vocab, sizeof(tokidx_t), cmp_tok);
    return r ? r->id : -1;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static const char *decode(llm_t *m, int prev, int token)
{
    const char *piece = m->vocab_str[token];
    if (prev == 1 && piece[0] == ' ') piece++;
    if (piece[0] == '<' && piece[1] == '0' && piece[2] == 'x' && piece[5] == '>' && piece[6] == 0) {
        int h = hexval(piece[3]), l = hexval(piece[4]);
        if (h >= 0 && l >= 0) {
            int b = h * 16 + l;
            if (b < 32 && b != '\n' && b != '\t') return "";   /* control bytes */
            piece = (const char *)m->byte_pieces + b * 2;
        }
    }
    return piece;
}

static int encode(llm_t *m, const char *text, int *tokens, int max_tokens)
{
    if (!m->sorted) {
        m->sorted = (tokidx_t *)heap(m, sizeof(tokidx_t) * m->vocab);
        if (!m->sorted) return -1;
        for (int i = 0; i < m->vocab; i++) { m->sorted[i].str = m->vocab_str[i]; m->sorted[i].id = i; }
        qsort(m->sorted, m->vocab, sizeof(tokidx_t), cmp_tok);
    }
    char *buf = (char *)malloc((size_t)m->max_tok_len * 2 + 3);
    if (!buf) return -1;
    int n = 0;
    size_t len = 0;
    tokens[n++] = 1;                                   /* BOS */
    if (text[0]) { int sp = lookup(m, " "); if (sp >= 0) tokens[n++] = sp; }
    for (const char *c = text; *c && n < max_tokens - 4; c++) {
        if ((*c & 0xC0) != 0x80) len = 0;
        buf[len++] = *c; buf[len] = 0;
        if ((*(c + 1) & 0xC0) == 0x80 && len < 4) continue;
        int id = lookup(m, buf);
        if (id != -1) tokens[n++] = id;
        else for (size_t i = 0; i < len && n < max_tokens - 4; i++) tokens[n++] = (unsigned char)buf[i] + 3;
        len = 0;
    }
    for (;;) {
        float best = -1e10f; int best_id = -1, best_i = -1;
        for (int i = 0; i < n - 1; i++) {
            const char *a = m->vocab_str[tokens[i]], *b = m->vocab_str[tokens[i + 1]];
            size_t la = strlen(a), lb = strlen(b);
            if (la + lb > (size_t)m->max_tok_len * 2) continue;
            memcpy(buf, a, la); memcpy(buf + la, b, lb); buf[la + lb] = 0;
            int id = lookup(m, buf);
            if (id != -1 && m->vocab_score[id] > best) { best = m->vocab_score[id]; best_id = id; best_i = i; }
        }
        if (best_i < 0) break;
        tokens[best_i] = best_id;
        for (int i = best_i + 1; i < n - 1; i++) tokens[i] = tokens[i + 1];
        n--;
    }
    free(buf);
    return n;
}

/* ---------------------------------------------------------------- sampler */
static uint32_t rng_u32(uint64_t *s)
{
    *s ^= *s >> 12; *s ^= *s << 25; *s ^= *s >> 27;
    return (uint32_t)((*s * 0x2545F4914F6CDD1Dull) >> 32);
}
static float rng_f32(uint64_t *s) { return (rng_u32(s) >> 8) / 16777216.0f; }

static int cmp_prob(const void *a, const void *b)
{
    float pa = *(const float *)a, pb = *(const float *)b;
    return pa > pb ? -1 : pa < pb ? 1 : 0;
}

static int sample(llm_t *m, float *logits, float temp, float topp, uint64_t *rng)
{
    int n = m->vocab;
    if (temp <= 0.0f) {
        int best = 0;
        for (int i = 1; i < n; i++) if (logits[i] > logits[best]) best = i;
        return best;
    }
    for (int i = 0; i < n; i++) logits[i] /= temp;
    softmax(logits, n);
    float coin = rng_f32(rng);
    if (topp <= 0.0f || topp >= 1.0f) {
        float cdf = 0.0f;
        for (int i = 0; i < n; i++) { cdf += logits[i]; if (coin < cdf) return i; }
        return n - 1;
    }
    int n0 = 0;
    float cutoff = (1.0f - topp) / (float)(n - 1);
    for (int i = 0; i < n; i++)
        if (logits[i] >= cutoff) { m->probidx[n0].index = i; m->probidx[n0].prob = logits[i]; n0++; }
    qsort(m->probidx, n0, sizeof(*m->probidx), cmp_prob);
    float cum = 0.0f; int last = n0 - 1;
    for (int i = 0; i < n0; i++) { cum += m->probidx[i].prob; if (cum > topp) { last = i; break; } }
    float r = coin * cum, cdf = 0.0f;
    for (int i = 0; i <= last; i++) { cdf += m->probidx[i].prob; if (r < cdf) return m->probidx[i].index; }
    return m->probidx[last].index;
}

int llm_generate(llm_t *m, const char *prompt, int steps, float temperature,
                 float topp, uint64_t seed, llm_token_cb cb, void *user)
{
    if (!m || !cb) return -1;
    if (steps <= 0 || steps > m->seq) steps = m->seq;
    int maxp = (int)strlen(prompt ? prompt : "") + 8;
    if (maxp > steps) maxp = steps;
    int *toks = (int *)malloc(sizeof(int) * (size_t)(maxp + 8));
    if (!toks) return -1;
    int np = encode(m, prompt ? prompt : "", toks, maxp + 8);
    if (np < 1) { free(toks); return -1; }
    if (np > steps - 1) np = steps - 1;
    uint64_t rng = seed ? seed : 0x9E3779B97F4A7C15ull;
    int token = toks[0], pos = 0, generated = 0;
    double t0 = 0.0;
    while (pos < steps) {
        float *logits = forward(m, token, pos);
        int next = (pos < np - 1) ? toks[pos + 1] : sample(m, logits, temperature, topp, &rng);
        pos++;
        if (next == 1 || next == 2) break;             /* BOS/EOS ends the story */
        const char *piece = decode(m, token, next);
        if (pos == 1) t0 = llm_now();                  /* time from first token */
        generated++;
        double dt = llm_now() - t0;
        double tps = (generated > 1 && dt > 0) ? (generated - 1) / dt : 0.0;
        if (cb(piece, generated, tps, user)) break;
        token = next;
    }
    free(toks);
    return generated;
}
