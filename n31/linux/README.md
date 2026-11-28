# Linux on the iPod nano 7G (test)

A mainline Linux kernel started by the same xboot handoff that starts iOS
and nanort. It runs from memory only: a busybox shell on the iPod's screen
and on the serial console, the touch screen and buttons as input devices.
The iPod's own files can be read (read-only flash driver, below); the
driver has no way to write or erase the flash.

Status: runs in NanoEmu. Not yet run on an iPod.

## Build

Needs the bare-metal `arm-none-eabi-` GCC (14.2 used), `make`, `curl`,
`xz`, `bc`, `cpio`, `python3`.

    make                    # -> build/linux/linux-nano7.bin
    make run                # boot it in NanoEmu (console on stdout)

The sources are downloaded at build time at fixed versions and checked
against their SHA-256 (see the top of the Makefile); none of them is kept
in this repository:

| What | Version | Used for |
|---|---|---|
| Linux | 6.18.65 (longterm) | the kernel |
| musl | 1.2.5 | C library for the programs in the initramfs (static) |
| busybox | 1.37.0 | shell and tools (static) |
| Tiny LLM (`tllm.c`, `tllm.h`, `mkmodel.py`) | nano7kit, fixed commit, MIT | the `story` program |
| stories260K model and tokenizer | karpathy/tinyllamas, fixed commit, MIT | the `story` program (about 1 MB) |
| doomgeneric | ozkl/doomgeneric, fixed commit, GPL-2.0 | the `doom` program |
| Freedoom | 0.13.0 release zip, BSD-3-Clause (sha256 as in the project's signed CHECKSUM file) | `make freedoom`: the WAD for the iPod and the tests; not in the bundle |

The text font of the on-screen terminal is the kernel's own 8x8 font, turned
into a header at build time (`tools/font2h.py`).

`LINUX_DL=/some/folder` reuses tarballs that are already downloaded. The
whole build (musl, busybox, kernel) takes a few minutes; the kernel alone
about 45 seconds. `tools/musl-cc` turns the bare-metal compiler into a
Linux one for musl (no separate Linux toolchain is needed).

## What is in the bundle

`pack_linux.py` makes an XBOT bundle like nanort's, with the xboot stub
(`../xboot/stub.S`) at the front:

| Address | What |
|---|---|
| 0x09000000 | `shim.S`/`shim.c`: checks, then jumps to Linux |
| 0x09001000 | zImage (initramfs inside; it unpacks itself to 0x08008000) |
| 0x09f00000 | device tree (`nano7.dts`) |
| 0x0bd00000 | file table (as nanort's: no files, the CRC-32, the split entry) |
| 0x0be00000 | framebuffer, 240 x 432, 32-bit (left out of Linux's memory) |

Linux gets 0x08000000 to 0x0be00000 (62 MB). The shim checks, before
anything else runs, that the file table is there (red screen if not), that
the bundle was loaded in one piece (orange) and that the CRC-32 matches
(yellow). On a problem it prints the reason on serial and restarts the iPod
after 10 seconds through the watchdog.

## Drivers (`kernel/arch/arm/mach-nano7`, GPL-2.0)

Each one follows what iOS does on the same hardware
(`xnu/pexpert/arm/pe_s5l8740_n31.c` in this repository) or nanort:

- `timer.c`: the 1 MHz counter as clock and for `udelay`; timer channel B
  (VIC line 8) as a periodic 100 Hz tick. Channel B is 16 bits wide, so it
  is only used periodically, set up and acknowledged as
  `S5L8740_timer_enabled` / `handle_interrupt` do (12 MHz with prescaler 2 on
  the iPod, 3 MHz in NanoEmu, told apart as `n31_is_real_hw()` does). It also
  sets the interrupt glue and priority registers that
  `S5L8740_interrupt_init` sets and the mainline `pl192-vic` driver does not.
- `console.c`: UART3 as `/dev/hvc0` (polled) and as earlycon; restart as
  `n31_wdt_reboot` (interrupts off, one watchdog write, wait). A kernel
  panic restarts the iPod after 10 seconds.
- `lcd.c`: sends the framebuffer to the DSI panel 20 times a second (the
  panel keeps its own copy and only updates on a "memory write"), in the
  order of `n31_lcd_present_fmt`: wait for the bridge to be idle, set the
  window, start the transfer, hold the bridge 20 ms, release. The
  framebuffer itself is mainline `simple-framebuffer`, with the mainline
  text console on it.
- `buttons.c`: Home, Power, Play/Pause, Volume +/- as key events, polled
  (same reads as nanort). Holding Home for 2 seconds restarts the iPod.
- `touch.c`: the touch screen as a touch input device, polled every 10 ms.
  It uses `n31_touch_transport.c` from this repository (MIT), copied into
  the kernel tree at build time.

- `nand.c`: the iPod's flash, read-only, as `/dev/nanda` (the iPod's data
  volume). Same reads as the iOS kernel (`n31_nand.c` in this repository's xnu): the
  iOS app looks every block of the volume up in the iPod software's own
  tables before Linux starts and leaves a map ("N31N" v1, with a CRC) at
  0x0be80000; the driver checks the map, finds the read mode with a test
  read, and reads 16 KB flash pages by DMA. Every 4 KB block carries its
  FTL tag (its block number); a wrong tag gives an I/O error, never wrong
  data. Linux mounts the volume read-only at `/mnt/ipod` at start.
  No write path is compiled in at all:
  - only read commands (0x90 ID, 0x0a/0x37 read setup, 0x77/0x7d/0x79/0x7a
    status and start) and read transfer values can be sent, checked at
    build time (`BUILD_BUG_ON_MSG`, one function does every register write,
    and only to read registers);
  - no reset, no set-feature, no program, no erase;
  - `tools/check_nand_ro.py` checks the source before every kernel build,
    and `tests/nand_ro_build.sh` (in `make test`) plants 20 kinds of write
    path in a copy of the driver and checks that each one stops the build;
  - the block device is read-only (writes refused, `EROFS` on open for
    writing, the disk marked read-only).
  No map (older app, other flash geometry, more than 32000 runs) means no
  device. `/sys/block/nanda/nand_stats` shows reads, cache hits and tag
  errors.

`kernel/0001-arm-add-mach-nano7.patch` adds the folder to the kernel's ARM
build. `kernel/nano7.config` is the kernel configuration (on top of
`allnoconfig`).

## The initramfs

`initramfs/init` mounts the usual file systems and starts two shells: one on
the serial console and one on the iPod's screen.

- `term` (`initramfs/term.c`): the screen shell, held sideways (Home on the
  right) like Tiny LLM, with an on-screen keyboard: three layers (letters,
  `123`, symbols), Shift (twice for capitals), Ctrl (Ctrl-C works), Del.
  Volume +/- = command history, Play/Pause = Enter, Power = hide or show
  the keyboard (more lines of text).
- `paint` (`initramfs/paint.c`): draw with a finger, buttons light up a
  mark, Play clears the screen, Power goes back to the shell.
- `story [start text]` (`initramfs/story.c`): Tiny LLM as a normal Linux
  program. It uses the model the Tiny LLM app keeps on the iPod
  (`/Apps/Data/TinyLLM/model.bin`, read through `/mnt/ipod`) when it is
  there and fits in memory, otherwise the small 260K model built in.
  `story -m FILE` picks a model file.

### Doom

`doom` (`doom/doom_nano7.c`, GPL-2.0, with doomgeneric) plays Freedoom.
The game data (28.8 MB) stays on the iPod: copy `freedoom1.wad` (or
`freedoom2.wad`) from `make freedoom` (`$(OUT)/freedoom/`) into
`Apps/Data/Doom/` on the iPod; Linux reads it through the read-only flash
driver. No id Software WAD is used or looked for. Held sideways, Home on
the right, the picture scaled to 384 x 240:

| Control | In the game | In the menus |
|---|---|---|
| touch, left two thirds | a stick from where the finger lands: up/down forward/back, left/right turn, far = run | up/down moves |
| touch, right third | fire | select |
| Play/Pause | fire | select |
| Volume + | use (doors, switches) | "yes" |
| Volume - | next weapon | |
| Power | menu | back out |
| Home | map; held 2 s: back to the iPod | |

Before the game, `doom` checks the WAD (its structure, then the size and
CRC-32 of the Freedoom 0.13.0 file, with a progress bar) and the free
memory (Doom's 16 MB plus 6 MB), and shows a plain screen instead of
starting when the WAD is missing, damaged or another version, or memory is
short; Doom's own fatal errors also go on the screen. Any button then goes
back to the shell. `doom -iwad FILE` plays another WAD (structure check
only). Settings and saved games are kept in `/tmp/doom` (memory), so they
are gone after a restart; nothing is written to the iPod. No sound.

## Tests

`make test` runs `tests/run.sh`: the iPod's memory mapped at 0x08000000 on
the computer, then the iOS app's own checks and placement code
(`tests/nanoapp_place.c`, a copy of the app's `nanort_place`), the stub's
copies and the shim's checks, with the app at hundreds of places in memory,
800 damaged files and 800 damages in memory after the app's checks.
`tests/conditions.py` makes bundles for NanoEmu placed as the app places
them, plus damaged, two-piece, no-table and wrong-place ones (each must be
refused). `make dirty` builds a test-only bundle whose check program first
leaves the hardware messy (other timers running, all interrupts on, the
screen bridge busy) before Linux starts.

`make nand-test` (NanoEmu, about 30 s) builds a 48 MB FAT32 volume with
4 KB sectors, scatters it over an emulated flash with the iOS page layout
and some bad banks (`tests/nand_store.py`), and checks: Linux mounts it
read-only by itself and every file is identical; six kinds of write are
refused; the flash file is unchanged and the flash saw nothing but read
commands; a wrong map run gives I/O errors and no wrong data; a damaged or
missing map gives no device. With `NANOAPPS_IOS_C=.../apps/ios/ios.c`
(NanoApps `cursor/linux-nand-map`) it also runs the iOS app's own map code
on the computer against the volume (`tests/app_volmap.py`), boots with the
app's map, and checks that `story` tells a story with the model stored on
the emulated iPod.

`make doom-test` (NanoEmu, about 5 minutes, screenshots in
`$(OUT)/doom-test/shots`): with `freedoom1.wad` on the emulated iPod, the
title and demo, the menu, a new game, moving with the touch stick, firing,
using, the map, quitting from the menu back to the shell (flash file
unchanged); with memory taken until just enough is left, the three largest
maps of the WAD load and run; with less, the "Not enough memory" screen;
no WAD, a WAD with 16 bytes changed, a cut WAD and a damaged lump
directory each give their screen.

## On a real iPod

The iOS app branch `cursor/linux-boot` (NanoApps) shows a "Linux" row when
`/iOS/linux.bin` is on the iPod and starts it through the same checked path
as nanort (never Auto-Boot). The storage map comes from the branch
`cursor/linux-nand-map`; without it Linux runs without the iPod's files.
See PR notes 19 and 20 for what has not been checked on hardware yet.
