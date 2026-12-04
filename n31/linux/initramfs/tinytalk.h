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

/* tokens of the conversation now kept (of TT_MAXCTX); tokens in the last reply */
int       tinytalk_tokens(const TinyTalk *t);
int       tinytalk_last_tokens(const TinyTalk *t);

/* Checks for "selftest": the file in RAM against its CRCs from when it was
 * read (which 256 KB part changed, and its physical address), one forward
 * pass three times (identical?), and the greedy reply to "what sound does a
 * dog make?" (a computer: "A dog says woof!"). The report goes to rep, its
 * last line "SELFTEST OK" or "SELFTEST FAILED". The conversation is kept.
 * expect_sum: the forward pass's sum to expect (0: not compared); it holds
 * for one file and one build only. Returns 0 if all is well, 1 if not, -1
 * on error. tinytalk_file_crc: the CRC-32 stored at the end of the file. */
int       tinytalk_selftest(TinyTalk *t, uint32_t expect_sum, char *rep, int cap);
uint32_t  tinytalk_file_crc(const TinyTalk *t);

/* Before each reply (Chat calls it): the file in RAM against quick sums from
 * when it was read; if a part changed it is read again from the file into
 * the same place. Returns the number of parts that had changed (0: all
 * well), -1 if reading it again failed. tinytalk_reloads: how many times. */
int       tinytalk_check_memory(TinyTalk *t);
int       tinytalk_reloads(const TinyTalk *t);
/* 1 if the file is locked in RAM (mlock: never swapped out) */
int       tinytalk_locked(const TinyTalk *t);
/* 1: whole-number dot products (SMLAD on ARM; the default), 0: float
 * through the VFP as before 4 Dec (TINYTALK_FLOAT=1 in the environment
 * starts that way). Switching drops the cache (it is built again). */
int       tinytalk_integer(const TinyTalk *t);
void      tinytalk_set_integer(TinyTalk *t, int on);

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
