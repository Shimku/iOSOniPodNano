# Quake (optional game data, untested on a real iPod)

The Quake tile on the home screen runs `quake`: id Software's 1996 Quake
with its software renderer, drawn at the screen's own 432 x 240 (held
sideways, Home on the right), with touch controls and the iPod's buttons,
and sound through the same driver and ear-safety ceiling as everything
else. Nothing is ever written to the iPod.

## Parts

- Engine: quakegeneric (erysdren, GPL-2.0), the Quake source cut down to
  a small platform interface, like doomgeneric for Doom. Fetched at build
  time at a fixed commit and checked by SHA-256 (`quake.mk`). quakegeneric
  has no sound, so the sound mixer (`snd_dma.c`, `snd_mix.c`, `snd_mem.c`)
  comes from id Software's own GPL release of the Quake source
  (id-Software/Quake on GitHub), also fetched at a fixed commit. The plain
  C code is used (no x86 assembly).
- `quake_nano7.c` (ours, GPL-2.0): the screen (Quake's 8-bit picture turned
  sideways into the 32-bit framebuffer, with the touch controls drawn on
  top), the touch panel and buttons, files (read-only, see below), memory
  check, the start pages, and the game's timer.
- `quake_sound.c` (ours, GPL-2.0): Quake mixes at 22050 Hz into a ring;
  a thread plays it at 44100 Hz through `sound/nanosnd.h`, so it goes to
  the wired output or, while headphones are connected, to Bluetooth, at
  the iPod's volume and never above -20 dB (the kernel and `btpcm` keep
  that ceiling, not Quake).
- Built with the bare-metal compiler's enums widened to 4 bytes
  (`-fno-short-enums`): Quake reads its model files straight into structs
  that hold enums, and the default 1-byte enums made the player model fail
  to load.

## Game data

The data stays on the iPod and is only read (through the read-only flash
driver). Either:

- LibreQuake 0.09-beta, "lite" release (`make librequake` puts `pak0.pak`
  and `pak1.pak` and the licence files in `$(OUT)/librequake/`): copy both
  paks to `Apps/Data/Quake/LibreQuake/`. Licence: its art, models, sounds
  and maps are BSD-3-Clause; its game code (`progs.dat`) is GPL-2.0 (the
  release's `README-IMPORTANT-LICENCE-INFO`). The paks are not in this
  repository; the kit's optional extra carries them with their licences.
  `quake` checks both paks' size and CRC-32 (about 0.7 s in NanoEmu, with
  a progress bar) before starting.
- Your own `Apps/Data/Quake/id1/pak0.pak` (and `pak1.pak`), for example
  id Software's shareware episode. It is not included anywhere: its licence
  does not clearly allow passing it on. Only its structure is checked
  (a pak file holding `gfx.wad`, `progs.dat` and `maps/start.bsp`).

With both on the iPod, a page asks which to play (Play: LibreQuake).
`quake -data lq` or `-data id` picks from the shell. With neither, a "No
Quake game data" page says where to copy them; a damaged pak gives a
"Quake data damaged" page. Any button then goes back.

Settings, saved games and the console's `config.cfg` go to `/tmp/quake`
(RAM): the game folder there holds links to the paks on the iPod. Any
other write Quake tries is refused (sent to `/dev/null`, with a "refused
to write" line in the log). They are gone when Linux ends.

## Controls

Held sideways, Home on the right. The touch panel takes one finger at a
time, so moving and firing at once uses Play for fire.

| Control | In the game | In the menus |
|---|---|---|
| touch, left part of the screen | a stick from where the finger lands: up/down forward/back, left/right turn | up/down/left/right |
| touch, drag on the right part | look around (left/right, up/down) | |
| FIRE (bottom right) | fire | select (Enter) |
| JUMP (top right) | jump (also swims up) | back (Escape) |
| WPN (bottom middle) | next weapon | |
| Play/Pause | fire | select |
| Volume + | jump | up a row; "yes" in a yes/no box |
| Volume - | next weapon | down a row; "no" in a yes/no box |
| Power | menu | back out |
| Home | scores while held; held 2 s: back to the iPod | |

Always run is on (forward speed 400). The game ends from its menu (Quit,
then Volume + for "yes"), or by holding Power for 1 second (the
launcher closes it); the home screen comes back. At the end the log
says how many frames were drawn and which controls were used.

## Memory

Quake gets 16 MB for the game, and needs 6 MB more for the rest (screen
buffers, sound, the program), so it starts only with 22 MB free; less
gives a "Not enough memory" page (turn Bluetooth off, or restart Linux).
In NanoEmu: 44 MB free with Bluetooth off, 32 MB with Bluetooth on and
headphones connected; both run every LibreQuake map. With only 26 MB free
all 10 maps load and run, including the largest (lq_e0m2).

## Test

`make quake-test` (about 8 minutes; `tests/quake_emu.py`):

- play: Bluetooth off; the tile, the data check, the demo, the menu with
  FIRE and Play, New Game, the stick, looking, FIRE, JUMP, WPN, Play,
  Volume +/-, Home all act (Quake's own count of what was used, and the
  picture changes); game sound on the wired output with the codec at the
  -20 dB ceiling; quit from the menu back to the home screen;
  `config.cfg` in `/tmp/quake`, no refused writes, the iPod still
  mounted read-only, the flash file unchanged
- bt: Bluetooth on, NanoEmu's pretend headphones connected: the largest
  map plays and its sound reaches the headphones, peaking below -20 dBFS
- lowest: memory taken until just enough is left: every map loads and runs
- lowmem, missing, damaged: the three pages, a button goes back
- id: a pak made by the test from LibreQuake's files (not id's) at
  `Apps/Data/Quake/id1/pak0.pak`: the chooser page, a tap picks it, it plays

Screenshots in `$(OUT)/quake-test/shots`.

`make quake-speed` runs LibreQuake's first demo as a time demo in NanoEmu
with `-icount shift=0` (one instruction per nanosecond of guest time), so
the frames per second it prints give the instructions per frame:
4527 frames in 35.6 s of guest time (127 frames/s in NanoEmu), so about
7.9 million instructions per frame at 432 x 240 (rendering, sound mixing,
the sideways copy to the screen). Estimate (not measured) for the iPod's
CPU at 342 MHz, if it does 0.5 to 1 instructions per clock: about 22 to
43 frames/s; at the experimental 684 MHz about 43 to 87. A time demo
plays a recording, so it leaves out the game's own logic (monsters,
physics; small in Quake), and the real figure also depends on memory
speed and caches, which NanoEmu does not model.

## Not tested on a real iPod

Everything. In particular: the real speed (above is an estimate), the
touch panel's feel for the stick and looking, the sound timing on the real
codec and on real headphones, and whether 22 MB is enough room under a
real iPod's memory use.

## Packed in the RAM disk

Since the GBA tile was added, `quake` is kept xz-packed in the RAM disk
(`/usr/lib/packed/quake.xz`, 177 KB instead of 422 KB) and `/bin/quake`
(`initramfs/xzrun`) unpacks it into `/tmp` only while it runs; Quake
deletes that copy as it starts. This keeps Chat's 42M fitting with
Bluetooth off. Nothing else about Quake changed.
