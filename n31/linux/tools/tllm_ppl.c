/* SPDX-License-Identifier: MIT
 *
 * tllm_ppl: computer-side checks of the Tiny LLM engine (the same tllm.c
 * the iPod runs, built for the computer).
 *
 *   tllm_ppl ppl MODEL STORIES N   perplexity over the first N stories of
 *                                  a TinyStories text file (stories split
 *                                  at <|endoftext|>; the first, cut-off one
 *                                  is skipped; each story is cut at 255
 *                                  tokens). Lower is better.
 *   tllm_ppl same MODEL            greedy stories with the whole file in
 *                                  memory, then with the layers streamed
 *                                  through a fetch function, then streamed
 *                                  with the prompt run one layer at a time
 *                                  (pf_x); all checksums must match.
 *
 * Build: cc -O2 -DTLLM_MAX_PROMPT=1024 -I<tllm dir> tllm_ppl.c tllm.c -lm
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tllm.h"

static uint8_t *slurp(const char *p, uint32_t *n)
{
    FILE *f = fopen(p, "rb");
    uint8_t *b;
    long len;
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    b = malloc((size_t)len + 1);
    if (!b || fread(b, 1, (size_t)len, f) != (size_t)len) { perror(p); exit(1); }
    fclose(f);
    b[len] = 0;
    *n = (uint32_t)len;
    return b;
}

static Tllm T;

static void open_whole(const uint8_t *file, uint32_t n)
{
    TllmInfo in;
    uint8_t *w;
    int rc = tllm_check(file, n, &in);
    if (rc) { fprintf(stderr, "check: %d\n", rc); exit(1); }
    w = calloc(1, in.work_bytes);
    rc = tllm_open_split(&T, file, n, w, in.work_bytes);
    if (rc) { fprintf(stderr, "open: %d\n", rc); exit(1); }
}

/* streaming: each layer copied into one buffer, as the iPod reads it */
struct sctx { const uint8_t *file; uint8_t *buf; TllmInfo in; unsigned long fetches; };

static const uint8_t *fetch(void *c, uint32_t l)
{
    struct sctx *s = c;
    uint32_t off, n;
    tllm_layer_span(&s->in, l, &off, &n);
    memset(s->buf, 0xA5, n);
    memcpy(s->buf, s->file + off, n);
    s->fetches++;
    return s->buf;
}

static uint32_t greedy(const char *prompt)
{
    int r;
    tllm_begin(&T, prompt, 1, 0.0f, 0.9f, 120);
    while ((r = tllm_step(&T)) != TLLM_DONE)
        if (r == TLLM_ERROR) { fprintf(stderr, "fetch failed\n"); exit(1); }
    return T.chk;
}

int main(int argc, char **argv)
{
    uint32_t n;
    uint8_t *file;
    if (argc < 3) { fprintf(stderr, "usage: see the top of tllm_ppl.c\n"); return 2; }
    file = slurp(argv[2], &n);
    if (!strcmp(argv[1], "same")) {
        static const char *P[] = { "", "Once upon a time, there was a little dog", "Lily wanted a red ball" };
        struct sctx s;
        uint32_t a[3], b[3], off, pn, i;
        uint8_t *w, *post;
        open_whole(file, n);
        for (i = 0; i < 3; i++) a[i] = greedy(P[i]);
        memset(&s, 0, sizeof s);
        s.file = file;
        tllm_check(file, n, &s.in);
        tllm_layer_span(&s.in, 0, &off, &pn);
        s.buf = malloc(pn);
        tllm_layer_span(&s.in, s.in.n_layers, &off, &pn);
        post = malloc(pn);
        memcpy(post, file + off, pn);
        w = calloc(1, s.in.work_bytes);
        if (tllm_open_stream(&T, file, post, n, w, s.in.work_bytes, fetch, &s)) { fprintf(stderr, "open_stream\n"); return 1; }
        for (i = 0; i < 3; i++) b[i] = greedy(P[i]);
        for (i = 0; i < 3; i++)
            printf("story %u: whole %08x streamed %08x %s\n", i, a[i], b[i], a[i] == b[i] ? "same" : "DIFFERENT");
        printf("layer fetches: %lu\n", s.fetches);
        /* again with the prompt run one layer at a time */
        s.fetches = 0;
        T.pf_x = malloc(TLLM_MAX_PROMPT * s.in.dim * sizeof(float));
        for (i = 0; i < 3; i++) b[i] = greedy(P[i]);
        printf("prompt in one pass per layer:\n");
        for (i = 0; i < 3; i++)
            printf("story %u: whole %08x streamed %08x %s\n", i, a[i], b[i], a[i] == b[i] ? "same" : "DIFFERENT");
        printf("layer fetches: %lu\n", s.fetches);
        return memcmp(a, b, sizeof a) != 0;
    }
    if (!strcmp(argv[1], "ppl") && argc == 5) {
        uint32_t tn, stories = 0, want = (uint32_t)atoi(argv[4]);
        char *text = (char *)slurp(argv[3], &tn), *p, *e;
        double nll = 0;
        unsigned long toks = 0;
        open_whole(file, n);
        T.score = 1;
        p = strstr(text, "<|endoftext|>");
        while (p && stories < want) {
            char *q;
            p += 13;
            while (*p == '\n' || *p == ' ') p++;
            e = strstr(p, "<|endoftext|>");
            if (!e) break;
            for (q = e; q > p && (q[-1] == '\n' || q[-1] == ' '); q--) {}
            *q = 0;
            tllm_begin(&T, p, 1, 0.0f, 0.9f, 256);
            while (T.pos < T.n_prompt - 1) {
                int r = tllm_step(&T);
                if (r == TLLM_TOKEN && T.is_prompt) {
                    /* logits predicted prompt[pos] (pos already moved on) */
                    const float *lg = T.logits;
                    float mx = lg[0];
                    double sum = 0;
                    uint32_t j;
                    for (j = 1; j < T.info.vocab; j++) if (lg[j] > mx) mx = lg[j];
                    for (j = 0; j < T.info.vocab; j++) sum += exp((double)(lg[j] - mx));
                    nll += -((double)(lg[T.prompt[T.pos]] - mx) - log(sum));
                    toks++;
                } else if (r != TLLM_BUSY) {
                    break;
                }
            }
            stories++;
            p = e;
        }
        printf("%s: %u stories, %lu tokens, perplexity %.4f\n", argv[2], stories, toks, exp(nll / (double)toks));
        return 0;
    }
    fprintf(stderr, "usage: see the top of tllm_ppl.c\n");
    return 2;
}
