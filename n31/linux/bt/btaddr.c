// SPDX-License-Identifier: GPL-2.0
/*
 * btaddr: gives the Bluetooth controller its address when it has none.
 * A BCM2076B1 without its patch reports the Broadcom default address
 * 20:76:A0:00:56:79, which Linux treats as no address: the controller then
 * stays "unconfigured" and bluetoothd does not use it. This sets the
 * address the iOS port of this project uses (n31/tools/n31_bluetool.c),
 * through the kernel's management socket (Set Public Address). It changes
 * nothing when the controller already has an address. Nothing is stored.
 * Usage: btaddr [XX:XX:XX:XX:XX:XX]
 */
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BTPROTO_HCI 1
#define HCI_DEV_NONE 0xffff
#define HCI_CHANNEL_CONTROL 3
#define MGMT_OP_READ_UNCONF_INDEX_LIST 0x0036
#define MGMT_OP_SET_PUBLIC_ADDRESS 0x0039
#define MGMT_EV_CMD_COMPLETE 0x0001
#define MGMT_EV_CMD_STATUS 0x0002

struct sockaddr_hci {
	unsigned short hci_family;
	unsigned short hci_dev;
	unsigned short hci_channel;
};

struct mgmt_hdr {
	uint16_t opcode, index, len;
} __attribute__((packed));

static int mgmt(int s, uint16_t op, uint16_t idx, const void *par, uint16_t len,
		uint8_t *rsp, int *rlen)
{
	uint8_t buf[512];
	struct mgmt_hdr *h = (void *)buf;
	struct pollfd p = { .fd = s, .events = POLLIN };

	h->opcode = op;
	h->index = idx;
	h->len = len;
	memcpy(buf + sizeof(*h), par, len);
	if (write(s, buf, sizeof(*h) + len) < 0)
		return -errno;
	for (;;) {
		int n;

		if (poll(&p, 1, 3000) <= 0)
			return -ETIMEDOUT;
		n = read(s, buf, sizeof(buf));
		if (n < (int)sizeof(*h) + 3)
			continue;
		if ((h->opcode != MGMT_EV_CMD_COMPLETE && h->opcode != MGMT_EV_CMD_STATUS) ||
		    (buf[6] | buf[7] << 8) != op)
			continue;
		if (rsp && rlen) {
			*rlen = n - (int)sizeof(*h) - 3;
			memcpy(rsp, buf + sizeof(*h) + 3, *rlen);
		}
		return buf[8];		/* mgmt status, 0 = success */
	}
}

int main(int argc, char **argv)
{
	const char *want = argc > 1 ? argv[1] : "00:1E:C2:31:07:01";
	struct sockaddr_hci a = { 31 /* AF_BLUETOOTH */, HCI_DEV_NONE, HCI_CHANNEL_CONTROL };
	uint8_t rsp[256], addr[6];
	unsigned int b[6];
	int s, st, n = 0, i, count;

	if (sscanf(want, "%x:%x:%x:%x:%x:%x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]) != 6) {
		fprintf(stderr, "btaddr: bad address %s\n", want);
		return 2;
	}
	for (i = 0; i < 6; i++)
		addr[i] = b[i];
	s = socket(31, SOCK_RAW | SOCK_CLOEXEC, BTPROTO_HCI);
	if (s < 0 || bind(s, (void *)&a, sizeof(a)) < 0) {
		perror("btaddr: management socket");
		return 1;
	}
	st = mgmt(s, MGMT_OP_READ_UNCONF_INDEX_LIST, HCI_DEV_NONE, NULL, 0, rsp, &n);
	if (st) {
		fprintf(stderr, "btaddr: cannot list controllers (%d)\n", st);
		return 1;
	}
	count = n >= 2 ? rsp[0] | rsp[1] << 8 : 0;
	if (!count) {
		printf("btaddr: the controller has its own address\n");
		return 0;
	}
	for (i = 0; i < count && 2 + 2 * i + 1 < n; i++) {
		uint16_t idx = rsp[2 + 2 * i] | rsp[3 + 2 * i] << 8;

		st = mgmt(s, MGMT_OP_SET_PUBLIC_ADDRESS, idx, addr, 6, NULL, NULL);
		printf("btaddr: hci%u %s %s\n", idx, want, st ? "not set" : "set");
		if (st)
			return 1;
	}
	return 0;
}
