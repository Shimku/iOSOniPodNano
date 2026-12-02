/* SPDX-License-Identifier: MIT */
/* TinyTalk 2 engine (see tinytalk.h). The network is the one in
 * tools/tinytalk2.py forward(): GPT-Neo with learned positions, LayerNorm,
 * attention without the 1/sqrt(d) scale (GPT-Neo does not scale), gelu_new,
 * tied output embedding. With at most 256 tokens the local layers' window
 * (256) sees everything, so every layer is global here. */
#include "tinytalk.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

typedef struct {
	const int8_t *q;
	const float *s;
	int rows, cols;
} Mat;

typedef struct {
	const float *ln1w, *ln1b, *ob, *ln2w, *ln2b, *fcb, *projb;
	Mat q, k, v, o, fc, proj;
} Layer;

struct TinyTalk {
	uint8_t *blob;
	size_t size;
	int L, D, H, F, V, C, M, eot;
	/* tokenizer */
	const uint8_t **tok;	/* bytes of each token */
	uint8_t *toklen;
	int byte_id[256];
	uint32_t *mkey;		/* merge hash: key (left << 16 | right) + 1, 0 empty */
	uint16_t *mrank;
	uint32_t mmask;
	/* weights */
	Mat wte, wpe;
	Layer *layer;
	const float *lnfw, *lnfb;
	/* work */
	float *x, *xb, *q, *att, *hb, *logits;
	float *kc, *vc;		/* [layer][pos][D] */
	int *hist;		/* the conversation's tokens */
	int nhist;		/* tokens in hist */
	int ncache;		/* of them, how many are in the k/v cache */
	float temp;
	uint64_t rng;
	size_t work;
};

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
	uint32_t c = 0xffffffffu;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xedb88320u & -(c & 1u));
	}
	return ~c;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint32_t mhash(uint32_t key) { key *= 0x9e3779b1u; return key ^ (key >> 15); }

static int merge_rank(const TinyTalk *t, int l, int r)
{
	uint32_t key = ((uint32_t)l << 16 | (uint32_t)r) + 1u;
	for (uint32_t i = mhash(key) & t->mmask;; i = (i + 1) & t->mmask) {
		if (!t->mkey[i]) return -1;
		if (t->mkey[i] == key) return t->mrank[i];
	}
}

TinyTalk *tinytalk_open_mem(uint8_t *b, size_t n, char *err, size_t errn)
{
	TinyTalk *t = calloc(1, sizeof *t);
	if (!t) { snprintf(err, errn, "no memory"); free(b); return NULL; }
	t->blob = b;
	t->size = n;
	if (n < 48 || memcmp(b, TT_MAGIC, 4) || rd32(b + 4) != 1) { snprintf(err, errn, "not a TTK2 version 1 file"); goto bad; }
	if (rd32(b + n - 4) != crc32_of(b, n - 4)) { snprintf(err, errn, "the file is damaged (CRC)"); goto bad; }
	t->L = rd32(b + 8); t->D = rd32(b + 12); t->H = rd32(b + 16); t->F = rd32(b + 20);
	t->V = rd32(b + 24); t->C = rd32(b + 28); t->M = rd32(b + 32); t->eot = rd32(b + 36);
	if (t->L < 1 || t->L > 64 || t->D % t->H || t->D > 4096 || t->C > TT_MAXCTX || t->V > 65535 || t->eot >= t->V) {
		snprintf(err, errn, "unexpected sizes in the file"); goto bad;
	}
	size_t o = 44;
	t->tok = calloc(t->V, sizeof *t->tok);
	t->toklen = calloc(t->V, 1);
	if (!t->tok || !t->toklen) { snprintf(err, errn, "no memory"); goto bad; }
	for (int i = 0; i < t->V; i++) {
		if (o + 1 > n) { snprintf(err, errn, "the file is short"); goto bad; }
		t->toklen[i] = b[o];
		t->tok[i] = b + o + 1;
		o += 1 + b[o];
	}
	for (int i = 0; i < 256; i++) {
		if (t->toklen[i] != 1) { snprintf(err, errn, "byte tokens missing"); goto bad; }
		t->byte_id[t->tok[i][0]] = i;
	}
	uint32_t hs = 1;
	while (hs < (uint32_t)t->M * 2u) hs <<= 1;
	t->mmask = hs - 1;
	t->mkey = calloc(hs, sizeof *t->mkey);
	t->mrank = calloc(hs, sizeof *t->mrank);
	if (!t->mkey || !t->mrank) { snprintf(err, errn, "no memory"); goto bad; }
	for (int m = 0; m < t->M; m++) {
		uint32_t l = b[o] | b[o + 1] << 8, r = b[o + 2] | b[o + 3] << 8, key = (l << 16 | r) + 1u;
		o += 4;
		uint32_t i = mhash(key) & t->mmask;
		while (t->mkey[i]) i = (i + 1) & t->mmask;
		t->mkey[i] = key;
		t->mrank[i] = (uint16_t)m;
	}
	o = (o + 3) & ~(size_t)3;	/* padding: the f32 parts below are 4-byte aligned */
#define MAT(m, r, c) do { (m).rows = (r); (m).cols = (c); (m).q = (const int8_t *)(b + o); o += (size_t)(r) * (c); \
		(m).s = (const float *)(b + o); o += 4u * (r); } while (0)
#define VEC(p, len) do { (p) = (const float *)(b + o); o += 4u * (len); } while (0)
	/* the float parts must be 4-byte aligned in memory */
	MAT(t->wte, t->V, t->D);
	MAT(t->wpe, t->C, t->D);
	t->layer = calloc(t->L, sizeof *t->layer);
	if (!t->layer) { snprintf(err, errn, "no memory"); goto bad; }
	for (int i = 0; i < t->L; i++) {
		Layer *y = &t->layer[i];
		VEC(y->ln1w, t->D); VEC(y->ln1b, t->D);
		MAT(y->q, t->D, t->D); MAT(y->k, t->D, t->D); MAT(y->v, t->D, t->D); MAT(y->o, t->D, t->D);
		VEC(y->ob, t->D); VEC(y->ln2w, t->D); VEC(y->ln2b, t->D);
		MAT(y->fc, t->F, t->D); VEC(y->fcb, t->F);
		MAT(y->proj, t->D, t->F); VEC(y->projb, t->D);
	}
	VEC(t->lnfw, t->D); VEC(t->lnfb, t->D);
	if (o + 4 != n) { snprintf(err, errn, "the file's size does not match its header"); goto bad; }
	/* every matrix is a multiple of 4 bytes, so with the padding above (and
	 * malloc's alignment) every f32 is aligned; check rather than fault */
	if (((uintptr_t)t->wte.s & 3u) || ((uintptr_t)t->lnfw & 3u)) {
		snprintf(err, errn, "the file's float parts are not aligned"); goto bad;
	}
	t->work = 0;
#define WORK(p, cnt) do { (p) = calloc((cnt), sizeof *(p)); t->work += (cnt) * sizeof *(p); \
		if (!(p)) { snprintf(err, errn, "no memory for the work buffers"); goto bad; } } while (0)
	WORK(t->x, t->D); WORK(t->xb, t->D); WORK(t->q, t->D); WORK(t->att, t->C);
	WORK(t->hb, t->F > t->D ? t->F : t->D); WORK(t->logits, t->V);
	WORK(t->kc, (size_t)t->L * t->C * t->D); WORK(t->vc, (size_t)t->L * t->C * t->D);
	WORK(t->hist, t->C);
	t->temp = 0.8f;
	t->rng = 0x2545f4914f6cdd1dull;
	return t;
bad:
	tinytalk_close(t);
	return NULL;
}

TinyTalk *tinytalk_open_file(const char *path, char *err, size_t errn)
{
	FILE *f = fopen(path, "rb");
	if (!f) { snprintf(err, errn, "%s: %s", path, strerror(errno)); return NULL; }
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *b = n > 0 ? malloc((size_t)n) : NULL;
	if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
		snprintf(err, errn, "%s: could not read %ld bytes", path, n);
		free(b); fclose(f); return NULL;
	}
	fclose(f);
	return tinytalk_open_mem(b, (size_t)n, err, errn);
}

void tinytalk_close(TinyTalk *t)
{
	if (!t) return;
	free(t->x); free(t->xb); free(t->q); free(t->att); free(t->hb); free(t->logits);
	free(t->kc); free(t->vc); free(t->hist);
	free(t->layer); free(t->mkey); free(t->mrank); free(t->tok); free(t->toklen);
	free(t->blob);
	free(t);
}

void tinytalk_set_temperature(TinyTalk *t, float temp) { t->temp = temp < 0 ? 0 : temp; }
float tinytalk_temperature(const TinyTalk *t) { return t->temp; }
void tinytalk_set_seed(TinyTalk *t, uint64_t s) { t->rng = s ? s : 1; }
void tinytalk_reset(TinyTalk *t) { t->nhist = t->ncache = 0; }
int tinytalk_tokens(const TinyTalk *t) { return t->nhist; }
int tinytalk_vocab(const TinyTalk *t) { return t->V; }
int tinytalk_layers(const TinyTalk *t) { return t->L; }
int tinytalk_dim(const TinyTalk *t) { return t->D; }
size_t tinytalk_file_bytes(const TinyTalk *t) { return t->size; }
size_t tinytalk_work_bytes(const TinyTalk *t) { return t->work; }

/* ---- the tokenizer: GPT-2's split (ASCII, as tools/tinytalk2.py PAT), then BPE ---- */
static int is_alpha(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int is_digit(int c) { return c >= '0' && c <= '9'; }
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int is_other(int c) { return c && !is_space(c) && !is_alpha(c) && !is_digit(c); }

/* length of the next piece of s */
static int next_piece(const char *s)
{
	const unsigned char *u = (const unsigned char *)s;
	if (u[0] == '\'') {
		static const char *ct[] = { "s", "t", "re", "ve", "m", "ll", "d" };
		for (unsigned i = 0; i < sizeof ct / sizeof ct[0]; i++)
			if (!strncmp(s + 1, ct[i], strlen(ct[i]))) return 1 + (int)strlen(ct[i]);
	}
	int sp = u[0] == ' ' ? 1 : 0, n;
	n = sp;
	if (is_alpha(u[sp])) { while (is_alpha(u[n])) n++; return n; }
	if (is_digit(u[sp])) { while (is_digit(u[n])) n++; return n; }
	if (is_other(u[sp])) { while (is_other(u[n])) n++; return n; }
	/* whitespace: \s+(?!\S) then \s+ */
	n = 0;
	while (is_space(u[n])) n++;
	if (n > 1 && u[n]) return n - 1;	/* leave the last one for the next piece */
	return n ? n : 1;
}

int tinytalk_encode(const TinyTalk *t, const char *text, int *ids, int cap)
{
	int out = 0;
	int piece[512];
	while (*text) {
		int len = next_piece(text);
		int n = 0;
		for (int i = 0; i < len && n < (int)(sizeof piece / sizeof piece[0]); i++)
			piece[n++] = t->byte_id[(unsigned char)text[i]];
		text += len;
		while (n > 1) {
			int best = -1, at = -1;
			for (int j = 0; j + 1 < n; j++) {
				int r = merge_rank(t, piece[j], piece[j + 1]);
				if (r >= 0 && (best < 0 || r < best)) { best = r; at = j; }
			}
			if (best < 0) break;
			piece[at] = 256 + best;
			memmove(piece + at + 1, piece + at + 2, (size_t)(n - at - 2) * sizeof *piece);
			n--;
		}
		for (int j = 0; j < n; j++) {
			if (out >= cap) return out;
			ids[out++] = piece[j];
		}
	}
	return out;
}

/* ---- the network ---- */
static void matvec(float *y, const Mat *m, const float *x, const float *bias)
{
	for (int r = 0; r < m->rows; r++) {
		const int8_t *w = m->q + (size_t)r * m->cols;
		float acc = 0.f;
		int c = 0;
		for (; c + 4 <= m->cols; c += 4)
			acc += w[c] * x[c] + w[c + 1] * x[c + 1] + w[c + 2] * x[c + 2] + w[c + 3] * x[c + 3];
		for (; c < m->cols; c++)
			acc += w[c] * x[c];
		y[r] = acc * m->s[r] + (bias ? bias[r] : 0.f);
	}
}

static void layernorm(float *o, const float *x, const float *g, const float *b, int n)
{
	float m = 0.f, v = 0.f;
	for (int i = 0; i < n; i++) m += x[i];
	m /= n;
	for (int i = 0; i < n; i++) v += (x[i] - m) * (x[i] - m);
	v = 1.f / sqrtf(v / n + 1e-5f);
	for (int i = 0; i < n; i++) o[i] = (x[i] - m) * v * g[i] + b[i];
}

static float gelu_new(float x)
{
	return 0.5f * x * (1.f + tanhf(0.7978845608028654f * (x + 0.044715f * x * x * x)));
}

/* one token at position pos (the cache has 0..pos-1); logits only if want */
static void step(TinyTalk *t, int tok, int pos, int want)
{
	const int D = t->D, H = t->H, hd = D / H;
	for (int i = 0; i < D; i++)
		t->x[i] = t->wte.q[(size_t)tok * D + i] * t->wte.s[tok] + t->wpe.q[(size_t)pos * D + i] * t->wpe.s[pos];
	for (int l = 0; l < t->L; l++) {
		const Layer *y = &t->layer[l];
		float *kc = t->kc + ((size_t)l * t->C + pos) * D, *vc = t->vc + ((size_t)l * t->C + pos) * D;
		layernorm(t->xb, t->x, y->ln1w, y->ln1b, D);
		matvec(t->q, &y->q, t->xb, NULL);
		matvec(kc, &y->k, t->xb, NULL);
		matvec(vc, &y->v, t->xb, NULL);
		for (int h = 0; h < H; h++) {
			const float *qh = t->q + h * hd;
			float mx = -1e30f;
			for (int p = 0; p <= pos; p++) {
				const float *kh = t->kc + ((size_t)l * t->C + p) * D + h * hd;
				float s = 0.f;
				for (int i = 0; i < hd; i++) s += qh[i] * kh[i];
				t->att[p] = s;
				if (s > mx) mx = s;
			}
			float sum = 0.f;
			for (int p = 0; p <= pos; p++) { t->att[p] = expf(t->att[p] - mx); sum += t->att[p]; }
			float *oh = t->hb + h * hd;
			for (int i = 0; i < hd; i++) oh[i] = 0.f;
			for (int p = 0; p <= pos; p++) {
				const float *vh = t->vc + ((size_t)l * t->C + p) * D + h * hd;
				float a = t->att[p] / sum;
				for (int i = 0; i < hd; i++) oh[i] += a * vh[i];
			}
		}
		matvec(t->xb, &y->o, t->hb, y->ob);
		for (int i = 0; i < D; i++) t->x[i] += t->xb[i];
		layernorm(t->xb, t->x, y->ln2w, y->ln2b, D);
		matvec(t->hb, &y->fc, t->xb, y->fcb);
		for (int i = 0; i < t->F; i++) t->hb[i] = gelu_new(t->hb[i]);
		matvec(t->xb, &y->proj, t->hb, y->projb);
		for (int i = 0; i < D; i++) t->x[i] += t->xb[i];
	}
	if (!want) return;
	layernorm(t->xb, t->x, t->lnfw, t->lnfb, D);
	matvec(t->logits, &t->wte, t->xb, NULL);
}

int tinytalk_logits(TinyTalk *t, const int *ids, int n, float *out)
{
	if (n < 1 || n > t->C) return -1;
	for (int i = 0; i < n; i++) step(t, ids[i], i, i == n - 1);
	memcpy(out, t->logits, (size_t)t->V * sizeof *out);
	t->ncache = 0;		/* the cache no longer matches the conversation */
	return 0;
}

static uint32_t rnd(TinyTalk *t)
{
	t->rng ^= t->rng << 13; t->rng ^= t->rng >> 7; t->rng ^= t->rng << 17;
	return (uint32_t)(t->rng >> 32);
}

/* temperature + top-p 0.9 over the tokens within reach of the best one */
static int sample(TinyTalk *t)
{
	const float *lg = t->logits;
	int best = 0;
	for (int i = 1; i < t->V; i++) if (lg[i] > lg[best]) best = i;
	if (t->temp <= 0.f) return best;
	static int cand[512];
	static float pr[512];
	int n = 0;
	float lim = lg[best] - 12.f * t->temp;	/* e^-12 of the best: no part in top-p 0.9 */
	for (int i = 0; i < t->V && n < 512; i++)
		if (lg[i] >= lim) { cand[n] = i; pr[n] = expf((lg[i] - lg[best]) / t->temp); n++; }
	/* sort candidates by probability, highest first (n is small) */
	for (int i = 1; i < n; i++) {
		int c = cand[i]; float p = pr[i]; int j = i;
		while (j > 0 && pr[j - 1] < p) { cand[j] = cand[j - 1]; pr[j] = pr[j - 1]; j--; }
		cand[j] = c; pr[j] = p;
	}
	float sum = 0.f;
	for (int i = 0; i < n; i++) sum += pr[i];
	float keep = 0.f;
	int k = 0;
	while (k < n && keep < 0.9f * sum) keep += pr[k++];
	float r = (rnd(t) / 4294967296.f) * keep;
	for (int i = 0; i < k; i++) { r -= pr[i]; if (r <= 0.f) return cand[i]; }
	return cand[k - 1];
}

static double now(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return tv.tv_sec + tv.tv_usec / 1e6;
}

/* keep the history under C - room tokens: drop whole old turns (each turn
 * starts with "User:"), the cache then has to be built again */
static void make_room(TinyTalk *t, int room)
{
	if (t->nhist + room <= t->C) return;
	static int user[8];
	int nu = tinytalk_encode(t, "\nUser:", user, 8);
	int cut = -1;
	for (int i = 1; i + nu <= t->nhist; i++) {
		if (!memcmp(t->hist + i, user, (size_t)nu * sizeof *user)) {
			if (t->nhist - (i + 1) + room <= t->C) { cut = i + 1; break; }	/* keep from "User:" */
		}
	}
	if (cut < 0) { t->nhist = 0; t->ncache = 0; return; }
	memmove(t->hist, t->hist + cut, (size_t)(t->nhist - cut) * sizeof *t->hist);
	t->nhist -= cut;
	t->ncache = 0;
}

int tinytalk_reply(TinyTalk *t, const char *message, char *out, int outcap, int max_tokens,
                   tinytalk_text_fn on_text, void *user, double *secs, double *first_secs)
{
	double t0 = now();
	int maxt = max_tokens > 0 ? max_tokens : 60;
	if (maxt > t->C / 2) maxt = t->C / 2;
	char buf[400];
	snprintf(buf, sizeof buf, "%sUser: %s\nBot:", t->nhist ? "\n" : "", message);
	int add[200];
	int na = tinytalk_encode(t, buf, add, 200);
	if (na >= t->C / 2) na = t->C / 2;	/* a very long message is cut */
	make_room(t, na + maxt + 1);
	if (t->nhist && t->nhist + na + maxt + 1 > t->C) t->nhist = t->ncache = 0;
	memcpy(t->hist + t->nhist, add, (size_t)na * sizeof *add);
	t->nhist += na;
	/* the new tokens (and any not yet in the cache) through the network */
	for (int i = t->ncache; i < t->nhist; i++) step(t, t->hist[i], i, i == t->nhist - 1);
	t->ncache = t->nhist;
	if (first_secs) *first_secs = now() - t0;
	int len = 0, ntok = 0;
	if (outcap > 0) out[0] = 0;
	while (ntok < maxt && t->nhist < t->C) {
		int tok = sample(t);
		t->hist[t->nhist++] = tok;
		if (tok == t->eot) break;
		ntok++;
		const char *s = (const char *)t->tok[tok];
		int n = t->toklen[tok];
		if (len == 0 && n && s[0] == ' ') { s++; n--; }	/* the reply's leading space */
		if (n && on_text) on_text(s, n, user);
		for (int i = 0; i < n && len + 1 < outcap; i++) out[len++] = s[i];
		if (outcap > 0) out[len] = 0;
		step(t, tok, t->nhist - 1, 1);
		t->ncache = t->nhist;
	}
	/* end the turn the way the model was trained, even if it ran out */
	if (t->hist[t->nhist - 1] != t->eot && t->nhist < t->C) t->hist[t->nhist++] = t->eot;
	if (secs) *secs = now() - t0;
	return len;
}
