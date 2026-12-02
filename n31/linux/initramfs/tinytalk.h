/* SPDX-License-Identifier: MIT */
/* Engine for TinyTalk 2 (TheREZOR/TinyTalk-2: GPT-Neo, 8 layers x 256) in
 * the TTK2 file made by tools/tinytalk2.py. The code is new (MIT); the
 * weights keep their own licence, CC BY-NC-SA 4.0, and are not in git.
 *
 * It talks the way the model was trained: "User: <message>\nBot:", the
 * reply, <|endoftext|>, then the next "\nUser: ...". The conversation is
 * kept (multi-turn) as long as it fits the model's 256 tokens; older turns
 * are dropped first. */
#ifndef TINYTALK_H
#define TINYTALK_H

#include <stddef.h>
#include <stdint.h>

#define TT_MAGIC  "TTK2"
#define TT_MAXCTX 256

typedef struct TinyTalk TinyTalk;

/* Called with each piece of the reply as it is written (not NUL-terminated). */
typedef void (*tinytalk_text_fn)(const char *s, int n, void *user);

TinyTalk *tinytalk_open_file(const char *path, char *err, size_t errn);
TinyTalk *tinytalk_open_mem(uint8_t *blob, size_t size, char *err, size_t errn); /* takes the blob */
void      tinytalk_close(TinyTalk *t);

/* 0: always the likeliest token; otherwise the temperature (the model
 * card's 0.8 is the default), with top-p 0.9 */
void      tinytalk_set_temperature(TinyTalk *t, float temp);
float     tinytalk_temperature(const TinyTalk *t);
void      tinytalk_set_seed(TinyTalk *t, uint64_t seed);

/* forget the conversation */
void      tinytalk_reset(TinyTalk *t);

/* One turn: the user's message in, the bot's reply out (NUL-terminated,
 * leading space dropped). max_tokens 0 means 60. Returns the reply's
 * length, or -1 on error. *secs: wall time; *first_secs: until the first
 * piece (the prompt's own pass). */
int       tinytalk_reply(TinyTalk *t, const char *message, char *out, int outcap, int max_tokens,
                         tinytalk_text_fn on_text, void *user, double *secs, double *first_secs);

/* tokens of the conversation now kept (of TT_MAXCTX) */
int       tinytalk_tokens(const TinyTalk *t);

/* tests: the token ids of text (GPT-2 byte-level BPE as tools/tinytalk2.py
 * does it); the logits after one forward pass over ids (vocab floats) */
int       tinytalk_encode(const TinyTalk *t, const char *text, int *ids, int cap);
int       tinytalk_logits(TinyTalk *t, const int *ids, int n, float *out);

int       tinytalk_vocab(const TinyTalk *t);
int       tinytalk_layers(const TinyTalk *t);
int       tinytalk_dim(const TinyTalk *t);
size_t    tinytalk_file_bytes(const TinyTalk *t);
size_t    tinytalk_work_bytes(const TinyTalk *t);

#endif
