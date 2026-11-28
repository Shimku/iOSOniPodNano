/* Host check: generate with the NanoLLM engine and print the text. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/llm.h"
static int cb(const char *p, int n, double tps, void *u) { (void)n; (void)u; fputs(p, stdout); fflush(stdout); *(double *)u = tps; return 0; }
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s model.bin tokenizer.bin [prompt] [steps] [temp] [kv16] [maxseq]\n", argv[0]); return 2; }
    char err[128];
    int kv16 = argc > 6 ? atoi(argv[6]) : 1, maxseq = argc > 7 ? atoi(argv[7]) : 0;
    llm_t *m = llm_open(argv[1], argv[2], kv16, maxseq, err, sizeof err);
    if (!m) { printf("ERROR: %s\n", err); return 1; }
    llm_info_t in; llm_info(m, &in);
    fprintf(stderr, "dim=%d layers=%d vocab=%d seq=%d gs=%d model=%zu heap=%zu kv=%zu\n", in.dim, in.n_layers, in.vocab_size, in.seq_len, in.group_size, in.model_bytes, in.heap_bytes, in.kv_bytes);
    double tps = 0;
    int n = llm_generate(m, argc > 3 ? argv[3] : "", argc > 4 ? atoi(argv[4]) : 256, argc > 5 ? atof(argv[5]) : 0.0f, 0.9f, 42, cb, &tps);
    fprintf(stderr, "\n[%d tokens, %.1f tok/s]\n", n, tps);
    llm_close(m);
    return 0;
}
