# Game Boy Advance (freely licensed games bundled, untested on a real iPod)

The GBA tile on the home screen runs Game Boy Advance games on the iPod's
screen held sideways (Home on the right), with the touch panel as the
D-pad and the buttons, the iPod's own buttons for A, B, Start and the
menu, and sound through the same driver and ear-safety ceiling as
everything else. Nothing is ever written to the iPod. Only freely
licensed games come with it; your own `.gba` files are optional.

## Parts

- gpSP (libretro's `gpsp`, GPL-2.0) at commit `5819380c`, downloaded at
  build time and checked by SHA-256 (`gba.mk`), with its ARM recompiler
  (it turns the GBA's ARM and Thumb code into the iPod's ARM code as the
  game runs) and its open-source GBA BIOS (Normmatt and the VBA/VBA-M
  team, GPL-2.0), so no Nintendo file is needed or used. The game starts
  straight away (no BIOS intro). Built with `tools/musl-cc` for ARMv7.
- `gpsp-nano7.patch`: two small changes. How much of the game is kept in
  memory is set by the front end (gpSP takes up to 32 MB); the rest is
  read from the file as needed. And the recompiler's instruction cache
  flush calls ours: the bare-metal GCC this is built with treats
  `__clear_cache` as a built-in that does nothing without an OS, which
  would leave stale instructions in the Cortex-A8's cache.
- `gba_cache.c` (ours): that flush, through Linux's ARM `cacheflush`
  system call (as glibc does), counted for the report. NanoEmu has no
  caches, so only the count shows it there (about 740 flushes in a
  CASCADE7 session).
- `gba_nano7.c` (ours, GPL-2.0-or-later): the front end (`/bin/gba`):
  checks the game file and the memory, the chooser and the pages, the
  picture (240 x 160 at 1.5 times, 360 x 240, in the middle of the
  432 x 240 screen; each source pixel is looked up once and written to
  its two or three screen pixels), touch and buttons, the sound (gpSP
  makes 32768 Hz; a thread plays it at 44100 Hz through
  `sound/nanosnd.h`, wired or Bluetooth, never above -20 dB), the menu,
  saves, and the figures at the end. The program (659 KB) is kept
  xz-packed in the RAM disk (190 KB, `/usr/lib/packed/gba.xz`) and
  `/bin/gba` (`initramfs/xzrun`) unpacks it into RAM only while it runs
  (it deletes the copy as it starts), so Chat's 42M still fits with
  Bluetooth off. Quake is kept the same way now.
- `check/` (ours, GPL-2.0-or-later): `nano7-check.gba`, a 2 KB GBA
  program built here with the bare-metal GCC (no Nintendo logo or code):
  colour bars; a box per button, white while held, with a strip under it
  that turns green once the button was pressed; a square moving one
  pixel a frame; the frame count and the number of starts (kept in its
  battery save) as rows of bits; a 440 Hz tone (880 Hz while A is held,
  silent while B is held). For a big copy padded with a pattern (the
  test makes one), it also reads every 1 MB block back and shows the
  result, which checks reading the game from the file.

## Games

| Game | Where from | Licence | Size |
| --- | --- | --- | --- |
| CASCADE7 v1.0.0 (Mick Schroeder): a 7 x 7 falling-disc number puzzle | the author's release file, unchanged (`gba.mk` checks its SHA-256) | MIT (code, graphics and sound); built with Butano (zlib) and the libraries it includes (each permissive) and devkitARM's `gba_crt0.s` (MPL-2.0) | 225 KB |
| nano7-check | built here from `check/` | GPL-2.0-or-later | 2 KB |

`make gba-games` puts both in `$(OUT)/gba-games/` with CASCADE7's
licence and readme; the kit's extra carries them with every licence
text, the Butano licence folder at the commit the game uses and the
`gba_crt0.s` source (MPL-2.0 asks for it). Neither is in this
repository. "CASCADE7" and its logo are the author's trademarks; the
file is passed on unchanged under its name.

On the iPod: `Apps/Data/GBA/*.gba`. With one game the tile starts it;
with more, a list (up to 8; Play: the first). Your own games go there
too. Before starting, the file is checked: size (up to 32 MB) and the
GBA header's check byte; for the two bundled games also size and CRC-32
(a few ms). No games: a "No GBA games" page; a damaged or wrong file: a
"Game file problem" page. Any button then goes back. `gba GAME.gba`
starts one from the shell (`-frames N` stops after N frames, for the
tests).

The game's battery save goes to `/tmp/gba/GAME.sav` (RAM) when you quit
and is loaded at the next start; the menu's save state goes to
`/tmp/gba/GAME.state`. Both are gone when Linux ends. The iPod's files
are only read (and mounted read-only anyway).

## Controls

| Control | GBA button |
| --- | --- |
| finger down on the left half of the picture, then slide | D-pad (10 px from where the finger went down; the centre follows a long slide, so you never have to go back) |
| tap or hold on the right half: upper / lower | B / A |
| the strip left / right of the picture | L / R |
| Volume + / Volume - | A / B |
| Play/Pause | Start |
| Power | the menu: Resume, Select, Save state, Load state, Quit |
| Home | held 2 s: back to the iPod (as everywhere) |

Quit shows a page with the figures for the session (frames a second,
59.7 being full speed; pictures drawn; how busy the processor was; how
often the sound ran dry; peak memory) for 10 s or until a button, then
the home screen. The same figures go to the log, with the buttons used.

## Memory

The tile needs, free: 9 MB (the program, the recompiler's caches of
2.4 MB, the GBA's own memory, the sound and the screen tables; the peak
measured in NanoEmu less the game was 3.4 to 4.5 MB before the caches
fill up) + 3 MB left for the rest of Linux + the game. The game is kept
in memory in 1 MB blocks as far as the memory allows; whatever does not
fit is read from the iPod's storage when the game needs it. So any game
starts with 13 MB free; less: a "Not enough memory" page.

In NanoEmu with the iPod's memory: about 39 MB free when the tile starts
with Bluetooth off (a 32 MB game: 27 MB of it in memory), about 7 MB
less with Bluetooth on and headphones connected. With memory taken until
14 MB were left, CASCADE7 ran; with 16 MB, the 32 MB test game ran with
4 MB of it in memory and read every block back right.

## Test

`make gba-test` (about 5 minutes; `tests/gba_emu.py`):

- play: Bluetooth off; the tile, the list, the check program: the
  picture (colour bars, about 60 frames a second), the tone on the
  wired output (440 Hz; 880 Hz while Volume + (A) is held; silent while
  Volume - (B) is held; the codec at the -20 dB ceiling); every GBA
  button through touch (four slides, the two halves, the two strips) and
  the iPod's buttons (Play, Select in the menu), read off the picture;
  save state, six seconds on, load state: the frame count is back; Quit,
  the figures page, back home; started again, the battery save counted
  2 starts. CASCADE7: title, Start, a game; three times the cursor moved
  by a slide and a disc dropped by a tap. Only saves in `/tmp/gba`, the
  iPod still read-only, the flash file unchanged
- big: a 32 MB copy of the check program (a user's game, not from the
  kit): 27 MB in memory, the rest read from the file; every block reads
  back right
- bt: Bluetooth on, NanoEmu's pretend headphones connected: the tone
  reaches the headphones, peaking below -20 dBFS; stopping it from
  outside (SIGTERM) ends it cleanly
- lowest: memory taken until just enough is left: CASCADE7 runs; with
  2 MB more, the 32 MB game runs with 4 MB of it in memory
- lowmem, missing, damaged (a changed CASCADE7, a file that is not a
  game): the three pages, a button goes back

Screenshots in `$(OUT)/gba-test/shots`.

`make gba-speed` runs each game for 20 s of game time in NanoEmu with
`-icount shift=0` (one instruction per nanosecond of guest time), so the
processor time gives the instructions per second of play:

| Game | Frames | Instructions per second of play | 342 MHz | 684 MHz |
| --- | --- | --- | --- | --- |
| nano7-check | 1200 in 20.1 s | about 90 million | 26% to 52% | 13% to 26% |
| CASCADE7 | 1200 in 20.1 s | about 129 million | 38% to 76% | 19% to 38% |

The last two columns are an **estimate (not measured)** of the share of
the iPod's processor the game would use at full speed (59.7 frames a
second), if it does 0.5 to 1 instructions per clock; the iPod runs at
342 MHz. Drawing the picture the cheaper way (each source pixel looked
up once) took CASCADE7 from about 160 to about 129 million. Bigger
commercial-style games do more work per frame than these two; the real figure also
depends on memory speed and caches, which NanoEmu does not model. When
the processor cannot keep up, pictures are skipped first (the sound sets
the pace); below that, the game slows down and the sound runs dry.

## Not tested on a real iPod

Everything. In particular: the real speed (above is an estimate; the
figures page after Quit gives the real one), the instruction cache flush
(NanoEmu has no caches), how the touch D-pad feels on the real panel,
the sound timing on the real codec and real headphones, and the real
memory left under Linux on the device.
