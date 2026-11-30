// SPDX-License-Identifier: GPL-2.0
/*
 * agents: a small text client that shows the status of AI agents running
 * on a laptop, over HTTP. The laptop runs agents-server.py (LAN only, a
 * token in a file). Stop is offered only for entries the server marks
 * stoppable, and only after a confirm tap on this screen.
 * Nothing is written to the iPod's flash. Home goes back.
 *
 * agents --fetch   print the raw status (for tests; no UI)
 */
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "ui.h"

#define C_BG   0xff0d1117u
#define C_BAR  0xff161b22u
#define C_CARD 0xff21262du
#define C_TEXT 0xffe6edf3u
#define C_DIM  0xff8b949eu
#define C_ON   0xff3fb950u
#define C_NOTE 0xffe3b341u
#define C_BAD  0xfff85149u
#define C_OFF  0xff6e7681u

#define MAX_AGENTS 8
#define ROW_H 28
#define ROW0  56

struct agent {
	char id[40], name[48], status[24], note[80];
	int pid, can_stop;
};

static volatile sig_atomic_t paused, resumed;
static struct agent list[MAX_AGENTS];
static int nlist;
static char err[160], url[160], token[80], last_raw[2048];
static int confirm = -1;	/* index waiting for confirm, or -1 */
static int down_on;

static void on_sig(int s)
{
	if (s == SIGUSR1)
		paused = 1;
	else {
		paused = 0;
		resumed = 1;
	}
}

static void trim(char *s)
{
	size_t n;
	while (*s == ' ' || *s == '\t' || *s == '\r')
		memmove(s, s + 1, strlen(s));
	n = strlen(s);
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
		s[--n] = 0;
}

static int read_kv_file(const char *path)
{
	FILE *f = fopen(path, "r");
	char line[200];

	if (!f)
		return 0;
	while (fgets(line, sizeof(line), f)) {
		char *v;
		if (line[0] == '#' || line[0] == '\n')
			continue;
		if (!(v = strchr(line, ' ')) && !(v = strchr(line, '=')))
			continue;
		*v++ = 0;
		trim(line);
		trim(v);
		if (!strcmp(line, "url"))
			snprintf(url, sizeof(url), "%s", v);
		else if (!strcmp(line, "token"))
			snprintf(token, sizeof(token), "%s", v);
		else if (!strcmp(line, "token_file")) {
			FILE *t = fopen(v, "r");
			if (t) {
				if (fgets(token, sizeof(token), t))
					trim(token);
				fclose(t);
			}
		}
	}
	fclose(f);
	return 1;
}

static void load_config(void)
{
	const char *e;
	url[0] = token[0] = 0;
	/* RAM first, then a read-only file the user can put in the iPod's iOS folder */
	read_kv_file("/tmp/agents.conf");
	if (!url[0])
		read_kv_file("/mnt/ipod/iOS/agents.conf");
	if (!url[0])
		snprintf(url, sizeof(url), "%s", "http://192.168.7.1:8741");
	if (!token[0]) {
		FILE *t = fopen("/tmp/agents.token", "r");
		if (!t)
			t = fopen("/mnt/ipod/iOS/agents-token.txt", "r");
		if (t) {
			if (fgets(token, sizeof(token), t))
				trim(token);
			fclose(t);
		}
	}
	if ((e = getenv("AGENTS_URL")) && e[0])
		snprintf(url, sizeof(url), "%s", e);
	if ((e = getenv("AGENTS_TOKEN")) && e[0])
		snprintf(token, sizeof(token), "%s", e);
}

/* very small HTTP/1.1 client: GET or POST, HTTP only, path + query */
static int http(const char *method, const char *path, const char *body,
		char *out, size_t nout)
{
	char host[96], pbuf[160], req[512], *colon, *slash;
	int port = 80, fd, used = 0, hdr = 0;
	struct sockaddr_in sa;
	const char *u, *hstart;

	out[0] = 0;
	u = url;
	if (!strncmp(u, "https://", 8)) {
		snprintf(out, nout, "HTTPS is not supported (use HTTP on the LAN)");
		return -1;
	}
	if (!strncmp(u, "http://", 7))
		u += 7;
	snprintf(host, sizeof(host), "%s", u);
	if ((slash = strchr(host, '/')))
		*slash = 0;
	if ((colon = strchr(host, ':'))) {
		*colon = 0;
		port = atoi(colon + 1);
		if (port <= 0)
			port = 80;
	}
	if (path && path[0] == '/')
		snprintf(pbuf, sizeof(pbuf), "%s", path);
	else
		snprintf(pbuf, sizeof(pbuf), "/%s", path ? path : "");
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_port = htons((uint16_t)port);
	if (inet_aton(host, &sa.sin_addr) == 0) {
		struct hostent *he = gethostbyname(host);
		if (!he || !he->h_addr) {
			snprintf(out, nout, "cannot resolve %s", host);
			return -1;
		}
		memcpy(&sa.sin_addr, he->h_addr, 4);
	}
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		snprintf(out, nout, "socket: %s", strerror(errno));
		return -1;
	}
	{
		struct timeval tv = { 8, 0 };
		setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	}
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		snprintf(out, nout, "connect %s:%d: %s", host, port, strerror(errno));
		close(fd);
		return -1;
	}
	if (body)
		snprintf(req, sizeof(req),
			 "%s %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
			 "Content-Type: application/json\r\nContent-Length: %zu\r\n"
			 "Connection: close\r\n\r\n%s",
			 method, pbuf, host, token, strlen(body), body);
	else
		snprintf(req, sizeof(req),
			 "%s %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
			 "Connection: close\r\n\r\n",
			 method, pbuf, host, token);
	if (write(fd, req, strlen(req)) < 0) {
		snprintf(out, nout, "write: %s", strerror(errno));
		close(fd);
		return -1;
	}
	while (used < (int)nout - 1) {
		int r = read(fd, out + used, nout - 1 - used);
		if (r <= 0)
			break;
		used += r;
		out[used] = 0;
		if (!hdr && strstr(out, "\r\n\r\n"))
			hdr = 1;
	}
	close(fd);
	hstart = strstr(out, "\r\n\r\n");
	if (!hstart) {
		snprintf(out, nout, "no HTTP response");
		return -1;
	}
	if (strncmp(out, "HTTP/1.", 7) != 0 || (out[9] != '2')) {
		char code[8] = { 0 };
		memcpy(code, out + 9, 3);
		memmove(out, hstart + 4, strlen(hstart + 4) + 1);
		/* keep a short error */
		return atoi(code);
	}
	memmove(out, hstart + 4, strlen(hstart + 4) + 1);
	return 0;
}

/* pull a JSON string or number for key from an object starting at p */
static int js_str(const char *p, const char *key, char *out, size_t n)
{
	char pat[48], *s, *e;
	snprintf(pat, sizeof(pat), "\"%s\"", key);
	s = strstr(p, pat);
	if (!s)
		return 0;
	s = strchr(s + strlen(pat), ':');
	if (!s)
		return 0;
	s++;
	while (*s == ' ' || *s == '\t')
		s++;
	if (*s == '"') {
		s++;
		e = s;
		while (*e && *e != '"') {
			if (*e == '\\' && e[1])
				e += 2;
			else
				e++;
		}
		if ((size_t)(e - s) >= n)
			e = s + n - 1;
		memcpy(out, s, e - s);
		out[e - s] = 0;
		return 1;
	}
	e = s;
	while (*e && *e != ',' && *e != '}' && *e != ' ' && *e != '\n')
		e++;
	if ((size_t)(e - s) >= n)
		e = s + n - 1;
	memcpy(out, s, e - s);
	out[e - s] = 0;
	return 1;
}

static void parse_list(const char *json)
{
	const char *p = json;
	nlist = 0;
	while (nlist < MAX_AGENTS && (p = strchr(p, '{'))) {
		char buf[48];
		const char *end = strchr(p, '}');
		struct agent *a = &list[nlist];
		memset(a, 0, sizeof(*a));
		if (!js_str(p, "id", a->id, sizeof(a->id)))
			js_str(p, "name", a->id, sizeof(a->id));
		js_str(p, "name", a->name, sizeof(a->name));
		if (!a->name[0])
			snprintf(a->name, sizeof(a->name), "%s", a->id);
		js_str(p, "status", a->status, sizeof(a->status));
		js_str(p, "note", a->note, sizeof(a->note));
		if (js_str(p, "pid", buf, sizeof(buf)))
			a->pid = atoi(buf);
		if (js_str(p, "can_stop", buf, sizeof(buf)))
			a->can_stop = !strcmp(buf, "true") || !strcmp(buf, "1");
		if (a->id[0] || a->name[0])
			nlist++;
		p = end ? end + 1 : p + 1;
	}
}

static int fetch_status(void)
{
	char path[200];
	int rc;

	load_config();
	err[0] = 0;
	if (!token[0]) {
		snprintf(err, sizeof(err), "no token (put one in iOS/agents-token.txt)");
		nlist = 0;
		return -1;
	}
	snprintf(path, sizeof(path), "/status");
	rc = http("GET", path, NULL, last_raw, sizeof(last_raw));
	if (rc != 0) {
		snprintf(err, sizeof(err), "%s", last_raw[0] ? last_raw : "fetch failed");
		nlist = 0;
		return -1;
	}
	parse_list(last_raw);
	if (!nlist && !err[0])
		snprintf(err, sizeof(err), "no agents in the status file");
	return 0;
}

static int do_stop(int i)
{
	char body[160], resp[512], path[80];
	int rc;

	if (i < 0 || i >= nlist || !list[i].can_stop)
		return -1;
	snprintf(body, sizeof(body), "{\"id\":\"%s\"}", list[i].id);
	snprintf(path, sizeof(path), "/stop");
	rc = http("POST", path, body, resp, sizeof(resp));
	if (rc != 0) {
		snprintf(err, sizeof(err), "%s", resp[0] ? resp : "stop failed");
		return -1;
	}
	snprintf(err, sizeof(err), "stop asked for %s", list[i].name);
	fetch_status();
	return 0;
}

static void draw(void)
{
	if (paused)
		return;
	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Agents", 1, C_TEXT, 0);
	ui_text(VW - 8 - ui_text_w("Home: back", 1), 8, "Home: back", 1, C_DIM, 0);
	ui_text(8, 32, url, 1, C_DIM, VW - 16);

	if (confirm >= 0 && confirm < nlist) {
		char q[96];
		ui_round(24, 70, VW - 48, 120, 10, C_CARD);
		snprintf(q, sizeof(q), "Stop %s?", list[confirm].name);
		ui_text(40, 90, q, 2, C_TEXT, VW - 80);
		ui_text(40, 114, "Only if you meant to. The laptop will send SIGTERM.", 1, C_DIM, VW - 80);
		ui_round(48, 140, 140, 36, 8, C_BAD);
		ui_text_c(48 + 70, 152, "Confirm", 2, 0xffffffffu);
		ui_round(VW - 48 - 140, 140, 140, 36, 8, C_OFF);
		ui_text_c(VW - 48 - 70, 152, "Cancel", 2, C_TEXT);
	} else {
		if (!nlist)
			ui_text(20, 80, err[0] ? err : "no agents (is the laptop server up?)", 1, C_NOTE, VW - 40);
		for (int i = 0; i < nlist; i++) {
			int y = ROW0 + i * (ROW_H + 2);
			char right[40];
			ui_round(8, y, VW - 16, ROW_H, 6, C_CARD);
			ui_text(16, y + 8, list[i].name, 1, C_TEXT, 200);
			if (list[i].note[0])
				ui_text(220, y + 8, list[i].note, 1, C_DIM, 80);
			snprintf(right, sizeof(right), "%s", list[i].status[0] ? list[i].status : "?");
			ui_text(VW - 16 - (list[i].can_stop ? 70 : 0) - ui_text_w(right, 1),
				y + 8, right, 1,
				!strcmp(list[i].status, "running") ? C_ON : C_DIM, 0);
			if (list[i].can_stop)
				ui_text(VW - 16 - ui_text_w("Stop", 1), y + 8, "Stop", 1, C_NOTE, 0);
		}
		if (err[0] && nlist)
			ui_text(12, VH - 14, err, 1, C_NOTE, VW - 24);
		ui_round(VW / 2 - 50, VH - 28, 100, 22, 6, C_BAR);
		ui_text_c(VW / 2, VH - 22, "Refresh", 1, C_TEXT);
	}
	ui_flush();
}

static int hit(int x, int y)
{
	if (confirm >= 0) {
		if (y >= 140 && y < 176 && x >= 48 && x < 188)
			return 100;	/* confirm */
		if (y >= 140 && y < 176 && x >= VW - 48 - 140 && x < VW - 48)
			return 101;	/* cancel */
		return 0;
	}
	if (y >= VH - 44 && y < VH - 22 && x >= VW / 2 - 50 && x < VW / 2 + 50)
		return 1;	/* refresh */
	for (int i = 0; i < nlist; i++) {
		int ry = ROW0 + i * (ROW_H + 2);
		if (y >= ry && y < ry + ROW_H && x >= 8 && x < VW - 8)
			return 10 + i;
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct ui_touch t = { 0 };
	unsigned long last = 0;
	int ts, bt, tty;

	load_config();
	if (argc >= 2 && !strcmp(argv[1], "--fetch")) {
		if (fetch_status() != 0) {
			fprintf(stderr, "agents: %s\n", err);
			return 1;
		}
		fwrite(last_raw, 1, strlen(last_raw), stdout);
		if (!strchr(last_raw, '\n'))
			putchar('\n');
		return 0;
	}

	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "agents: no screen or touch\n");
		return 1;
	}
	bt = ui_input("buttons");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	signal(SIGUSR1, on_sig);
	signal(SIGUSR2, on_sig);
	{
		FILE *f = fopen("/tmp/term.pid", "w");
		if (f) {
			fprintf(f, "%d\n", getpid());
			fclose(f);
		}
	}
	fetch_status();
	printf("agents: ready\n");
	fflush(stdout);
	draw();
	last = ui_ms();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int tap = 0;

		poll(p, bt >= 0 ? 2 : 1, 2000);
		if (resumed) {
			resumed = 0;
			ui_drain(ts);
			ui_drain(bt);
			draw();
			continue;
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (!paused && e.type == EV_KEY && e.value == 1 && e.code == KEY_HOME) {
				printf("agents: back\n");
				return 0;
			}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			int in;
			if (!ui_touch_event(&t, &e) || paused)
				continue;
			in = hit(t.x, t.y);
			if (t.down && !t.was)
				down_on = in;
			else if (!t.down && t.was && down_on && in == down_on)
				tap = in;
			t.was = t.down;
		}
		if (paused)
			continue;
		if (tap == 1) {
			fetch_status();
			ui_drain(ts);
			t.was = t.down = 0;
			draw();
			last = ui_ms();
		} else if (tap == 100) {
			do_stop(confirm);
			confirm = -1;
			ui_drain(ts);
			t.was = t.down = 0;
			draw();
			last = ui_ms();
		} else if (tap == 101) {
			confirm = -1;
			draw();
		} else if (tap >= 10 && tap - 10 < nlist) {
			int i = tap - 10;
			if (list[i].can_stop)
				confirm = i;
			draw();
		} else if (ui_ms() - last >= 4000) {
			if (confirm < 0)
				fetch_status();
			draw();
			last = ui_ms();
		}
	}
}
