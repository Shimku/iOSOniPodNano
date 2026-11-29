// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * nano7-check.gba: our own small Game Boy Advance program for checking the
 * iPod's GBA tile (the emulator, the picture, the buttons, the sound and
 * the battery save). Built with the bare-metal GCC from source here, so it
 * is free like the rest (GPL-2.0-or-later); no Nintendo code or logo.
 *
 * Screen (mode 3, 240 x 160):
 *   y 0-39    eight colour bars
 *   y 56-87   ten boxes, one per button (A B Select Start Right Left Up
 *             Down R L), white while pressed
 *   y 90-95   under each, a strip that turns green once that button has
 *             been pressed (since the start)
 *   y 100-119 a square moving left to right, one pixel per frame
 *   y 130-139 the frame count, 16 bits as boxes (white = 1), lowest left
 *   y 148-157 the number of times it was started with this save, 8 bits;
 *             right of it, for a big copy of this program (the tests pad
 *             it with a pattern, 1 MB blocks): how many blocks read back
 *             right (8 bits, x 130-221) and a box at x 226, green when
 *             all did, red when one did not
 * Sound: a square wave on channel 1, 440 Hz, 880 Hz while A is held,
 * silent while B is held.
 * Save: one byte of battery-backed SRAM counts the starts.
 */
#include <stdint.h>

#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define DISPCNT  REG16(0x04000000)
#define VCOUNT   REG16(0x04000006)
#define KEYINPUT REG16(0x04000130)
#define SOUND1CNT_L REG16(0x04000060)
#define SOUND1CNT_H REG16(0x04000062)
#define SOUND1CNT_X REG16(0x04000064)
#define SOUNDCNT_L REG16(0x04000080)
#define SOUNDCNT_H REG16(0x04000082)
#define SOUNDCNT_X REG16(0x04000084)
#define VRAM ((volatile uint16_t *)0x06000000)
#define SRAM ((volatile uint8_t *)0x0e000000)
#define ROM32(o) (*(volatile uint32_t *)(0x08000000 + (o)))

/* tells emulators this cartridge has 32 KB of battery-backed SRAM */
const char save_type[] __attribute__((used, aligned(4))) = "SRAM_V113";

static uint16_t rgb(int r, int g, int b)
{
	return (uint16_t)(r | g << 5 | b << 10);
}

static void box(int x, int y, int w, int h, uint16_t c)
{
	for (int j = y; j < y + h; j++)
		for (int i = x; i < x + w; i++)
			VRAM[j * 240 + i] = c;
}

static void wait_vblank(void)
{
	while (VCOUNT >= 160)
		;
	while (VCOUNT < 160)
		;
}

static void tone(int hz2048)	/* rate register value; 0: off */
{
	if (!hz2048) {
		SOUND1CNT_H = 0;	/* volume 0 */
		SOUND1CNT_X = 0x8000;
		return;
	}
	SOUND1CNT_H = (uint16_t)(0x2 << 6 | 10 << 12);	/* duty 50%, volume 10/15 */
	SOUND1CNT_X = (uint16_t)(0x8000 | hz2048);	/* restart, continuous */
}

int main(void)
{
	static const uint16_t bars[8] = { 0x7fff, 0x03ff, 0x7fe0, 0x03e0, 0x7c1f, 0x001f, 0x7c00, 0x0000 };
	uint16_t frame = 0, starts, seen = 0;
	int x = 0, last = -1;

	DISPCNT = 3 | 1 << 10;	/* mode 3, background 2 */
	for (int i = 0; i < 8; i++)
		box(i * 30, 0, 30, 40, bars[i]);
	box(0, 40, 240, 120, rgb(2, 2, 6));

	starts = SRAM[0];
	if (SRAM[1] != 0x5a)	/* new save */
		starts = 0;
	starts++;
	SRAM[0] = (uint8_t)starts;
	SRAM[1] = 0x5a;
	for (int b = 0; b < 8; b++)
		box(8 + b * 14, 148, 10, 10, starts & (1 << b) ? 0x7fff : rgb(6, 6, 10));

	/* the tests' padding: in 1 MB block k (from 1), the word at each
	 * 64 KB is 0x4e000000 | k << 16 | j; read from the last block down,
	 * so the emulator has to page the game file */
	{
		int good = 0, wrong = 0;

		for (int k = 31; k >= 1; k--) {
			int ok = 1;

			if (ROM32((uint32_t)k << 20) != (0x4e000000u | (uint32_t)k << 16))
				continue;
			for (uint32_t j = 1; j < 16; j++)
				if (ROM32(((uint32_t)k << 20) + (j << 16)) != (0x4e000000u | (uint32_t)k << 16 | j))
					ok = 0;
			if (ok)
				good++;
			else
				wrong++;
		}
		for (int b = 0; b < 8; b++)
			box(130 + b * 12, 148, 8, 10, good & (1 << b) ? 0x7fff : rgb(6, 6, 10));
		if (good || wrong)
			box(226, 148, 10, 10, wrong ? rgb(31, 0, 0) : rgb(0, 31, 0));
	}

	SOUNDCNT_X = 0x80;		/* sound on */
	SOUNDCNT_L = 0x1177;		/* channel 1 left and right, full master */
	SOUNDCNT_H = 0x0002;		/* PSG at 100% */
	SOUND1CNT_L = 0;

	for (;;) {
		uint16_t keys = (uint16_t)~KEYINPUT & 0x3ff;
		int want;

		wait_vblank();
		for (int k = 0; k < 10; k++)
			box(5 + k * 23, 56, 20, 32, keys & (1 << k) ? 0x7fff : rgb(8, 8, 12));
		seen |= keys;
		for (int k = 0; k < 10; k++)
			box(5 + k * 23, 90, 20, 6, seen & (1 << k) ? rgb(0, 31, 0) : rgb(4, 4, 8));
		box(x, 100, 20, 20, rgb(2, 2, 6));
		x = frame % 220;
		box(x, 100, 20, 20, rgb(31, 20, 0));
		for (int b = 0; b < 16; b++)
			box(8 + b * 14, 130, 10, 10, frame & (1 << b) ? 0x7fff : rgb(6, 6, 10));
		/* 440 Hz: 2048 - 131072 / 440 = 1750; 880 Hz: 1899 */
		want = keys & 2 ? 0 : keys & 1 ? 1899 : 1750;
		if (want != last) {
			tone(want);
			last = want;
		}
		frame++;
	}
}
