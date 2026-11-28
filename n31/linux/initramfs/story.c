/* SPDX-License-Identifier: MIT */
/*
 * story: Tiny LLM as a Linux program. Tells a short story with the 260K
 * TinyStories model, using nano7kit's Tiny LLM engine (tllm.c, MIT, fetched
 * at build time at a fixed commit) and the same settings as the Tiny LLM
 * app. The model file (/usr/share/tinyllm/model.bin) is made at build time
 * by nano7kit's mkmodel.py from karpathy/tinyllamas stories260K.
 *   story                     a story from nothing
 *   story Once upon a time    a story that starts with these words
 * Words appear as they are made; the speed is shown at the end.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "tllm.h"

#define MODEL "/usr/share/tinyllm/model.bin"

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

int main(int argc, char **argv)
{
    static const char *const err[] = { "ok", "not a model file", "wrong version", "bad shape",
        "wrong size", "damaged (CRC)", "not enough memory", "tokenizer damaged" };
    char prompt[TLLM_MAX_PROMPT * 2] = "";
    for (int i = 1; i < argc; i++) {
        if (strlen(prompt) + strlen(argv[i]) + 2 >= sizeof prompt) break;
        if (i > 1) strcat(prompt, " ");
        strcat(prompt, argv[i]);
    }
    int fd = open(MODEL, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) { perror(MODEL); return 1; }
    const uint8_t *file = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (file == MAP_FAILED) { perror("mmap"); return 1; }
    TllmInfo info;
    int rc = tllm_check(file, (uint32_t)st.st_size, &info);
    static Tllm t;
    uint8_t *work = rc ? NULL : malloc(info.work_bytes);
    if (!rc && !work) rc = TLLM_E_ARENA;
    if (!rc) rc = tllm_open_split(&t, file, info.file_bytes, work, info.work_bytes);
    if (rc) { fprintf(stderr, "story: model %s\n", rc < 8 ? err[rc] : "error"); return 1; }
    setvbuf(stdout, 0, _IONBF, 0);
    /* the Tiny LLM app's settings: temperature 0.9, top-p 0.9, 256 positions */
    tllm_begin(&t, prompt, (now_us() << 16) ^ (uint64_t)getpid() ^ 1u, 0.9f, 0.9f, 256);
    uint64_t t0 = now_us();
    int r;
    while ((r = tllm_step(&t)) != TLLM_DONE)
        if (r == TLLM_TOKEN) fputs(t.piece, stdout);
    double s = (double)(now_us() - t0) / 1e6;
    printf("\n[%d tokens in %.1f s, %.1f tokens/s, model %u x %u layers]\n", t.generated, s,
           s > 0 ? t.generated / s : 0.0, info.dim, info.n_layers);
    return 0;
}
