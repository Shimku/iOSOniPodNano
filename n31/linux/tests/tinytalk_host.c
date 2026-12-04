/* Host harness for initramfs/tinytalk.c (tests/tinytalk_test.py drives it).
 *   tinytalk_host MODEL tok TEXT            token ids of TEXT
 *   tinytalk_host MODEL logits TEXT         the 5 largest logits after TEXT
 *   tinytalk_host MODEL chat [-t T] MSG...  one reply per message (one
 *                                           conversation; -t 0 greedy); a
 *                                           MSG "selftest" runs Chat's self-test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../initramfs/tinytalk.h"

int main(int argc, char **argv)
{
	if (argc < 4) { fprintf(stderr, "usage: %s MODEL tok|logits|chat ...\n", argv[0]); return 2; }
	char err[200];
	TinyTalk *t = tinytalk_open_file(argv[1], err, sizeof err);
	if (!t) { fprintf(stderr, "open: %s\n", err); return 1; }
	if (!strcmp(argv[2], "tok")) {
		int ids[1024];
		int n = tinytalk_encode(t, argv[3], ids, 1024);
		for (int i = 0; i < n; i++) printf("%s%d", i ? " " : "", ids[i]);
		printf("\n");
	} else if (!strcmp(argv[2], "logits")) {
		int ids[256];
		int n = tinytalk_encode(t, argv[3], ids, 256);
		float *lg = malloc(sizeof(float) * tinytalk_vocab(t));
		tinytalk_logits(t, ids, n, lg);
		for (int k = 0; k < 5; k++) {
			int best = -1;
			for (int i = 0; i < tinytalk_vocab(t); i++)
				if ((best < 0 || lg[i] > lg[best]) && lg[i] > -1e29f) best = i;
			printf("%d %.4f\n", best, lg[best]);
			lg[best] = -1e30f;
		}
		free(lg);
	} else if (!strcmp(argv[2], "chat")) {
		int a = 3;
		if (a + 1 < argc && !strcmp(argv[a], "-t")) { tinytalk_set_temperature(t, (float)atof(argv[a + 1])); a += 2; }
		tinytalk_set_seed(t, 1);
		for (; a < argc; a++) {
			char out[600];
			double secs, first;
			if (!strcmp(argv[a], "selftest")) {	/* the Chat command, between messages */
				char rep[1200];
				int r = tinytalk_selftest(t, 0, rep, sizeof rep);
				printf("%sselftest %d\n", rep, r);
				continue;
			}
			int n = tinytalk_reply(t, argv[a], out, sizeof out, 40, NULL, NULL, &secs, &first);
			printf("reply %d: %s\n", n, out);
			printf("tokens %d (reply %d)\n", tinytalk_tokens(t), tinytalk_last_tokens(t));
		}
	}
	tinytalk_close(t);
	return 0;
}
