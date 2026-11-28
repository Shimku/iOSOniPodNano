/* NanoLLM engine: llama2.c-style int8 (Q8_0) transformer inference sized for a
 * 64 MB iPod nano running iOS. Weights are mmap'd read-only (clean file pages
 * the kernel can drop and re-read), the token table is dequantized one row at a
 * time, and the KV cache can be kept in fp16 to halve its size. */
#ifndef NANOLLM_H
#define NANOLLM_H
#include <stdint.h>
#include <stddef.h>

typedef struct llm llm_t;

typedef struct {
    int dim, hidden_dim, n_layers, n_heads, n_kv_heads, vocab_size, seq_len;
    int group_size;
    size_t model_bytes;     /* mmap'd weight file */
    size_t heap_bytes;      /* malloc'd run state + tokenizer */
    size_t kv_bytes;        /* part of heap_bytes */
} llm_info_t;

/* Return 0 to keep going, nonzero to stop. piece is UTF-8 text for one token. */
typedef int (*llm_token_cb)(const char *piece, int n_generated, double tok_per_s, void *user);

/* kv_fp16: store the KV cache as fp16. max_seq: 0 = model's seq_len, else cap.
 * On failure returns NULL and writes a readable reason into err. */
llm_t *llm_open(const char *model_path, const char *tokenizer_path,
                int kv_fp16, int max_seq, char *err, size_t errlen);
void llm_close(llm_t *m);
void llm_info(const llm_t *m, llm_info_t *out);

/* Generates up to steps tokens (including the prompt) and calls cb per token.
 * Returns the number of tokens generated, or -1 on a bad argument. */
int llm_generate(llm_t *m, const char *prompt, int steps, float temperature,
                 float topp, uint64_t seed, llm_token_cb cb, void *user);
double llm_now(void);
#endif
