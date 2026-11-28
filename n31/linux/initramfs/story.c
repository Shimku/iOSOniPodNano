/* SPDX-License-Identifier: MIT */
/*
 * story: Tiny LLM as a Linux program. Tells a short story with the 260K
 * TinyStories model, using nano7kit's Tiny LLM engine (tllm.c, MIT, fetched
 * at build time at a fixed commit) and the same settings as the Tiny LLM
 * app. The model file (/usr/share/tinyllm/model.bin) is made at build time
 * by nano7kit's mkmodel.py from karpathy/tinyllamas stories260K.
 *   story                     a story from nothing
 *   story Once upon a time    a story that starts with these words
 *   story -m FILE ...         use another model file
 * Without -m, the model the Tiny LLM app keeps on the iPod
 * (/mnt/ipod/Apps/Data/TinyLLM/model.bin, read-only through the iPod's
 * storage) is used when it is there and fits in memory; otherwise the small
 * model built into Linux.
 * Words appear as they are made; the speed is shown at the end.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <time.h>
#include <unistd.h>
#include "tllm.h"

#define MODEL      "/usr/share/tinyllm/model.bin"
#define IPOD_MODEL "/mnt/ipod/Apps/Data/TinyLLM/model.bin"

static const char *const err[] = { "ok", "not a model file", "wrong version", "bad shape",
    "wrong size", "damaged (CRC)", "not enough memory", "tokenizer damaged" };

/* Opens and checks a model file. With need_fit, a model whose weights and
 * work memory do not fit in the free memory is turned down (its weights are
 * read from the file again and again otherwise, which is very slow). */
static int load(const char *path, int need_fit, Tllm *t, TllmInfo *info)
{
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return -1;
    const uint8_t *file = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (file == MAP_FAILED) return -1;
    int rc = tllm_check(file, (uint32_t)st.st_size, info);
    if (!rc && need_fit) {
        struct sysinfo si;
        uint64_t free_b = sysinfo(&si) ? 0 : ((uint64_t)si.freeram + si.bufferram) * si.mem_unit;
        if ((uint64_t)info->file_bytes + info->work_bytes + (4u << 20) > free_b) {
            fprintf(stderr, "story: %s needs %u MB, %u MB free; using the built-in model\n",
                    path, (unsigned)((info->file_bytes + info->work_bytes) >> 20),
                    (unsigned)(free_b >> 20));
            munmap((void *)file, (size_t)st.st_size);
            return -1;
        }
    }
    uint8_t *work = rc ? NULL : malloc(info->work_bytes);
    if (!rc && !work) rc = TLLM_E_ARENA;
    if (!rc) rc = tllm_open_split(t, file, info->file_bytes, work, info->work_bytes);
    if (rc) {
        fprintf(stderr, "story: model %s: %s\n", path, rc < 8 ? err[rc] : "error");
        free(work);
        munmap((void *)file, (size_t)st.st_size);
    }
    return rc;
}

static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

int main(int argc, char **argv)
{
    char prompt[TLLM_MAX_PROMPT * 2] = "";
    const char *path = NULL;
    int i = 1;
    if (argc > 2 && !strcmp(argv[1], "-m")) { path = argv[2]; i = 3; }
    for (int first = i; i < argc; i++) {
        if (strlen(prompt) + strlen(argv[i]) + 2 >= sizeof prompt) break;
        if (i > first) strcat(prompt, " ");
        strcat(prompt, argv[i]);
    }
    static Tllm t;
    TllmInfo info;
    if (path) {
        if (load(path, 0, &t, &info)) {
            fprintf(stderr, "story: cannot use %s\n", path);
            return 1;
        }
    } else if (!access(IPOD_MODEL, R_OK) && !load(IPOD_MODEL, 1, &t, &info)) {
        path = IPOD_MODEL;
    } else if (load(MODEL, 0, &t, &info)) {
        fprintf(stderr, "story: cannot use %s\n", MODEL);
        return 1;
    } else {
        path = MODEL;
    }
    fprintf(stderr, "[model: %s]\n", path);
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
