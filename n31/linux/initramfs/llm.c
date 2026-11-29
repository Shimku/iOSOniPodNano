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
 * Model files: nano7kit's Tiny LLM format, version 1 (all int8) or version 2
 * (the same with the embedding table in 4 bits, from tools/emb4.py; the
 * 42M model only fits the rule that way).
 *
 * Which model: the biggest Tiny LLM model file in /mnt/ipod/Apps/Data/TinyLLM/
 * (the Tiny LLM app's folder on the iPod, read-only) that fits in memory,
 * else the small 260K model built into Linux. "Fits" is the low-memory
 * rule Doom uses: the model file, its work memory and 6 MB to spare must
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
 *
 * The engine (tllm.c) is built three times (see the Makefile): plain (soft
 * float), vfp (VFPv4 for its float parts) and neon (also NEON for the
 * integer dot products). The kernel says which the CPU can run (HWCAP).
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "tllm.h"
#include "ui.h"

#define BUILTIN   "/usr/share/tinyllm/model.bin"
#define IPOD_DIR  "/mnt/ipod/Apps/Data/TinyLLM"
#define SPARE_KB  (6u * 1024u)	/* the low-memory rule: 6 MB left over */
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

struct model {
	char path[300];
	TllmInfo info;
	unsigned long need_kb;		/* file + work */
	double params;
};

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
	m->params = (double)m->info.vocab * m->info.dim + (double)m->info.n_layers *
		    (2.0 * m->info.dim * m->info.dim +
		     2.0 * m->info.dim * (m->info.dim * m->info.n_kv_heads / m->info.n_heads) +
		     3.0 * m->info.dim * m->info.hidden);
	return 0;
}

static const char *size_name(const struct model *m, char *b, size_t n)
{
	const char *v2 = m->info.version == TLLM_VERSION_EMB4 ? " (4-bit table)" : "";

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
	ui_text(16, 200, "Home: back", 1, 0xffe6edf3u, VW - 32);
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

/* ---- the model ---- */
static Tllm t;

#define HWCAP_VFPV4_BIT (1ul << 16)	/* asm/hwcap.h HWCAP_VFPv4 */
#define HWCAP_NEON_BIT  (1ul << 12)	/* asm/hwcap.h HWCAP_NEON */
#define ENGINE_DECL(p) \
	int tllm_##p##_open_split(Tllm *, const uint8_t *, uint32_t, uint8_t *, uint32_t); \
	void tllm_##p##_begin(Tllm *, const char *, uint64_t, float, float, int); \
	int tllm_##p##_step(Tllm *);
ENGINE_DECL(vfp)
ENGINE_DECL(neon)

static const struct engine {
	const char *name, *what;
	unsigned long hwcap;
	int (*open_split)(Tllm *, const uint8_t *, uint32_t, uint8_t *, uint32_t);
	void (*begin)(Tllm *, const char *, uint64_t, float, float, int);
	int (*step)(Tllm *);
} engines[] = {	/* fastest first */
	{ "neon", "NEON + VFPv4", HWCAP_NEON_BIT | HWCAP_VFPV4_BIT, tllm_neon_open_split, tllm_neon_begin, tllm_neon_step },
	{ "vfp", "VFPv4", HWCAP_VFPV4_BIT, tllm_vfp_open_split, tllm_vfp_begin, tllm_vfp_step },
	{ "plain", "soft float", 0, tllm_open_split, tllm_begin, tllm_step },
}, *eng;

static const struct engine *pick_engine(const char *want)
{
	unsigned long hw = getauxval(AT_HWCAP);

	for (unsigned i = 0; i < sizeof(engines) / sizeof(engines[0]); i++)
		if ((!want || !strcmp(want, engines[i].name)) && (hw & engines[i].hwcap) == engines[i].hwcap)
			return &engines[i];
	return NULL;
}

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
		return -1;
	}
	return 0;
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
	int r, n0;
	uint32_t crc = 0;

	eng->begin(&t, prompt, seed ? seed : (now_us() << 16) ^ (uint64_t)getpid(), temp, 0.9f,
		   (int)m->info.seq_len);
	t0 = now_us();
	while ((r = eng->step(&t)) != TLLM_DONE)
		if (r == TLLM_TOKEN) {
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
	if (check)
		say("llm: check %08x (engine %s, %u positions)\n", (unsigned)crc, eng->name, (unsigned)t.pos);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	struct model ms[MAXM], builtin, *use = NULL;
	const char *want = NULL, *once = NULL, *want_eng = NULL;
	unsigned long avail;
	char name[32], line[400];
	int n, list = 0;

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
		else {
			fprintf(stderr, "usage: llm [-m MODEL] [-l] [-p TEXT] [-e plain|vfp|neon] [-s SEED] [-t TEMP] [-k]\n");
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
	/* files read earlier (another model, a song) may still be cached; they
	 * can be dropped at any time, so drop them now for a true figure */
	sync();
	{
		int fd = open("/proc/sys/vm/drop_caches", O_WRONLY);

		if (fd >= 0) {
			if (write(fd, "5", 1) < 0)	/* 1: page cache, 4: no kernel note */
				(void)0;
			close(fd);
		}
	}
	avail = mem_available_kb();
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
		for (int i = 0; i < n; i++)
			printf("%-5s %s: file %u KB + work %u KB = %lu KB: %s\n", size_name(&ms[i], name, sizeof(name)),
			       ms[i].path, ms[i].info.file_bytes / 1024, ms[i].info.work_bytes / 1024, ms[i].need_kb,
			       ms[i].need_kb + SPARE_KB <= avail ? "fits" : "does not fit");
		return 0;
	}
	for (int i = 0; i < n && !use; i++) {
		if (ms[i].need_kb + SPARE_KB <= avail)
			use = &ms[i];
		else if (!want)
			say("llm: skipping the %s model %s: needs %lu KB + %u KB, %lu KB available\n",
			       size_name(&ms[i], name, sizeof(name)), ms[i].path, ms[i].need_kb, SPARE_KB, avail);
	}
	if (!use && n) {
		/* name the smallest one: it is the nearest to fitting */
		say("llm: not enough memory for %s (needs %lu KB + %u KB to spare, %lu KB available)\n",
		    ms[n - 1].path, ms[n - 1].need_kb, SPARE_KB, avail);
		if (once || !no_memory_page(&ms[n - 1], avail))
			return 3;
	}
	if (!use) {
		if (!builtin.path[0])
			return 1;
		use = &builtin;
	}
	if (open_model(use))
		return 1;
	say("llm: Tiny LLM %s (%u x %u layers, %s), %lu KB available before loading\n",
	       size_name(use, name, sizeof(name)), use->info.dim, use->info.n_layers, use->path, avail);
	say("llm: engine %s (%s)\n", eng->name, eng->what);
	say("llm: memory available now %lu KB\n", mem_available_kb());
	if (once) {
		printf("%s", once);
		answer(once, use);
		return 0;
	}
	printf("\nTiny LLM %s. These models write children's stories:\n"
	       "type a beginning, Play/Enter, and it writes on.\n"
	       "Empty line: a story from nothing. Home: back.\n", size_name(use, name, sizeof(name)));
	if (con >= 0)
		dprintf(con, "llm: ready\n");
	for (;;) {
		size_t k;

		printf("\n> ");
		fflush(stdout);
		if (!fgets(line, sizeof(line), stdin))
			break;
		k = strlen(line);
		while (k && (line[k - 1] == '\n' || line[k - 1] == '\r'))
			line[--k] = 0;
		say("%s", line);
		answer(line, use);
	}
	return 0;
}
