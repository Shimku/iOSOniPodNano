// SPDX-License-Identifier: MIT
/*
 * llm: type a prompt on the on-screen keyboard, Tiny LLM writes on from
 * it, word by word, with the speed shown after each answer. Runs in term
 * (the Chat tile on the home screen starts "term llm"; busybox already
 * has a "chat" command, for modems).
 *
 * The models are TinyStories models (karpathy/tinyllamas, MIT): they write
 * children's stories, so "chat" here means the model carries on from what
 * you typed; it does not follow instructions or remember earlier turns.
 *
 * Model files: nano7kit's Tiny LLM format, version 1 (all int8), version 2
 * (the same with the embedding table in 4 bits, from tools/emb4.py; the
 * 42M model only fits the rule that way) or version 3 (every matrix in 4
 * bits, from tools/q4all.py).
 *
 * Streamed models (the 110M): a model too big for memory can still run if
 * everything but its layers fits: the embedding table, the tokenizer, the
 * work memory (with the key/value cache) and one layer buffer stay in
 * memory, and each layer's weights are read from flash again for every
 * word (read-only, straight from the read-only FTL, no copies kept in the
 * page cache). As many whole layers as fit under the same 3 MB rule stay
 * in memory too and are not read again. The prompt goes through one layer
 * at a time, so each layer is read once for the whole prompt. This is
 * slow (every word reads tens of MB), so Chat never picks a streamed model
 * by itself: it offers it, and you type "big model" to use it ("small
 * model" goes back). The whole file is read once when it is opened to
 * check its CRC.
 *
 * Which model: the biggest Tiny LLM model file in /mnt/ipod/Apps/Data/TinyLLM/
 * (the Tiny LLM app's folder on the iPod, read-only) that fits in memory,
 * else the small 260K model built into Linux. "Fits" is the low-memory
 * rule Doom uses: the model file, its work memory and 3 MB to spare must
 * all be free before it is opened (MemAvailable plus the kernel's
 * per-CPU free lists, after dropping cached files, which the kernel could
 * drop anyway). The model is then locked in
 * memory so it is never read from flash twice. Models that do not fit
 * are named and skipped. When a model was asked for (llm -m FILE), or the
 * iPod has models and none fits, a full-screen "Not enough memory" page
 * says what was needed and what is free; Play then uses the built-in model,
 * Home goes back.
 *
 *   llm                  pick as above
 *   llm -m FILE         this model only
 *   llm -l               list the models found and whether they fit
 *   llm -p TEXT          one answer to TEXT, no keyboard (tests, serial shell)
 *   llm -e ENGINE        plain, vfp or neon (default: the fastest the CPU has)
 *   llm -s SEED -t TEMP  fixed random seed and temperature (0: greedy)
 *   llm -k               print a checksum of the model's state after every
 *                        token, to compare the engines bit for bit
 *   llm -S               with -m: stream the layers (also when the whole
 *                        model would fit); without -S, a model that does
 *                        not fit whole gets the "Not enough memory" page
 *   llm -R N             keep at most N layers in memory when streaming
 *   llm -a               streaming: read the next layer ahead in a thread
 *   llm -b               streaming: read through the page cache (dropped
 *                        after each read) instead of O_DIRECT
 *   llm -n N             stop each answer after N words (streamed models
 *                        stop after 60 unless -n says otherwise)
 *   llm -v               streaming: print every flash read (offset, size)
 *
 * The engine (tllm.c) is built three times (see the Makefile): plain (soft
 * float), vfp (VFPv4 for its float parts) and neon (also NEON for the
 * integer dot products). The kernel says which the CPU can run (HWCAP).
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "tllm.h"
#include "tiny21.h"
#include "tinytalk.h"
#include "ui.h"

#define BUILTIN   "/usr/share/tinyllm/model.bin"
#define IPOD_DIR  "/mnt/ipod/Apps/Data/TinyLLM"
#define T21_BUILTIN "/usr/share/tiny21/TINY.BIN"
/* TinyTalk 2 (TheREZOR/TinyTalk-2, CC BY-NC-SA 4.0): made on the Mac by
 * tools/tinytalk2.py convert, copied to the iPod; not in Linux (20 MB) */
#define TT_IPOD "/mnt/ipod/Apps/Data/TinyTalk/TINYTALK2.BIN"
#define T21_IPOD    "/mnt/ipod/Apps/Data/Tiny21/TINY.BIN"
/* The low-memory rule: 3 MB left over after the model and its work memory.
 * It was 6 MB (Doom's rule). On the iPod (1 Dec, 62 MB Linux with the
 * Android and Sailfish tiles) llm saw 41.4 to 42.6 MB free and the 42M
 * (4-bit table) model needs 37.6 MB, so 6 MB never fitted there. 3 MB
 * was run in NanoEmu with the free memory held down to the iPod's figure
 * (tests/chat_mem_emu.py): two full stories, no out-of-memory kill. */
#define SPARE_KB  (3u * 1024u)
#define MAXM      16

/* When llm runs in term (on a pseudo terminal), its status lines and
 * answers are also written to the serial console, for a serial cable and
 * the emulator test. */
static int con = -1;

static void say(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	fflush(stdout);
	if (con >= 0) {
		va_start(ap, fmt);
		vdprintf(con, fmt, ap);
		va_end(ap);
	}
}

/* Tiny 2.1 (question in, reply out). Default when Chat is opened. Story
 * models are still here: type "story model". */
static Tiny21 *t21;
static char t21_path[300];
static int t21_mode = 1;	/* interactive Chat starts on Tiny 2.1 if it loaded */
static int t21_creativity;	/* 0 = greedy, the default */

static void t21_letter(int c, void *user)
{
	char b[2] = { (char)c, 0 };

	(void)user;
	say("%s", b);
}

static int open_tiny21(void)
{
	char err[200];
	const char *paths[] = { T21_IPOD, T21_BUILTIN, NULL };
	int i;

	if (t21)
		return 0;
	for (i = 0; paths[i]; i++) {
		t21 = tiny21_open_file(paths[i], err, sizeof(err));
		if (t21) {
			snprintf(t21_path, sizeof(t21_path), "%s", paths[i]);
			tiny21_set_creativity(t21, t21_creativity);
			return 0;
		}
		if (err[0] && access(paths[i], F_OK) == 0)
			say("llm: Tiny 2.1 file %s not used: %s\n", paths[i], err);
	}
	say("llm: Tiny 2.1 not loaded: %s\n", err[0] ? err : "no file");
	return -1;
}

static void close_tiny21(void)
{
	tiny21_close(t21);
	t21 = NULL;
	t21_path[0] = 0;
}

/* TinyTalk 2: small talk with memory of the chat. Default in Chat when its
 * file is on the iPod and fits in memory (file + work + the spare rule). */
/* 1 when the cursor is at the start of a line because the terminal echoed
 * the typed line (Chat's loop): a reply then needs no newline of its own */
static int fresh_line;

static TinyTalk *tt;
static int tt_mode;
static float tt_temp = 0.8f;	/* the model card's; "creativity" sets it too */

static void tt_text(const char *s, int n, void *user)
{
	(void)user;
	say("%.*s", n, s);
}

static int open_tinytalk(unsigned long avail_kb, unsigned spare_kb)
{
	struct stat st;
	char err[200];
	unsigned long need_kb;

	if (tt)
		return 0;
	if (stat(TT_IPOD, &st))
		return -1;
	/* tinytalk-vfp.o uses VFP instructions (see the Makefile) */
	if (!(getauxval(AT_HWCAP) & (1ul << 16))) {	/* asm/hwcap.h HWCAP_VFPv4 */
		say("llm: TinyTalk 2 needs the CPU's VFPv4, which the kernel does not report: not loaded\n");
		return -1;
	}
	/* the file, its k/v cache and buffers (about 4.3 MB) and the spare */
	need_kb = (unsigned long)(st.st_size / 1024) + 4400;
	if (need_kb + spare_kb > avail_kb) {
		say("llm: TinyTalk 2 needs %lu KB + %u KB to spare, %lu KB available: not loaded\n",
		    need_kb, spare_kb, avail_kb);
		return -1;
	}
	tt = tinytalk_open_file(TT_IPOD, err, sizeof(err));
	if (!tt) {
		say("llm: TinyTalk 2 file %s not used: %s\n", TT_IPOD, err);
		return -1;
	}
	tinytalk_set_temperature(tt, tt_temp);
	return 0;
}

static void answer_tinytalk(const char *line)
{
	char out[600];
	double secs = 0, first = 0;
	int n;

	if (!tt || !line[0])
		return;
	if (!fresh_line)
		printf("\n");
	fresh_line = 0;
	/* the model in RAM against its sums from when it was read: on the iPod
	 * (4 Dec) the answers were muddled where the same file answered well in
	 * the emulator; a changed part is read again and said here */
	int bad = tinytalk_check_memory(tt);
	if (bad)
		say("[the model in memory had changed (%d parts): %s]\n", bad < 0 ? 0 : bad,
		    bad < 0 ? "reading it again FAILED" : "read again from the iPod");
	n = tinytalk_reply(tt, line, out, sizeof(out), 60, tt_text, NULL, &secs, &first);
	if (n < 0) {
		say("\nllm: TinyTalk 2 failed to answer\n");
		return;
	}
	/* tokens a second after the first piece: the writing speed (the first
	 * piece also reads the message in) */
	int nt = tinytalk_last_tokens(tt);
	say("\n[%d letters in %.1f s; first after %.2f s; %.1f tokens/s; chat %d of %d tokens]\n", n, secs, first,
	    nt > 1 && secs > first ? (nt - 1) / (secs - first) : 0.0, tinytalk_tokens(tt), TT_MAXCTX);
}

/* a few things to say, sent by typing their number (like the preset
 * buttons in other small chat apps); "examples" lists them */
static const char *const tt_examples[] = {
	"Hi! How are you?",
	"What sound does a dog make?",
	"Tell me a joke.",
	"What is your favourite colour?",
	"Do you like music?",
	"What do you like to do for fun?",
};
#define TT_NEX ((int)(sizeof tt_examples / sizeof tt_examples[0]))

/* "selftest": see tinytalk_selftest(). NanoEmu runs this same program with
 * exact IEEE arithmetic, so its sum is what the iPod's must be too */
#define TT_FILE_CRC     0xcef368b4u	/* TINYTALK2.BIN of 2 Dec (sha256 e57eea84...), its stored CRC */
/* that file's sums in NanoEmu (tests/tinytalk_emu.py, 4 Dec), whole-number
 * and float maths: they change if tinytalk.c or musl does */
#define TT_SELFTEST_SUM       0xdd204a8eu
#define TT_SELFTEST_SUM_FLOAT 0xcfbb0c3fu
static void tt_selftest(void)
{
	static char rep[1500];
	int r = tinytalk_selftest(tt, tinytalk_file_crc(tt) == TT_FILE_CRC ? (tinytalk_integer(tt) ? TT_SELFTEST_SUM : TT_SELFTEST_SUM_FLOAT) : 0,
	                          rep, sizeof rep);

	printf("\n%s", rep);
	if (con >= 0)
		dprintf(con, "llm: selftest %d\n%s", r, rep);
}

static void tt_banner(void)
{
	/* one line on the screen (Nikita, 3 Dec: the six lines were too many);
	 * the commands are behind "help", the details go to the log only */
	printf("\nTinyTalk 2, TheREZOR, CC BY-NC-SA 4.0. Back key: exit\n");	/* under 54 columns */
	if (tt && con >= 0)
		dprintf(con, "llm: TinyTalk 2 ready (%d wide, %d layers, %d tokens, %s, %zu KB file + %zu KB work, %s, %s)\n",
		    tinytalk_dim(tt), tinytalk_layers(tt), tinytalk_vocab(tt), TT_IPOD,
		    (tinytalk_file_bytes(tt) + 1023) / 1024, (tinytalk_work_bytes(tt) + 1023) / 1024,
		    tinytalk_locked(tt) ? "locked in RAM" : "not locked", tinytalk_integer(tt) ? "whole-number maths" : "float maths");
	if (con >= 0)
		dprintf(con, "llm: ready\n");
}

/* 1 if line was a TinyTalk command */
static int tt_command(const char *line)
{
	if (!strcasecmp(line, "talk model") || !strcasecmp(line, "tinytalk") ||
	    (tt && !strcasecmp(line, "chat model"))) {
		tt_mode = 1;
		printf("\nBack to TinyTalk 2.\n");
		tt_banner();
		return 1;
	}
	if (tt_mode && (!strcasecmp(line, "new chat") || !strcasecmp(line, "forget"))) {
		tinytalk_reset(tt);
		printf("New chat: the earlier one is forgotten.\n");
		return 1;
	}
	if (tt_mode && (!strcasecmp(line, "float maths") || !strcasecmp(line, "fast maths"))) {
		tinytalk_set_integer(tt, !strcasecmp(line, "fast maths"));
		printf("Now %s.\n", tinytalk_integer(tt) ? "fast maths (whole numbers, as on 4 Dec)" : "float maths (as before 4 Dec)");
		return 1;
	}
	if (tt_mode && (!strcasecmp(line, "selftest") || !strcasecmp(line, "self test"))) {
		tt_selftest();
		return 1;
	}
	if (tt_mode && (!strcasecmp(line, "examples") || !strcasecmp(line, "presets"))) {
		for (int i = 0; i < TT_NEX; i++)
			printf("%d: %s\n", i + 1, tt_examples[i]);
		printf("Type a number to send it.\n");
		return 1;
	}
	if (tt_mode && line[0] >= '1' && line[0] < '1' + TT_NEX && !line[1]) {
		const char *ex = tt_examples[line[0] - '1'];

		printf("%s", ex);
		if (con >= 0)
			dprintf(con, "(example %c) %s\n", line[0], ex);
		fresh_line = 0;
		answer_tinytalk(ex);
		return 1;
	}
	if (tt_mode && !strncasecmp(line, "creativity", 10)) {
		const char *s = line + 10;

		while (*s == ' ' || *s == '=')
			s++;
		if (*s >= '0' && *s <= '9' && s[1] == 0) {
			tt_temp = *s == '0' ? 0.f : 0.2f + 0.1f * (*s - '0');	/* 1 -> 0.3 ... 9 -> 1.1 */
			tinytalk_set_temperature(tt, tt_temp);
			printf("Creativity %c (%s).\n", *s, *s == '0' ? "always the likeliest words" : "more varied");
			return 1;
		}
	}
	return 0;
}

static void answer_tiny21(const char *line)
{
	char q[T21_MAXQ + 1], out[T21_CTX + 1];
	double secs = 0, first = 0;
	int n;

	if (!t21)
		return;
	if (!tiny21_clean(line, q, sizeof(q)))
		return;
	if (!fresh_line)
		printf("\n");
	fresh_line = 0;
	tiny21_set_creativity(t21, t21_creativity);
	n = tiny21_think(t21, q, out, sizeof(out), t21_letter, NULL, &secs, &first);
	if (n < 0) {
		say("\nllm: Tiny 2.1 failed to answer\n");
		return;
	}
	say("\n[%d letters, %.1f letters/s; first letter after %.2f s]\n", n,
	    secs > 0 && n > 1 && (secs - first) > 0 ? (n - 1) / (secs - first) :
	    (secs > 0 && n > 0 ? n / secs : 0.0), first);
}

static void t21_banner(void)
{
	printf("\nTiny 2.1, a tiny toy: makes answers up. Back: exit\n");
	if (t21 && con >= 0)
		dprintf(con, "llm: Tiny 2.1 ready (%d wide, %d layers, %s, %zu KB file + %zu KB work)\n",
		    tiny21_dim(t21), tiny21_layers(t21), t21_path,
		    (tiny21_file_bytes(t21) + 1023) / 1024,
		    (tiny21_work_bytes(t21) + 1023) / 1024);
	if (con >= 0)
		dprintf(con, "llm: ready\n");
}

static int t21_command(const char *line)
{
	int c;

	if (!strcasecmp(line, "story model") || !strcasecmp(line, "stories") ||
	    !strcasecmp(line, "small model") || !strcasecmp(line, "big model"))
		return 0;	/* handled by the story-model loop, if that mode is on */
	if (!strcasecmp(line, "chat model") || !strcasecmp(line, "tiny 2.1") ||
	    !strcasecmp(line, "tiny21") || !strcasecmp(line, "tiny model")) {
		if (!t21 && open_tiny21()) {
			printf("Tiny 2.1 is not available.\n");
			return 1;
		}
		t21_mode = 1;
		tiny21_set_creativity(t21, t21_creativity);
		printf("\nBack to Tiny 2.1.\n");
		t21_banner();
		return 1;
	}
	if (!strncasecmp(line, "creativity", 10)) {
		const char *s = line + 10;

		while (*s == ' ' || *s == '=')
			s++;
		if (*s >= '0' && *s <= '9' && s[1] == 0) {
			c = *s - '0';
			t21_creativity = c;
			if (t21)
				tiny21_set_creativity(t21, c);
			printf("Creativity %d (%s).\n", c,
			       c == 0 ? "surest answers" : "more varied wording");
			return 1;
		}
		printf("Type: creativity 0 to 9  (0 is the surest answers).\n");
		return 1;
	}
	return 0;
}

struct model {
	char path[300];
	TllmInfo info;
	unsigned long need_kb;		/* file + work */
	unsigned long stream_kb;	/* streamed: all but the layers + buffers */
	unsigned long layer_kb;		/* one layer */
	double params;
};

static int readahead;			/* -a */
static int buffered;			/* -b */
static int trace;			/* -v: every flash read */
static int max_new = -1;		/* -n */
#define STREAM_WORDS 60			/* default answer length when streamed */

/*
 * Free pages the kernel keeps on its per-CPU lists are not counted in
 * MemFree or MemAvailable, but they are the first pages handed out. On
 * this small machine that list grows to about 4 MB after a big model has
 * run, so it is added back here (the "count:" lines in /proc/zoneinfo).
 */
static unsigned long pcp_free_kb(void)
{
	FILE *f = fopen("/proc/zoneinfo", "r");
	char line[160];
	unsigned long n, pages = 0;

	if (!f)
		return 0;
	while (fgets(line, sizeof line, f))
		if (sscanf(line, " count: %lu", &n) == 1)
			pages += n;
	fclose(f);
	return pages * (unsigned long)(sysconf(_SC_PAGESIZE) / 1024);
}

static unsigned long mem_available_kb(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char k[64];
	unsigned long v = 0, kb = 0;

	if (!f)
		return 0;
	while (fscanf(f, "%63s %lu kB", k, &v) == 2)
		if (!strcmp(k, "MemAvailable:")) {
			kb = v;
			break;
		}
	fclose(f);
	return kb + pcp_free_kb();
}

/* files read earlier (another model, a song) may still be cached; they
 * can be dropped at any time, so drop them for a true figure */
static void drop_caches(void)
{
	int fd;

	sync();
	fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
	if (fd >= 0) {
		if (write(fd, "5", 1) < 0)	/* 1: page cache, 4: no kernel note */
			(void)0;
		close(fd);
	}
}

/* reads and checks the 64-byte header only */
static int probe(const char *path, struct model *m)
{
	uint8_t h[TLLM_HEADER];
	struct stat st;
	int fd = open(path, O_RDONLY), ok;

	if (fd < 0)
		return -1;
	ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && read(fd, h, sizeof(h)) == (ssize_t)sizeof(h) &&
	     tllm_check(h, (uint32_t)st.st_size, &m->info) == TLLM_OK;
	close(fd);
	if (!ok)
		return -1;
	snprintf(m->path, sizeof(m->path), "%s", path);
	m->need_kb = ((unsigned long)m->info.file_bytes + m->info.work_bytes + 1023) / 1024;
	{
		uint32_t off0, lb, offp, pb;
		unsigned long b;

		tllm_layer_span(&m->info, 0, &off0, &lb);
		tllm_layer_span(&m->info, m->info.n_layers, &offp, &pb);
		/* pre and post parts, work, the prompt buffer, layer buffers */
		b = (unsigned long)off0 + pb + m->info.work_bytes +
		    (unsigned long)TLLM_MAX_PROMPT * m->info.dim * 4u +
		    (readahead ? 2ul : 1ul) * (lb + 8192ul);
		m->stream_kb = (b + 1023) / 1024;
		m->layer_kb = (lb + 1023) / 1024;
	}
	m->params = (double)m->info.vocab * m->info.dim + (double)m->info.n_layers *
		    (2.0 * m->info.dim * m->info.dim +
		     2.0 * m->info.dim * (m->info.dim * m->info.n_kv_heads / m->info.n_heads) +
		     3.0 * m->info.dim * m->info.hidden);
	return 0;
}

static const char *size_name(const struct model *m, char *b, size_t n)
{
	const char *v2 = m->info.version == TLLM_VERSION_EMB4 ? " (4-bit table)" :
			 m->info.version == TLLM_VERSION_Q4 ? " (4-bit)" : "";

	if (m->params >= 1e6)
		snprintf(b, n, "%.0fM%s", m->params / 1e6, v2);
	else
		snprintf(b, n, "%.0fK%s", m->params / 1e3, v2);
	return b;
}

static int by_need_desc(const void *a, const void *b)
{
	const struct model *x = a, *y = b;

	return x->need_kb < y->need_kb ? 1 : x->need_kb > y->need_kb ? -1 : 0;
}

static int find_models(struct model *ms)
{
	DIR *d = opendir(IPOD_DIR);
	struct dirent *e;
	int n = 0;

	while (d && (e = readdir(d)) && n < MAXM) {
		char p[300];

		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "%s/%s", IPOD_DIR, e->d_name);
		if (!probe(p, &ms[n]))
			n++;
	}
	if (d)
		closedir(d);
	qsort(ms, n, sizeof(*ms), by_need_desc);
	return n;
}

/* ---- the "Not enough memory" page (term hands over the screen) ---- */
static int term_pid;

static void term_signal(int s)
{
	if (term_pid > 0)
		kill(term_pid, s);
}

/* returns 1 for Play (use the built-in model), 0 for Home or Power */
static int no_memory_page(const struct model *m, unsigned long avail_kb)
{
	char a[96], b[96], c[96], name[32];
	FILE *pf = fopen("/tmp/term.pid", "r");
	int bt, r = 0;

	if (pf) {
		if (fscanf(pf, "%d", &term_pid) != 1)
			term_pid = 0;
		fclose(pf);
	}
	if (ui_open() < 0)
		return 0;
	bt = ui_input("buttons");
	term_signal(SIGUSR1);
	usleep(100000);
	ui_rect(0, 0, VW, VH, 0xff101010u);
	ui_rect(0, 0, VW, 6, 0xffffb000u);
	ui_text(16, 24, "Not enough memory", 2, 0xffffb000u, 0);
	snprintf(a, sizeof(a), "The %s Tiny LLM model needs %.1f MB", size_name(m, name, sizeof(name)),
		 m->need_kb / 1024.0);
	snprintf(b, sizeof(b), "plus %u MB to spare. Free now: %.1f MB.", SPARE_KB / 1024, avail_kb / 1024.0);
	snprintf(c, sizeof(c), "Short by %.1f MB.", ((double)m->need_kb + SPARE_KB - avail_kb) / 1024.0);
	ui_text(16, 64, a, 1, 0xffe6edf3u, VW - 32);
	ui_text(16, 80, b, 1, 0xffe6edf3u, VW - 32);
	ui_text(16, 96, c, 1, 0xffe6edf3u, VW - 32);
	ui_text(16, 124, "Nothing was loaded. Closing other programs or", 1, 0xff8b949eu, VW - 32);
	ui_text(16, 140, "restarting Linux can free memory.", 1, 0xff8b949eu, VW - 32);
	ui_text(16, 184, "Play: chat with the small built-in model", 1, 0xffe6edf3u, VW - 32);
	ui_text(16, 200, "Hold Power 1 s: back", 1, 0xffe6edf3u, VW - 32);
	ui_flush();
	for (;;) {
		struct pollfd p = { bt, POLLIN, 0 };
		struct input_event e;

		if (bt < 0 || poll(&p, 1, -1) < 0)
			break;
		if (read(bt, &e, sizeof(e)) != sizeof(e) || e.type != EV_KEY || e.value != 1)
			continue;
		if (e.code == KEY_PLAYPAUSE) {
			r = 1;
			break;
		}
		if (e.code == KEY_HOME || e.code == KEY_POWER)
			break;
	}
	ui_rect(0, 0, VW, VH, 0xff000000u);
	ui_flush();
	term_signal(SIGUSR2);
	say("llm: %s\n", r ? "using the built-in model" : "back");
	fflush(stdout);
	return r;
}

/*
 * Diagnostics for the iPod, where there is no serial cable and the USB log
 * sends nothing (3 Dec). Chat runs there, so it can show what the kernel
 * says and how the screen behaves.
 *
 * "screen test": nine stripes of 48 panel rows each (red at rows 0-47 ...
 * grey at 384-431), each with its first row number, a white line on rows 0
 * and 431, and five status lines set at the same time (mach-nano7/lcd.c
 * draws those over the panel's bottom 60 rows before every frame). A photo
 * shows which rows reach the screen and whether the status lines do: on
 * the iPod they have never been seen (3 Dec), in the emulator they always
 * are. Any button or 60 s ends it.
 */
#define LCD_STATUS "/sys/module/nano7_lcd/parameters/status"
/* "" clears the lines; sysfs drops a write of 0 bytes, so it goes as "\n"
 * (on an iPod, 3 Dec 2026, the lines stayed after the screen test) */
static void put_status(const char *s)
{
	int fd = open(LCD_STATUS, O_WRONLY);

	if (!*s)
		s = "\n";
	if (fd >= 0) {
		if (write(fd, s, strlen(s)) < 0)
			(void)0;
		close(fd);
	}
}

static void screen_test(void)
{
	static const uint32_t col[9] = { 0xffe53935u, 0xfffb8c00u, 0xfffdd835u, 0xff43a047u, 0xff00acc1u,
					 0xff1e88e5u, 0xff8e24aau, 0xffd81b60u, 0xff9e9e9eu };
	FILE *pf = fopen("/tmp/term.pid", "r");
	char lab[16];
	int bt;
	unsigned long t0;

	if (pf) {
		if (fscanf(pf, "%d", &term_pid) != 1)
			term_pid = 0;
		fclose(pf);
	}
	if (ui_open() < 0) {
		printf("screen test: /dev/fb0 is not the 240x432 32-bit panel\n");
		return;
	}
	bt = ui_input("buttons");
	term_signal(SIGUSR1);
	usleep(100000);
	for (int i = 0; i < 9; i++) {
		ui_rect(i * 48, 0, 48, VH, col[i]);
		snprintf(lab, sizeof(lab), "%d", i * 48);
		ui_text(i * 48 + 4, 8, lab, 1, 0xff000000u, 0);
		snprintf(lab, sizeof(lab), "%d", i + 1);
		ui_text(i * 48 + 16, 104, lab, 2, 0xff000000u, 0);
	}
	ui_rect(0, 0, 1, VH, 0xffffffffu);
	ui_rect(431, 0, 1, VH, 0xffffffffu);
	ui_flush();
	put_status("STATUS LINE 1 (yellow)|STATUS LINE 2|STATUS LINE 3|STATUS LINE 4|STATUS LINE 5");
	if (con >= 0)
		dprintf(con, "llm: screen test on\n");
	t0 = ui_ms();
	while (ui_ms() - t0 < 60000) {
		struct pollfd p = { bt, POLLIN, 0 };
		struct input_event e;

		if (bt < 0) {
			sleep(10);
			break;
		}
		if (poll(&p, 1, 1000) <= 0)
			continue;
		if (read(bt, &e, sizeof(e)) == sizeof(e) && e.type == EV_KEY && e.value == 1)
			break;
	}
	put_status("");
	ui_rect(0, 0, VW, VH, 0xff000000u);
	ui_flush();
	term_signal(SIGUSR2);
	printf("screen test done\n");
	fflush(stdout);
}

/* "kernel": first up to 6 lines that matter, from anywhere in the log and
 * most important first (in this order: a panic or lockup, the USB serial
 * log's own lines (dwc2's FIFO split, a "No suitable fifo"), the ARMv5
 * fix, then how the screen, the flash and the CPU started), then the
 * kernel log's last lines (the buttons' and PMU's own lines left out),
 * short enough for the screen */
static const char *const KEY_LINES[] = { "Kernel panic", "soft lockup", "dwc2", "nano7-usb", "g_serial", "gadget",
					 "armv5_ldrd", "nano7-lcd", "panel refresh", "fb565", "simple-framebuffer",
					 "fb0:", "nanda", "nano7-cpufreq", NULL };
#define NKEY 6

static void kernel_lines(int n)
{
	FILE *f = popen("dmesg 2>/dev/null", "r");
	static char ring[24][56], key[NKEY][56];
	int keyp[NKEY], keyo[NKEY];	/* priority (index in KEY_LINES), arrival */
	char l[512];
	int k = 0, total = 0, nk = 0;

	if (!f) {
		printf("kernel: dmesg did not run\n");
		return;
	}
	if (n > 24)
		n = 24;
	while (fgets(l, sizeof(l), f)) {
		char *m = l;

		if (strstr(l, "nano7-buttons") || strstr(l, "nano7 status"))
			continue;
		/* the time stamp, shortened to whole seconds */
		char *e = *m == '[' ? strchr(m, ']') : NULL;

		for (int j = 0; KEY_LINES[j]; j++)
			if (strstr(l, KEY_LINES[j])) {
				int w = nk;	/* a free place, or the least important one if it is less so */

				if (nk == NKEY) {
					w = 0;
					for (int i = 1; i < NKEY; i++)
						if (keyp[i] > keyp[w] || (keyp[i] == keyp[w] && keyo[i] > keyo[w]))
							w = i;
					if (keyp[w] <= j)
						break;
				} else {
					nk++;
				}
				snprintf(key[w], sizeof(key[w]), "%.55s", e ? (e[1] == ' ' ? e + 2 : e + 1) : m);
				key[w][strcspn(key[w], "\n")] = 0;
				keyp[w] = j;
				keyo[w] = total;
				break;
			}

		if (e)
			snprintf(ring[k], sizeof(ring[k]), "%d %.48s", atoi(m + 1), e[1] == ' ' ? e + 2 : e + 1);
		else
			snprintf(ring[k], sizeof(ring[k]), "%.55s", m);
		ring[k][strcspn(ring[k], "\n")] = 0;
		k = (k + 1) % n;
		total++;
	}
	pclose(f);
	for (int done = 0; done < nk; done++) {	/* most important first, then in log order */
		int b = -1;

		for (int i = 0; i < nk; i++)
			if (keyp[i] >= 0 && (b < 0 || keyp[i] < keyp[b] || (keyp[i] == keyp[b] && keyo[i] < keyo[b])))
				b = i;
		printf("* %s\n", key[b]);
		keyp[b] = -1;
	}
	if (nk)
		printf("--\n");
	for (int i = 0; i < n && i < total; i++)
		printf("%s\n", ring[(total >= n ? k + i : i) % n]);
	if (con >= 0)
		dprintf(con, "llm: kernel: %d lines shown\n", total < n ? total : n);
}

/* ---- the model ---- */
static Tllm t;

#define HWCAP_VFPV4_BIT (1ul << 16)	/* asm/hwcap.h HWCAP_VFPv4 */
#define HWCAP_NEON_BIT  (1ul << 12)	/* asm/hwcap.h HWCAP_NEON */
#define ENGINE_DECL(p) \
	int tllm_##p##_open_split(Tllm *, const uint8_t *, uint32_t, uint8_t *, uint32_t); \
	int tllm_##p##_open_stream(Tllm *, const uint8_t *, const uint8_t *, uint32_t, uint8_t *, uint32_t, \
				   TllmFetch, void *); \
	void tllm_##p##_begin(Tllm *, const char *, uint64_t, float, float, int); \
	int tllm_##p##_step(Tllm *);
ENGINE_DECL(vfp)
ENGINE_DECL(neon)

static const struct engine {
	const char *name, *what;
	unsigned long hwcap;
	int (*open_split)(Tllm *, const uint8_t *, uint32_t, uint8_t *, uint32_t);
	int (*open_stream)(Tllm *, const uint8_t *, const uint8_t *, uint32_t, uint8_t *, uint32_t, TllmFetch, void *);
	void (*begin)(Tllm *, const char *, uint64_t, float, float, int);
	int (*step)(Tllm *);
} engines[] = {	/* fastest first */
	{ "neon", "NEON + VFPv4", HWCAP_NEON_BIT | HWCAP_VFPV4_BIT, tllm_neon_open_split, tllm_neon_open_stream, tllm_neon_begin, tllm_neon_step },
	{ "vfp", "VFPv4", HWCAP_VFPV4_BIT, tllm_vfp_open_split, tllm_vfp_open_stream, tllm_vfp_begin, tllm_vfp_step },
	{ "plain", "soft float", 0, tllm_open_split, tllm_open_stream, tllm_begin, tllm_step },
}, *eng;

static const struct engine *pick_engine(const char *want)
{
	unsigned long hw = getauxval(AT_HWCAP);

	for (unsigned i = 0; i < sizeof(engines) / sizeof(engines[0]); i++)
		if ((!want || !strcmp(want, engines[i].name)) && (hw & engines[i].hwcap) == engines[i].hwcap)
			return &engines[i];
	return NULL;
}

static const uint8_t *whole_file;	/* the open model, when not streamed */
static uint8_t *whole_work;

static int open_model(const struct model *m)
{
	int fd = open(m->path, O_RDONLY);
	const uint8_t *file;
	uint8_t *work;
	int rc;

	if (fd < 0)
		return -1;
	file = mmap(0, m->info.file_bytes, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (file == MAP_FAILED)
		return -1;
	whole_file = file;
	/* keep the whole model in memory: without this the kernel may drop
	 * parts of it for older cached files and read them from flash again
	 * for every word (the rule above made sure there is room) */
	if (mlock(file, m->info.file_bytes))
		say("llm: could not lock the model in memory (%s); it may be slower\n", strerror(errno));
	work = malloc(m->info.work_bytes);
	rc = work ? eng->open_split(&t, file, m->info.file_bytes, work, m->info.work_bytes) : TLLM_E_ARENA;
	if (rc) {
		say("llm: %s cannot be used (code %d)\n", m->path, rc);
		free(work);
		munmap((void *)file, m->info.file_bytes);
		whole_file = NULL;
		return -1;
	}
	whole_work = work;
	return 0;
}

static void close_whole(const struct model *m)
{
	if (!whole_file)
		return;
	free(whole_work);
	munmap((void *)whole_file, m->info.file_bytes);
	whole_file = NULL;
	whole_work = NULL;
}

static uint64_t now_us(void);

/* ---- streamed models ---- */
static struct stream {
	int fd, direct, n_res;
	TllmInfo info;
	uint32_t lbytes, loff[TLLM_MAX_LAYERS];
	uint8_t *pre, *post, *work, *res[TLLM_MAX_LAYERS], *buf[2];
	float *pf_x;
	/* read-ahead thread (-a): fills buf[ra_buf] with layer ra_layer */
	pthread_t th;
	pthread_mutex_t mu;
	pthread_cond_t cv;
	int ra_on, ra_want, ra_layer, ra_buf, ra_busy, cur;
	const uint8_t *ra_ptr;
	/* what was read, for the speed line and the tests */
	unsigned long long bytes, reads, us;
} st = { .fd = -1 };

/* off..off+n of the file into dst (4096-aligned, n + 8192 bytes); returns
 * where the bytes are in dst, or NULL. O_DIRECT reads whole 4 KB blocks
 * around the span and skips the page cache; the fallback reads the span
 * and then tells the kernel to drop it from the page cache. */
static const uint8_t *read_span(struct stream *s, uint32_t off, uint32_t n, uint8_t *dst)
{
	uint64_t t0 = now_us();
	uint32_t a = s->direct ? off & ~4095u : off;
	uint32_t e = s->direct ? (off + n + 4095u) & ~4095u : off + n, got = 0;

	while (a + got < e) {
		ssize_t r = pread(s->fd, dst + got, e - a - got, (off_t)a + got);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		got += (uint32_t)r;
		s->reads++;
	}
	s->bytes += got;
	if (trace)
		say("llm: read %u+%u (%u bytes asked) in %llu us\n", a, got, n, (unsigned long long)(now_us() - t0));
	if (!s->direct)
		posix_fadvise(s->fd, off, n, POSIX_FADV_DONTNEED);
	s->us += now_us() - t0;
	return got >= off + n - a ? dst + (off - a) : NULL;
}

static void *ra_thread(void *arg)
{
	struct stream *s = arg;

	pthread_mutex_lock(&s->mu);
	for (;;) {
		int l, b;

		while (s->ra_want < 0)
			pthread_cond_wait(&s->cv, &s->mu);
		l = s->ra_want;
		b = s->ra_buf;
		s->ra_want = -1;
		pthread_mutex_unlock(&s->mu);
		s->ra_ptr = read_span(s, s->loff[l], s->lbytes, s->buf[b]);
		pthread_mutex_lock(&s->mu);
		s->ra_layer = l;
		s->ra_busy = 0;
		pthread_cond_broadcast(&s->cv);
	}
	return NULL;
}

/* the next layer that is not kept in memory, after l (going round) */
static int next_streamed(const struct stream *s, int l)
{
	for (uint32_t k = 1; k <= s->info.n_layers; k++) {
		int n = (int)((l + k) % s->info.n_layers);

		if (!s->res[n])
			return n;
	}
	return -1;
}

static const uint8_t *fetch(void *ctx, uint32_t l)
{
	struct stream *s = ctx;
	const uint8_t *p = NULL;
	int nx;

	if (s->res[l])
		return s->res[l];
	if (!s->ra_on)
		return read_span(s, s->loff[l], s->lbytes, s->buf[0]);
	pthread_mutex_lock(&s->mu);
	while (s->ra_busy)
		pthread_cond_wait(&s->cv, &s->mu);
	if (s->ra_layer == (int)l) {
		p = s->ra_ptr;
		s->cur = s->ra_buf;
	}
	s->ra_layer = -1;
	pthread_mutex_unlock(&s->mu);
	if (!p) {
		s->cur = 0;
		p = read_span(s, s->loff[l], s->lbytes, s->buf[0]);
		if (!p)
			return NULL;
	}
	nx = next_streamed(s, (int)l);
	if (nx >= 0) {
		pthread_mutex_lock(&s->mu);
		s->ra_buf = 1 - s->cur;
		s->ra_want = nx;
		s->ra_busy = 1;
		pthread_cond_broadcast(&s->cv);
		pthread_mutex_unlock(&s->mu);
	}
	return p;
}

static void *big_alloc(size_t n)
{
	void *p = NULL;

	if (posix_memalign(&p, 4096, n))
		return NULL;
	if (mlock(p, n))
		say("llm: could not lock %zu bytes in memory (%s)\n", n, strerror(errno));
	return p;
}

/* Opens m streamed with up to n_res layers kept in memory. One pass over
 * the whole file checks the CRC and fills the parts kept in memory. */
static int open_stream(const struct model *m, int n_res)
{
	struct stream *s = &st;
	uint32_t pre, post_off, post, off, i, crc = 0, ch;
	uint64_t t0 = now_us();
	int rc;

	memset(s, 0, sizeof(*s));
	s->info = m->info;
	s->ra_layer = s->ra_want = -1;
	s->fd = open(m->path, O_RDONLY | (buffered ? 0 : O_DIRECT));
	s->direct = !buffered;
	if (s->fd < 0 && !buffered) {
		s->fd = open(m->path, O_RDONLY);
		s->direct = 0;
	}
	if (s->fd < 0)
		return -1;
	tllm_layer_span(&m->info, 0, &pre, &s->lbytes);
	tllm_layer_span(&m->info, m->info.n_layers, &post_off, &post);
	for (i = 0; i < m->info.n_layers; i++) {
		uint32_t n;

		tllm_layer_span(&m->info, i, &s->loff[i], &n);
	}
	s->pre = big_alloc(pre);
	s->post = big_alloc(post);
	s->work = big_alloc(m->info.work_bytes);
	s->pf_x = big_alloc((size_t)TLLM_MAX_PROMPT * m->info.dim * 4u);
	s->buf[0] = big_alloc(s->lbytes + 8192u);
	if (readahead)
		s->buf[1] = big_alloc(s->lbytes + 8192u);
	if (!s->pre || !s->post || !s->work || !s->pf_x || !s->buf[0] || (readahead && !s->buf[1]))
		goto fail;
	if (n_res > (int)m->info.n_layers)
		n_res = (int)m->info.n_layers;
	for (i = 0; (int)i < n_res; i++) {
		s->res[i] = big_alloc(s->lbytes);
		if (!s->res[i])
			goto fail;
	}
	s->n_res = n_res;
	/* one pass: CRC of the payload, and the parts that stay in memory */
	ch = s->lbytes & ~4095u;
	if (ch < 65536u)
		ch = 65536u;
	if (ch > s->lbytes)
		ch = s->lbytes & ~4095u;
	for (off = 0; off < m->info.file_bytes; off += ch) {
		uint32_t n = m->info.file_bytes - off < ch ? m->info.file_bytes - off : ch, a, b;
		const uint8_t *p = read_span(s, off, n, s->buf[0]);

		if (!p)
			goto fail;
		a = off < TLLM_HEADER ? TLLM_HEADER - off : 0;
		if (a < n)
			crc = tllm_crc32(p + a, n - a, crc);
		/* copy what overlaps [lo, hi) of a part into it */
#define KEEP(dst, lo, hi) do { a = off > (lo) ? off : (lo); b = off + n < (hi) ? off + n : (hi); \
		if (a < b) memcpy((dst) + (a - (lo)), p + (a - off), b - a); } while (0)
		KEEP(s->pre, 0u, pre);
		KEEP(s->post, post_off, post_off + post);
		for (i = 0; i < (uint32_t)s->n_res; i++)
			KEEP(s->res[i], s->loff[i], s->loff[i] + s->lbytes);
#undef KEEP
	}
	if (crc != m->info.crc) {
		say("llm: %s is damaged (CRC); nothing was loaded\n", m->path);
		goto fail;
	}
	rc = eng->open_stream(&t, s->pre, s->post, m->info.file_bytes, s->work, m->info.work_bytes, fetch, s);
	if (rc) {
		say("llm: %s cannot be used (code %d)\n", m->path, rc);
		goto fail;
	}
	t.pf_x = s->pf_x;
	if (readahead) {
		pthread_mutex_init(&s->mu, NULL);
		pthread_cond_init(&s->cv, NULL);
		if (!pthread_create(&s->th, NULL, ra_thread, s))
			s->ra_on = 1;
	}
	/* a technical line: on the small Chat screen only the serial console
	 * gets it, so the speed warning stays in view */
	if (con >= 0)
		dprintf(con, "llm: streamed: %u of %u layers kept in memory, %u KB read per streamed layer (%s); "
			"checked the file (%u KB) in %.1f s\n", s->n_res, m->info.n_layers, s->lbytes / 1024,
			s->direct ? "O_DIRECT" : "page cache, dropped", m->info.file_bytes / 1024, (now_us() - t0) / 1e6);
	else
		printf("llm: streamed: %u of %u layers kept in memory, %u KB read per streamed layer (%s); "
		       "checked the file (%u KB) in %.1f s\n", s->n_res, m->info.n_layers, s->lbytes / 1024,
		       s->direct ? "O_DIRECT" : "page cache, dropped", m->info.file_bytes / 1024, (now_us() - t0) / 1e6);
	s->bytes = s->reads = s->us = 0;
	return 0;
fail:
	close(s->fd);
	s->fd = -1;
	free(s->pre);
	free(s->post);
	free(s->work);
	free(s->pf_x);
	free(s->buf[0]);
	free(s->buf[1]);
	for (i = 0; i < TLLM_MAX_LAYERS; i++)
		free(s->res[i]);
	memset(s->res, 0, sizeof(s->res));
	return -1;
}

static void close_stream(void)
{
	struct stream *s = &st;

	if (s->fd < 0)
		return;
	if (s->ra_on) {
		/* the thread only waits on ra_want; let it finish the read it is in */
		pthread_mutex_lock(&s->mu);
		while (s->ra_busy)
			pthread_cond_wait(&s->cv, &s->mu);
		pthread_mutex_unlock(&s->mu);
		pthread_cancel(s->th);
		pthread_join(s->th, NULL);
		s->ra_on = 0;
	}
	close(s->fd);
	s->fd = -1;
	free(s->pre);
	free(s->post);
	free(s->work);
	free(s->pf_x);
	free(s->buf[0]);
	free(s->buf[1]);
	for (int i = 0; i < TLLM_MAX_LAYERS; i++)
		free(s->res[i]);
	memset(s->res, 0, sizeof(s->res));
}

/* layers that fit in memory beside a streamed model, under the rule */
static int stream_res(const struct model *m, unsigned long avail, int cap)
{
	long spare = (long)avail - (long)SPARE_KB - (long)m->stream_kb;
	long n = spare > 0 ? spare / (long)m->layer_kb : 0;

	if (n > (long)m->info.n_layers)
		n = m->info.n_layers;
	if (cap >= 0 && n > cap)
		n = cap;
	return (int)n;
}

static uint64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint64_t seed;
static float temp = 0.8f;
static int check;

static void answer(const char *prompt, const struct model *m)
{
	uint64_t t0, first = 0;
	double s;
	int r, n0, stop = max_new >= 0 ? max_new : st.fd >= 0 ? STREAM_WORDS : 0;
	uint32_t crc = 0;

	eng->begin(&t, prompt, seed ? seed : (now_us() << 16) ^ (uint64_t)getpid(), temp, 0.9f,
		   (int)m->info.seq_len);
	t0 = now_us();
	while ((r = eng->step(&t)) != TLLM_DONE)
		if (stop > 0 && t.generated >= stop) {
			say(" [stopped after %d words%s]", stop, st.fd >= 0 && max_new < 0 ? "; the big model is slow" : "");
			break;
		} else if (r == TLLM_ERROR) {
			say("\nllm: could not read the model from flash\n");
			break;
		} else if (r == TLLM_TOKEN) {
			if (check)
				crc = tllm_crc32((const uint8_t *)t.x, m->info.dim * 4u, crc);
			if (!t.is_prompt && !first)
				first = now_us();
			if (!t.is_prompt) {
				say("%s", t.piece);
			}
		}
	n0 = t.generated;
	s = first ? (double)(now_us() - first) / 1e6 : 0;
	say("\n[%d tokens, %.1f tokens/s; first word after %.1f s]\n", n0,
	       s > 0 && n0 > 1 ? (n0 - 1) / s : 0.0, first ? (double)(first - t0) / 1e6 : 0.0);
	/* each word is one pass over the streamed layers (the prompt is one
	 * pass too, and gives the first word) */
	if (st.fd >= 0 && n0 > 0)
		say("[streamed from flash: %.2f MB per word, %llu reads, %.4f s of reading per word]\n",
		    st.bytes / 1048576.0 / n0, st.reads, st.us / 1e6 / n0);
	st.bytes = st.reads = st.us = 0;
	if (check)
		say("llm: check %08x tokens %08x (engine %s, %u positions)\n", (unsigned)crc, (unsigned)t.chk,
		    eng->name, (unsigned)t.pos);
	fflush(stdout);
}

/*
 * The speed warning. Every word reads the streamed layers from flash, so
 * the time per word is about (bytes read) / (flash read rate) plus the
 * sums. Neither is measured on a real iPod yet; these are estimates (the
 * working is in llm110/README.md):
 *   read rate: EST_READ_LO..EST_READ_HI MB/s through Linux's driver, which
 *     waits for each 16 KB page and copies it twice. No read rate for the
 *     nano 7G's flash chip is published; the range comes from a similar
 *     chip's datasheet timings and the iPod's measured memcpy speed. The
 *     only public figure for the nano 7G itself, about 15 MB/s read in
 *     disk mode over USB, is inside it.
 *   sums: EST_INSN instructions per weight (NanoEmu with -icount, vfp
 *     engine), at 1 to 0.5 instructions per clock at 342 MHz.
 */
#define EST_READ_LO 8.0
#define EST_READ_HI 27.0
#define EST_INSN 3.0
static void speed_note(const struct model *m, int n_res)
{
	double mb = (double)(m->info.n_layers - (uint32_t)n_res) * m->layer_kb / 1024.0;
	double sums_lo = m->params * EST_INSN / 342e6, sums_hi = sums_lo * 2;

	printf("Slow: this model reads about %.0f MB from flash for every word (%d of its %u layers "
	       "stay in memory). On the iPod that is estimated at %.0f to %.0f seconds per word (an "
	       "estimate, not measured on a real iPod). Answers stop after %d words.\n", mb, n_res,
	       m->info.n_layers, mb / EST_READ_HI + sums_lo, mb / EST_READ_LO + sums_hi,
	       max_new >= 0 ? max_new : STREAM_WORDS);
	if (con >= 0)
		dprintf(con, "llm: streamed: %.1f MB per word, estimate %.1f to %.1f s per word\n", mb,
			mb / EST_READ_HI + sums_lo, mb / EST_READ_LO + sums_hi);
}

/*
 * The biggest story model that fits now, memory measured now (with
 * TinyTalk 2 and Tiny 2.1 already loaded), else the built-in one. Chat's
 * two chat modes call this only when a story model is asked for. Before,
 * Chat measured memory once, before TinyTalk 2 went in, and loaded the
 * story model that "fitted" that figure on top of it: on an iPod that had
 * the Linux kit's 42M model, Chat was killed for memory (signal 9) at
 * every start (photo, 2 Dec).
 */
static struct model *story_load(struct model *ms, int n, struct model *builtin, unsigned long *avail)
{
	char name[32];

	drop_caches();
	*avail = mem_available_kb();
	for (int i = 0; i < n; i++) {
		if (ms[i].need_kb + SPARE_KB > *avail) {
			say("llm: skipping the %s model %s: needs %lu KB + %u KB, %lu KB available\n",
			    size_name(&ms[i], name, sizeof(name)), ms[i].path, ms[i].need_kb, SPARE_KB, *avail);
			continue;
		}
		if (!open_model(&ms[i]))
			return &ms[i];
	}
	if (builtin->path[0] && !open_model(builtin))
		return builtin;
	return NULL;
}

/* the biggest model that fits only streamed and is bigger than the one in
 * use (of two files of the same model, the one with less to read per word) */
static struct model *pick_big(struct model *ms, int n, const struct model *use, unsigned long avail)
{
	struct model *big = NULL;

	for (int i = 0; i < n; i++)
		if (ms[i].need_kb + SPARE_KB > avail && ms[i].stream_kb + SPARE_KB <= avail &&
		    ms[i].params > use->params && (!big || ms[i].params > big->params ||
		    (ms[i].params == big->params && ms[i].layer_kb < big->layer_kb)))
			big = &ms[i];
	return big;
}

int main(int argc, char **argv)
{
	struct model ms[MAXM], builtin, *use = NULL, *big = NULL, *small = NULL;
	const char *want = NULL, *once = NULL, *want_eng = NULL;
	unsigned long avail;
	char name[32], line[400];
	int n, list = 0, force_stream = 0, res_cap = -1, streamed = 0, lazy;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-m") && i + 1 < argc)
			want = argv[++i];
		else if (!strcmp(argv[i], "-p") && i + 1 < argc)
			once = argv[++i];
		else if (!strcmp(argv[i], "-l"))
			list = 1;
		else if (!strcmp(argv[i], "-e") && i + 1 < argc)
			want_eng = argv[++i];
		else if (!strcmp(argv[i], "-s") && i + 1 < argc)
			seed = strtoull(argv[++i], NULL, 0);
		else if (!strcmp(argv[i], "-t") && i + 1 < argc)
			temp = strtof(argv[++i], NULL);
		else if (!strcmp(argv[i], "-k"))
			check = 1;
		else if (!strcmp(argv[i], "-S"))
			force_stream = 1;
		else if (!strcmp(argv[i], "-R") && i + 1 < argc)
			res_cap = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-a"))
			readahead = 1;
		else if (!strcmp(argv[i], "-b"))
			buffered = 1;
		else if (!strcmp(argv[i], "-v"))
			trace = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc)
			max_new = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-T") && i + 1 < argc) {
			i++;
			if (!strcmp(argv[i], "talk") || !strcmp(argv[i], "tinytalk"))
				tt_mode = 1;
			else if (!strcmp(argv[i], "tiny21") || !strcmp(argv[i], "chat"))
				t21_mode = 1;
			else if (!strcmp(argv[i], "stories") || !strcmp(argv[i], "story"))
				t21_mode = 0;
			else {
				fprintf(stderr, "llm: -T wants talk, tiny21 or stories\n");
				return 2;
			}
		} else if (!strcmp(argv[i], "-c") && i + 1 < argc) {
			/* both models (until 4 Dec only Tiny 2.1's: tests that meant
			 * TinyTalk 2 greedy got its default 0.8) */
			t21_creativity = atoi(argv[++i]);
			tt_temp = t21_creativity <= 0 ? 0.f : 0.2f + 0.1f * (t21_creativity > 9 ? 9 : t21_creativity);
		}
		else {
			fprintf(stderr, "usage: llm [-m MODEL] [-l] [-p TEXT] [-e plain|vfp|neon] [-s SEED] [-t TEMP] [-k]"
				" [-S] [-R N] [-a] [-b] [-n N] [-v] [-T talk|tiny21|stories] [-c 0-9]\n");
			return 2;
		}
	}
	eng = pick_engine(want_eng);
	if (!eng) {
		printf("llm: engine %s: this CPU does not have what it needs\n", want_eng);
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (isatty(1) && ttyname(1) && !strncmp(ttyname(1), "/dev/pts/", 9))
		con = open("/dev/console", O_WRONLY | O_NOCTTY);
	drop_caches();
	avail = mem_available_kb();
	if (open_tiny21())
		t21_mode = 0;
	/* interactive Chat starts on TinyTalk 2 when it is there and fits;
	 * -p, -m and -T keep their meaning (-T talk asks for it) */
	if (((!want && !once) || tt_mode || list) && !open_tinytalk(mem_available_kb(), SPARE_KB) &&
	    ((!want && !once) || tt_mode))
		tt_mode = 1;
	else if (tt_mode && !tt) {
		say("llm: TinyTalk 2 is not available\n");
		tt_mode = 0;
	}
	if (tt && seed)
		tinytalk_set_seed(tt, seed);
	if (t21 && seed)
		tiny21_set_seed(t21, seed);
	if (t21)
		tiny21_set_creativity(t21, t21_creativity);
	/* -m or -p without -T tiny21 keeps the old story-model path so the
	 * existing Chat tests still work. Interactive Chat starts on Tiny 2.1. */
	if ((want || once) && t21_mode != 1)
		t21_mode = 0;
	/* what is free now, with TinyTalk 2 and Tiny 2.1 in memory */
	drop_caches();
	avail = mem_available_kb();
	/* Chat's two chat modes load a story model only when one is asked
	 * for (story_load above) */
	lazy = !want && !once && !list && ((tt_mode && tt) || (t21_mode && t21));
	if (probe(BUILTIN, &builtin))
		builtin.path[0] = 0;
	if (want) {
		if (probe(want, &ms[0])) {
			say("llm: %s is not a Tiny LLM model file\n", want);
			return 1;
		}
		n = 1;
	} else {
		n = find_models(ms);
	}
	if (list) {
		printf("memory available: %lu KB; rule: model + work + %u KB\n", avail, SPARE_KB);
		if (t21)
			printf("Tiny 2.1 %s: file %zu KB + work %zu KB = %zu KB: fits (chat, default in Chat)\n",
			       t21_path, (tiny21_file_bytes(t21) + 1023) / 1024,
			       (tiny21_work_bytes(t21) + 1023) / 1024,
			       (tiny21_file_bytes(t21) + tiny21_work_bytes(t21) + 1023) / 1024);
		else
			printf("Tiny 2.1: not loaded\n");
		if (tt)
			printf("TinyTalk 2 %s: file %zu KB + work %zu KB = %zu KB: fits (talk, default in Chat)\n",
			       TT_IPOD, (tinytalk_file_bytes(tt) + 1023) / 1024, (tinytalk_work_bytes(tt) + 1023) / 1024,
			       (tinytalk_file_bytes(tt) + tinytalk_work_bytes(tt) + 1023) / 1024);
		else
			printf("TinyTalk 2: not loaded (%s)\n", access(TT_IPOD, F_OK) ? "no file on the iPod" : "see above");
		for (int i = 0; i < n; i++) {
			printf("%-5s %s: file %u KB + work %u KB = %lu KB: %s\n", size_name(&ms[i], name, sizeof(name)),
			       ms[i].path, ms[i].info.file_bytes / 1024, ms[i].info.work_bytes / 1024, ms[i].need_kb,
			       ms[i].need_kb + SPARE_KB <= avail ? "fits" : "does not fit");
			if (ms[i].need_kb + SPARE_KB > avail)
				printf("      streamed: %lu KB + %lu KB per layer kept: %s\n", ms[i].stream_kb,
				       ms[i].layer_kb, ms[i].stream_kb + SPARE_KB <= avail ?
				       "fits (only by hand: llm -S -m, or \"big model\" in Chat)" : "does not fit");
		}
		return 0;
	}
	if (want && n && force_stream && ms[0].stream_kb + SPARE_KB <= avail) {
		/* asked for by name with -S: streamed */
		use = &ms[0];
		streamed = 1;
	}
	for (int i = 0; i < n && !use && !lazy; i++) {
		if (ms[i].need_kb + SPARE_KB <= avail)
			use = &ms[i];
		else if (!want)
			say("llm: skipping the %s model %s: needs %lu KB + %u KB, %lu KB available\n",
			       size_name(&ms[i], name, sizeof(name)), ms[i].path, ms[i].need_kb, SPARE_KB, avail);
	}
	/* one-shot TinyTalk 2 or Tiny 2.1 does not load a story model */
	if (once && tt_mode && tt) {
		say("%s", once);	/* say() prints to stdout too */
		if (!tt_command(once))	/* e.g. -p selftest */
			answer_tinytalk(once);
		tinytalk_close(tt);
		close_tiny21();
		return 0;
	}
	if (once && t21_mode && t21) {
		say("%s", once);	/* say() prints to stdout too */
		answer_tiny21(once);
		close_tiny21();
		return 0;
	}
	if (!use && n && !lazy) {
		/* name the smallest one: it is the nearest to fitting */
		say("llm: not enough memory for %s (needs %lu KB + %u KB to spare, %lu KB available)\n",
		    ms[n - 1].path, ms[n - 1].need_kb, SPARE_KB, avail);
		if (t21 && t21_mode && !once && !want) {
			/* Chat still opens Tiny 2.1; stories can still try the built-in later */
			say("llm: story models do not fit; Tiny 2.1 still runs\n");
		} else if (once || !no_memory_page(&ms[n - 1], avail))
			return 3;
	}
	if (!use && !lazy) {
		if (t21 && t21_mode && !once && !want) {
			/* continue without a story model; "story model" can still try the built-in */
		} else if (!builtin.path[0]) {
			return 1;
		} else {
			use = &builtin;
		}
	}
	/* Chat never picks a streamed model by itself; it offers the biggest
	 * one that fits streamed, if it is bigger than the one in use (of two
	 * files of the same model, the one with less to read per word) */
	if (use) {
		if (!want)
			big = pick_big(ms, n, use, avail);
		if (streamed) {
			speed_note(use, stream_res(use, avail, res_cap));
			if (open_stream(use, stream_res(use, avail, res_cap)))
				return 1;
		} else if (open_model(use)) {
			return 1;
		}
		small = use;
		say("llm: Tiny LLM %s (%u x %u layers, %s%s), %lu KB available before loading\n",
		       size_name(use, name, sizeof(name)), use->info.dim, use->info.n_layers, use->path,
		       streamed ? ", streamed" : "", avail);
		say("llm: engine %s (%s)\n", eng->name, eng->what);
		say("llm: memory available now %lu KB\n", mem_available_kb());
	}
	if (once) {
		printf("%s", once);
		answer(once, use);
		return 0;
	}
	if (big)
		say("llm: offering %s, streamed (type \"big model\" after \"story model\")\n", big->path);
	if (tt_mode && tt) {
		tt_banner();
		goto chat_loop;
	}
	if (t21_mode && t21) {
		t21_banner();
		goto chat_loop;
	}
	printf("\nTiny LLM %s%s. These models write children's stories:\n"
	       "type a beginning, Play/Enter, and it writes on.\n"
	       "Empty line: a story from nothing. Hold Power 1 s: back.\n"
	       "For the Tiny 2.1 toy chatbot, type: chat model\n", size_name(use, name, sizeof(name)),
	       streamed ? ", streamed from flash (slow)" : "");
	if (big) {
		printf("\nAlso here: the %s model. It does not fit in memory, so it\n"
		       "is read from flash for every word: much slower.\n"
		       "To use it, type: big model\n", size_name(big, name, sizeof(name)));
	}
	if (con >= 0)
		dprintf(con, "llm: ready\n");
chat_loop:
	for (;;) {
		size_t k;

		printf("\n> ");
		fflush(stdout);
		if (!fgets(line, sizeof(line), stdin))
			break;
		k = strlen(line);
		while (k && (line[k - 1] == '\n' || line[k - 1] == '\r'))
			line[--k] = 0;
		/* the terminal already shows the typed line: in Chat's two chat
		 * modes it goes to the console log only (on screen it came twice);
		 * the story models write on from it, so they still repeat it */
		if ((tt_mode && tt) || (t21_mode && t21)) {
			if (con >= 0)
				dprintf(con, "%s\n", line);
			fresh_line = 1;
		} else
			say("%s", line);
		if (!strcasecmp(line, "help")) {
			printf("new chat: forget this chat, start again.\n"
			       "examples: things to say; type 1 to 6 to send one.\n"
			       "selftest: checks the model in memory and its sums.\n"
			       "float maths / fast maths: the older or faster sums.\n"
			       "tiny model: Tiny 2.1, a toy with a few facts.\n"
			       "talk model: back to TinyTalk 2.\n"
			       "story model: type a beginning, it writes on.\n"
			       "creativity 0 to 9: Tiny 2.1, 0 = surest words.\n"
			       "kernel: the kernel's last messages.\n"
			       "screen test: colour stripes for a photo.\n"
			       "Leave: back key, Home, or hold Power 1 s.\n");
			continue;
		}
		if (!strcasecmp(line, "kernel")) {
			kernel_lines(12);
			continue;
		}
		if (!strcasecmp(line, "screen test")) {
			screen_test();
			continue;
		}
		if (tt && tt_command(line))
			continue;
		if (tt_mode && (!strcasecmp(line, "tiny model") || !strcasecmp(line, "tiny 2.1") ||
		    !strcasecmp(line, "tiny21") || !strcasecmp(line, "story model") || !strcasecmp(line, "stories")))
			tt_mode = 0;	/* leave TinyTalk; the lines below switch */
		if (tt_mode && tt) {
			answer_tinytalk(line);
			continue;
		}
		if (t21 && (!strcasecmp(line, "chat model") || !strcasecmp(line, "tiny 2.1") ||
		    !strcasecmp(line, "tiny21") || !strcasecmp(line, "tiny model") ||
		    !strncasecmp(line, "creativity", 10))) {
			if (t21_command(line))
				continue;
		}
		if (((t21 && t21_mode) || !use) && (!strcasecmp(line, "story model") || !strcasecmp(line, "stories"))) {
			if (!use) {
				use = story_load(ms, n, &builtin, &avail);
				if (!use) {
					printf("Story models do not fit, and the built-in model did not load.\n");
					continue;
				}
				small = use;
				big = pick_big(ms, n, use, avail);
			}
			t21_mode = 0;
			printf("\nStory models. Type a beginning, Play/Enter, and it writes on.\n"
			       "These models write children's stories; they do not answer questions.\n"
			       "To go back to Tiny 2.1, type: chat model\n");
			if (big)
				printf("Also here: the %s model. To use it, type: big model\n",
				       size_name(big, name, sizeof(name)));
			say("llm: Tiny LLM %s (%u x %u layers, %s%s)\n",
			    size_name(use, name, sizeof(name)), use->info.dim, use->info.n_layers, use->path,
			    streamed ? ", streamed" : "");
			continue;
		}
		if (t21_mode && t21) {
			answer_tiny21(line);
			continue;
		}
		if (big && !strcasecmp(line, "big model") && !streamed) {
			int nr;

			close_whole(small);
			drop_caches();
			avail = mem_available_kb();
			nr = stream_res(big, avail, res_cap);
			if (big->stream_kb + SPARE_KB > avail) {
				printf("\nNot enough memory for the %s model now.\n", size_name(big, name, sizeof(name)));
			} else {
				printf("\nChecking the %s model file first (one full read)...\n",
				       size_name(big, name, sizeof(name)));
				fflush(stdout);
				if (!open_stream(big, nr)) {
					speed_note(big, nr);
					use = big;
					streamed = 1;
					say("Now using the %s model. To go back, type: small model\n",
					    size_name(big, name, sizeof(name)));
					continue;
				}
			}
			if (open_model(small))
				return 1;
			printf("Still using the %s model.\n", size_name(small, name, sizeof(name)));
			continue;
		}
		if (streamed && small != use && !strcasecmp(line, "small model")) {
			close_stream();
			streamed = 0;
			use = small;
			if (open_model(small))
				return 1;
			say("\nBack to the %s model.\n", size_name(small, name, sizeof(name)));
			continue;
		}
		if (!use) {
			/* left both chat modes without "story model" (Tiny 2.1 not there) */
			use = story_load(ms, n, &builtin, &avail);
			if (!use) {
				printf("Story models do not fit, and the built-in model did not load.\n");
				continue;
			}
			small = use;
			big = pick_big(ms, n, use, avail);
		}
		answer(line, use);
	}
	tinytalk_close(tt);
	close_tiny21();
	return 0;
}
