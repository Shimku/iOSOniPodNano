/* SPDX-License-Identifier: MIT */
/* See tiny21.h. Layout and maths follow dos/TINY.C from Tiny-2.1 (MIT). */
#include "tiny21.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAXD   192
#define MAXL   8
#define MAXHID 512

typedef struct {
	float *scale;
	signed char *w;
	int rows, cols;
} Table;

struct Tiny21 {
	int D, L, H, HID, HD;
	size_t file_bytes, work_bytes;
	Table emb, pos;
	Table wq[MAXL], wk[MAXL], wv[MAXL], wo[MAXL], f1[MAXL], f2[MAXL];
	float *g1[MAXL], *g2[MAXL], *gf;
	signed char *kc[MAXL], *vc[MAXL];
	float *ks[MAXL], *vs[MAXL];
	float *bx, *bh, *bq, *bt, *ba, *bm, *bs, *score;
	float att_div;
	int creativity;
	uint64_t rng;
};

static int read16(const uint8_t **p, const uint8_t *end, int *out)
{
	if (*p + 2 > end)
		return -1;
	*out = (*p)[0] | ((*p)[1] << 8);
	*p += 2;
	return 0;
}

static int load_table(const uint8_t **p, const uint8_t *end, Table *t, int rows, int cols)
{
	int r;
	size_t n;

	if (rows < 1 || cols < 1)
		return -1;
	n = (size_t)rows * (size_t)cols;
	t->rows = rows;
	t->cols = cols;
	t->scale = (float *)malloc((size_t)rows * sizeof(float));
	t->w = (signed char *)malloc(n);
	if (!t->scale || !t->w)
		return -1;
	for (r = 0; r < rows; r++) {
		if (*p + 4 + cols > end)
			return -1;
		memcpy(&t->scale[r], *p, 4);
		*p += 4;
		memcpy(t->w + (size_t)r * (size_t)cols, *p, (size_t)cols);
		*p += cols;
	}
	return 0;
}

static int load_gains(const uint8_t **p, const uint8_t *end, float **g, int D)
{
	*g = (float *)malloc((size_t)D * sizeof(float));
	if (!*g)
		return -1;
	if (*p + 4 * D > end)
		return -1;
	memcpy(*g, *p, (size_t)D * 4);
	*p += 4 * D;
	return 0;
}

static void free_table(Table *t)
{
	free(t->scale);
	free(t->w);
	t->scale = NULL;
	t->w = NULL;
}

static void matvec(const Table *t, const float *x, float *y)
{
	int r, c, cols = t->cols;
	const signed char *w = t->w;
	float s;

	for (r = 0; r < t->rows; r++) {
		s = 0.0f;
		for (c = 0; c < cols; c++)
			s += (float)w[c] * x[c];
		y[r] = s * t->scale[r];
		w += cols;
	}
}

static void norm(const float *x, const float *g, float *y, int D)
{
	int i;
	float s = 0.0f;

	for (i = 0; i < D; i++)
		s += x[i] * x[i];
	s = (float)(1.0 / sqrt(s / (float)D + 1e-5));
	for (i = 0; i < D; i++)
		y[i] = x[i] * s * g[i];
}

static float safe_exp(float x)
{
	if (x < -60.0f)
		return 0.0f;
	return (float)exp((double)x);
}

static float store(signed char *dst, const float *src, int D)
{
	int i;
	float big = 0.0f, v, k;

	for (i = 0; i < D; i++) {
		v = src[i] < 0 ? -src[i] : src[i];
		if (v > big)
			big = v;
	}
	if (big < 1e-20f)
		big = 1e-20f;
	k = 127.0f / big;
	for (i = 0; i < D; i++) {
		v = src[i] * k;
		dst[i] = (signed char)(v < 0 ? v - 0.5f : v + 0.5f);
	}
	return big / 127.0f;
}

static void step(Tiny21 *t, int tok, int p)
{
	int i, j, l, h, D = t->D, H = t->H, HD = t->HD, HID = t->HID;
	const signed char *e = t->emb.w + tok * D;
	const signed char *q = t->pos.w + p * D;
	const signed char *kp, *vp;
	float s, big, sum, es = t->emb.scale[tok], ps = t->pos.scale[p];

	for (i = 0; i < D; i++)
		t->bx[i] = (float)e[i] * es + (float)q[i] * ps;

	for (l = 0; l < t->L; l++) {
		norm(t->bx, t->g1[l], t->bh, D);
		matvec(&t->wk[l], t->bh, t->bt);
		t->ks[l][p] = store(t->kc[l] + p * D, t->bt, D);
		matvec(&t->wv[l], t->bh, t->bt);
		t->vs[l][p] = store(t->vc[l] + p * D, t->bt, D);
		matvec(&t->wq[l], t->bh, t->bq);
		for (h = 0; h < H; h++) {
			big = -1e30f;
			for (j = 0; j <= p; j++) {
				kp = t->kc[l] + j * D + h * HD;
				s = 0.0f;
				for (i = 0; i < HD; i++)
					s += t->bq[h * HD + i] * (float)kp[i];
				s = s * t->ks[l][j] / t->att_div;
				t->bs[j] = s;
				if (s > big)
					big = s;
			}
			sum = 0.0f;
			for (j = 0; j <= p; j++) {
				t->bs[j] = safe_exp(t->bs[j] - big);
				sum += t->bs[j];
			}
			for (i = 0; i < HD; i++)
				t->ba[h * HD + i] = 0.0f;
			for (j = 0; j <= p; j++) {
				if (t->bs[j] == 0.0f)
					continue;
				vp = t->vc[l] + j * D + h * HD;
				s = t->bs[j] * t->vs[l][j] / sum;
				for (i = 0; i < HD; i++)
					t->ba[h * HD + i] += s * (float)vp[i];
			}
		}
		matvec(&t->wo[l], t->ba, t->bt);
		for (i = 0; i < D; i++)
			t->bx[i] += t->bt[i];

		norm(t->bx, t->g2[l], t->bh, D);
		matvec(&t->f1[l], t->bh, t->bm);
		for (i = 0; i < HID; i++)
			if (t->bm[i] < 0.0f)
				t->bm[i] = 0.0f;
		matvec(&t->f2[l], t->bm, t->bt);
		for (i = 0; i < D; i++)
			t->bx[i] += t->bt[i];
	}
	norm(t->bx, t->gf, t->bh, D);
	matvec(&t->emb, t->bh, t->score);
}

static uint64_t rng_next(Tiny21 *t)
{
	/* xorshift64; used only when creativity > 0 */
	uint64_t x = t->rng;

	if (x == 0)
		x = 0x9E3779B97F4A7C15ull;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	t->rng = x;
	return x;
}

static int chosen(Tiny21 *t, int tok)
{
	(void)t;
	(void)tok;
	return tok;
}

static int pick(Tiny21 *t)
{
	int i, best = 0;
	float tmp, sum = 0.0f, r;

	for (i = 1; i < T21_VOCAB; i++)
		if (t->score[i] > t->score[best])
			best = i;
	if (t->creativity <= 0)
		return chosen(t, best);
	tmp = t->creativity / 5.0f;
	for (i = 0; i < T21_VOCAB; i++) {
		t->bs[i] = safe_exp((t->score[i] - t->score[best]) / tmp);
		if (t->bs[i] < 0.15f)
			t->bs[i] = 0.0f;
		sum += t->bs[i];
	}
	r = sum * (float)(rng_next(t) % 10000ull) / 10000.0f;
	for (i = 0; i < T21_VOCAB; i++) {
		r -= t->bs[i];
		if (r < 0.0f && t->bs[i] > 0.0f)
			return chosen(t, i);
	}
	return chosen(t, best);
}

static uint64_t now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

Tiny21 *tiny21_open_mem(const uint8_t *blob, size_t size, char *err, size_t errn)
{
	Tiny21 *t;
	const uint8_t *p, *end;
	int l, D, L, H, HID;
	size_t work;

	if (err && errn)
		err[0] = 0;
	if (!blob || size < 12 || memcmp(blob, T21_MAGIC, 4) != 0) {
		if (err && errn)
			snprintf(err, errn, "not a Tiny 2.1 (TNY2) file");
		return NULL;
	}
	p = blob + 4;
	end = blob + size;
	if (read16(&p, end, &D) || read16(&p, end, &L) ||
	    read16(&p, end, &H) || read16(&p, end, &HID)) {
		if (err && errn)
			snprintf(err, errn, "Tiny 2.1 file is too short");
		return NULL;
	}
	if (D < 8 || D > MAXD || L < 1 || L > MAXL || H < 1 || D % H != 0 ||
	    HID < 8 || HID > MAXHID) {
		if (err && errn)
			snprintf(err, errn, "Tiny 2.1 file has a size this program cannot use");
		return NULL;
	}
	t = (Tiny21 *)calloc(1, sizeof(*t));
	if (!t)
		return NULL;
	t->D = D;
	t->L = L;
	t->H = H;
	t->HID = HID;
	t->HD = D / H;
	t->att_div = (float)sqrt((double)t->HD);
	t->creativity = 0;
	t->rng = 1;
	t->file_bytes = size;
	if (load_table(&p, end, &t->emb, T21_VOCAB, D) ||
	    load_table(&p, end, &t->pos, T21_CTX, D))
		goto bad;
	for (l = 0; l < L; l++) {
		if (load_gains(&p, end, &t->g1[l], D) ||
		    load_table(&p, end, &t->wq[l], D, D) ||
		    load_table(&p, end, &t->wk[l], D, D) ||
		    load_table(&p, end, &t->wv[l], D, D) ||
		    load_table(&p, end, &t->wo[l], D, D) ||
		    load_gains(&p, end, &t->g2[l], D) ||
		    load_table(&p, end, &t->f1[l], HID, D) ||
		    load_table(&p, end, &t->f2[l], D, HID))
			goto bad;
	}
	if (load_gains(&p, end, &t->gf, D))
		goto bad;
	if (p != end) {
		if (err && errn)
			snprintf(err, errn, "Tiny 2.1 file has the wrong size");
		goto bad2;
	}
	work = 0;
	for (l = 0; l < L; l++) {
		t->kc[l] = (signed char *)malloc((size_t)T21_CTX * (size_t)D);
		t->vc[l] = (signed char *)malloc((size_t)T21_CTX * (size_t)D);
		t->ks[l] = (float *)malloc(T21_CTX * sizeof(float));
		t->vs[l] = (float *)malloc(T21_CTX * sizeof(float));
		if (!t->kc[l] || !t->vc[l] || !t->ks[l] || !t->vs[l])
			goto bad;
		work += (size_t)T21_CTX * (size_t)D * 2 + T21_CTX * sizeof(float) * 2;
	}
	t->bx = (float *)malloc((size_t)D * sizeof(float));
	t->bh = (float *)malloc((size_t)D * sizeof(float));
	t->bq = (float *)malloc((size_t)D * sizeof(float));
	t->bt = (float *)malloc((size_t)D * sizeof(float));
	t->ba = (float *)malloc((size_t)D * sizeof(float));
	t->bm = (float *)malloc((size_t)HID * sizeof(float));
	t->bs = (float *)malloc(T21_CTX * sizeof(float));
	t->score = (float *)malloc(T21_VOCAB * sizeof(float));
	if (!t->bx || !t->bh || !t->bq || !t->bt || !t->ba || !t->bm || !t->bs || !t->score)
		goto bad;
	work += (5 * (size_t)D + (size_t)HID + T21_CTX + T21_VOCAB) * sizeof(float);
	t->work_bytes = work;
	return t;
bad:
	if (err && errn && !err[0])
		snprintf(err, errn, "Tiny 2.1 file is damaged or too short");
bad2:
	tiny21_close(t);
	return NULL;
}

Tiny21 *tiny21_open_file(const char *path, char *err, size_t errn)
{
	FILE *f;
	uint8_t *b = NULL;
	long n;
	Tiny21 *t;

	f = fopen(path, "rb");
	if (!f) {
		if (err && errn)
			snprintf(err, errn, "cannot open %s", path);
		return NULL;
	}
	if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
		fclose(f);
		if (err && errn)
			snprintf(err, errn, "cannot read %s", path);
		return NULL;
	}
	b = (uint8_t *)malloc((size_t)n);
	if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
		free(b);
		fclose(f);
		if (err && errn)
			snprintf(err, errn, "cannot read %s", path);
		return NULL;
	}
	fclose(f);
	t = tiny21_open_mem(b, (size_t)n, err, errn);
	free(b);
	return t;
}

void tiny21_close(Tiny21 *t)
{
	int l;

	if (!t)
		return;
	free_table(&t->emb);
	free_table(&t->pos);
	for (l = 0; l < MAXL; l++) {
		free_table(&t->wq[l]);
		free_table(&t->wk[l]);
		free_table(&t->wv[l]);
		free_table(&t->wo[l]);
		free_table(&t->f1[l]);
		free_table(&t->f2[l]);
		free(t->g1[l]);
		free(t->g2[l]);
		free(t->kc[l]);
		free(t->vc[l]);
		free(t->ks[l]);
		free(t->vs[l]);
	}
	free(t->gf);
	free(t->bx);
	free(t->bh);
	free(t->bq);
	free(t->bt);
	free(t->ba);
	free(t->bm);
	free(t->bs);
	free(t->score);
	free(t);
}

void tiny21_set_creativity(Tiny21 *t, int c)
{
	if (!t)
		return;
	if (c < 0)
		c = 0;
	if (c > 9)
		c = 9;
	t->creativity = c;
}

int tiny21_creativity(const Tiny21 *t)
{
	return t ? t->creativity : 0;
}

void tiny21_set_seed(Tiny21 *t, uint64_t seed)
{
	if (t)
		t->rng = seed ? seed : 1;
}

int tiny21_clean(const char *line, char *q, int qcap)
{
	int i, n = 0, lower = 0, upper = 0, cap;

	if (!line || !q || qcap < 2)
		return 0;
	cap = qcap - 1;
	if (cap > T21_MAXQ)
		cap = T21_MAXQ;
	for (i = 0; line[i] && n < cap; i++)
		if (line[i] >= 32 && line[i] <= 126)
			q[n++] = line[i];
	while (n > 0 && q[n - 1] == ' ')
		n--;
	q[n] = 0;
	for (i = 0; i < n; i++) {
		if (q[i] >= 'a' && q[i] <= 'z')
			lower++;
		if (q[i] >= 'A' && q[i] <= 'Z')
			upper++;
	}
	if (upper > 0 && lower == 0)
		for (i = 0; i < n; i++)
			if (q[i] >= 'A' && q[i] <= 'Z')
				q[i] = (char)(q[i] + ('a' - 'A'));
	return n;
}

int tiny21_think(Tiny21 *t, const char *q, char *out, int outcap,
                 tiny21_letter_fn on_letter, void *user, double *secs,
                 double *first_secs)
{
	int p = 0, tok, letters = 0;
	uint64_t t0, first = 0, t1;

	if (secs)
		*secs = 0;
	if (first_secs)
		*first_secs = 0;
	if (!t || !q || !out || outcap < 2)
		return -1;
	t0 = now_ns();
	for (; q[p]; p++) {
		if (p >= T21_CTX - 2)
			break;
		if (q[p] < 32 || q[p] > 126)
			continue;
		step(t, q[p] - 30, p);
	}
	if (p >= T21_CTX - 1) {
		out[0] = 0;
		return 0;
	}
	step(t, 1, p);
	p++;
	for (; p < T21_CTX; p++) {
		tok = pick(t);
		if (tok <= 1)
			break;
		if (letters + 1 >= outcap)
			break;
		out[letters++] = (char)(tok + 30);
		if (!first)
			first = now_ns();
		if (on_letter)
			on_letter(tok + 30, user);
		step(t, tok, p);
	}
	out[letters] = 0;
	t1 = now_ns();
	if (secs)
		*secs = (double)(t1 - t0) / 1e9;
	if (first_secs)
		*first_secs = first ? (double)(first - t0) / 1e9 : 0;
	return letters;
}

int tiny21_dim(const Tiny21 *t) { return t ? t->D : 0; }
int tiny21_layers(const Tiny21 *t) { return t ? t->L : 0; }
int tiny21_hidden(const Tiny21 *t) { return t ? t->HID : 0; }
size_t tiny21_file_bytes(const Tiny21 *t) { return t ? t->file_bytes : 0; }
size_t tiny21_work_bytes(const Tiny21 *t) { return t ? t->work_bytes : 0; }
