# Linux on the iPod nano 7G (test)

A mainline Linux kernel started by the same xboot handoff that starts iOS
and nanort. It runs from memory only: a busybox shell on the iPod's screen
and on the serial console, the touch screen and buttons as input devices,
and the headphone output as an ALSA sound card.
The iPod's own files can be read (read-only flash driver, below); the
driver has no way to write or erase the flash.

Status: runs in NanoEmu. Not yet run on an iPod.

## Build

Needs the bare-metal `arm-none-eabi-` GCC (14.2 used), `make`, `curl`,
`xz`, `bc`, `cpio`, `python3`.

    make                    # -> build/linux/linux-nano7.bin
    make run                # boot it in NanoEmu (console on stdout)
    make os-tiles           # -> build/linux/os/linux-os.bin: what the
                            #    Android, Sailfish and Chat Home tiles start

On a Mac (tested on Apple silicon): `brew install make gnu-sed coreutils
squashfs mtools` and put GNU make, sed and install first on the PATH
(`/opt/homebrew/opt/{make,gnu-sed,coreutils}/libexec/gnubin`); the
Bluetooth userland also needs `meson`. The Makefile does the rest on its
own: the kernel's host programs get `<elf.h>` (musl's copy, from the musl
source this build downloads anyway) and the few Linux-only names in
`tools/macos`. Build NanoEmu (`third_party/NanoEmu/emulator/build.sh`)
with the Mac's own sed, not GNU sed.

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
| minimp3 (`minimp3.h`) | lieff/minimp3, fixed commit, CC0 | MP3 decoding in `play` and `music` |
| minimp4 (`minimp4.h`) | lieff/minimp4, fixed commit, CC0 | reading MP4/M4A files in `play` and `music` |
| FAAD2 (`libfaad` only) | 2.11.4 release tag, GPL-2.0-or-later | AAC decoding (fixed point) in `play` and `music` |
| zlib (the inflate part) | 1.3.1 release, zlib licence | unpacking the iPod's compressed `iTunesCDB` in `music` |
| Chocolate Doom | 3.1.1 release tag, GPL-2.0 (only `i_oplmusic.c`, `midifile.c`, and the Nuked OPL3 emulator `opl3.c` with `opl_queue.c`) | Doom's music |
| ScummVM | 2026.4.0 release, GPL-3.0-or-later (only the Sky, Queen, Lure and Drascula engines and what they need) | the `scummvm` tile (packed with xz, unpacked into RAM while a game runs) |

Licences: the programs that use FAAD2 (`play`, `music`) are GPL-2.0-or-later
as a whole, like the kernel and Doom parts already are; FAAD2's README
forbids non-GPL use, so this stays a GPL branch. fdk-aac is not used: its
licence (the Fraunhofer FDK AAC licence) is not a free software licence.

The text font of the on-screen terminal is the kernel's own 8x8 font, turned
into a header at build time (`tools/font2h.py`).

The build is repeatable: the kernel's build time and number are fixed
(`BUILD_TIME`), so the same sources give the same `linux-nano7.bin` byte
for byte, and the tests and the kit use the same file.

`LINUX_DL=/some/folder` reuses tarballs that are already downloaded. The
whole build (musl, busybox, kernel) takes a few minutes; the kernel alone
about 45 seconds. `tools/musl-cc` turns the bare-metal compiler into a
Linux one for musl (no separate Linux toolchain is needed); `tools/musl-c++`
does the same for C++ (ScummVM), with GCC's own `libsupc++` for `new`,
`delete` and the other run-time support, and `tools/musl-cxxrt.c` for the two
things that library expects from a C library besides musl.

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
- `nano7-cpufreq.c`: the CPU clock for cpufreq (CLKCON +0x00: source and
  divider bits). It always reports the clock (`scaling_cur_freq`); on an
  iPod running iOS that is 342 MHz (PLL1 684 / 2). It offers 133 and 342
  MHz, the two clocks iOS's own frequency scaling uses, and changes the
  clock only after `echo 1 > /sys/module/nano7_cpufreq/parameters/enable`:
  how iOS makes the switch (from code in its fast internal RAM, maybe
  touching other dividers too) is not known, so changes are off by default.
  684 MHz (PLL1 / 1) is offered only with `nano7_cpufreq.max684=1` on the
  kernel command line: it appears only as a proposed experiment in
  NanoEmu's research notes, no iOS, NanoApps or nano7kit code uses it. The
  governor is `userspace`, so nothing changes by itself; the default is the
  clock iOS left. Sources: NanoEmu's `docs/research/oc.md` (a device
  snapshot of the clock registers) and `nano7_power.c`.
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
- `audio.c`: the headphone output as ALSA card 0 ("iPod nano
  headphones"): 16-bit stereo at 44.1 or 48 kHz, playback only. Same
  hardware steps as the iOS kernel's audio code (`N31Peripherals.cpp`):
  the I2S0 clock and MCLK on, the two I2S pins, the codec (on serial port
  0) set up with iOS's headphone sequence, I2S0 fed by DMA engine 1
  channel 2 from a ring of descriptors that point at each other, and, as
  in iOS, no interrupt: a 10 ms timer reads the DMA source address to see
  how far playback is. The codec transfers themselves are done the way
  the iOS touch transport drives the same kind of serial port (with the
  START bit); the iOS audio code's own SPI0 routine never sets it, and in
  NanoEmu the codec then never answers.
  **Ear safety:** the level starts at -36 dB and can never go above
  -20 dB (the level iOS starts at); the driver clamps every write to the
  codec, whatever a program asks for. `nano7_audio.max_db=N` on the
  kernel command line moves that ceiling (-76 to 0). The output is muted
  whenever nothing plays. Controls: "Headphone Playback Volume" (dB) and
  "Headphone Playback Switch"; `/sys/bus/platform/devices/3ca00000.audio/codec_level`
  reads back what the codec really holds.

- `nano7-usb.c`: USB device mode, for the USB serial console below. Off
  until `nano7_usb.enable` is set to 1 (`usbserial on`, from the Settings
  tile); until then nothing touches the USB hardware and dwc2 (mainline
  Linux's driver for this Synopsys controller, at 0x38400000) waits for its
  PHY. When on, it powers the PHY and the USB clocks with the exact
  sequence the iOS kernel's driver for this iPod uses (`n31_usb_blk.c` in
  this repository, `dwc2_hardware_init`; the boot ROM does the same, as
  NanoOS documents), and stands in for the controller's interrupt, whose
  number is not known (the sources disagree), by checking the controller
  every 10 ms, as the iOS driver polls too. dwc2 gets the iOS driver's
  settings (no DMA, 16-bit UTMI+ PHY, the same FIFO split) through
  `kernel/0002-usb-dwc2-s5l8740-params.patch`. The PHY stays powered after
  `usbserial off` until the iPod restarts (how to turn it off is not
  known); the computer is disconnected.

`kernel/0001-arm-add-mach-nano7.patch` adds the folder to the kernel's ARM
build; `kernel/0002-usb-dwc2-s5l8740-params.patch` adds the dwc2 settings
for this SoC. `kernel/nano7.config` is the kernel configuration (on top of
`allnoconfig`). Its USB part is device mode with the serial (ACM) function
only: `tools/check_usb_gadget.py` fails the build if the kernel could offer
mass storage or any other USB function (or the interfaces through which a
program could), so the iPod's storage can never be offered over USB.

## The initramfs

`initramfs/init` mounts the usual file systems, starts a shell on the
serial console and the home screen on the iPod's screen (if the home screen
fails three times in a row, `term` instead).

- `launcher` (`initramfs/launcher.c`): the home screen, held sideways (Home
  on the right), with ten tiles in four rows: Shell, Story, Doom; Music,
  Paint, Chat; Quake, ScummVM, GBA; Settings. A tap starts the program,
  and the home screen comes back when it ends (Shell, Story, Chat, Music
  and Settings: Home; Paint: Power; Doom and Quake: quit from their menus;
  ScummVM and GBA: Quit in their menus, on Power).
  The top line shows the time since start, free memory, the headphone level
  and whether the iPod's files are there. Like `term`, it hands the screen
  over to `doom` or `paint` started from the serial shell (`/tmp/term.pid`,
  SIGUSR1/SIGUSR2). `initramfs/ui.h` has the drawing and touch helpers it
  shares with `music`.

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
- `llm` (`initramfs/llm.c`, the Chat tile, runs in `term`): type a
  beginning on the on-screen keyboard, Play/Enter, and Tiny LLM writes on
  from it word by word; each answer ends with its tokens per second. It
  uses the biggest Tiny LLM model file in `Apps/Data/TinyLLM/` on the iPod
  (read-only) that fits the low-memory rule (model file + its work memory
  + 6 MB to spare, all free before loading, the same spare as Doom; see
  "Chat" below), names the ones it skips, and otherwise the 260K model built
  in. If a model was asked for (`llm -m FILE`) or none of the iPod's fits,
  a full-screen "Not enough memory" page gives the numbers (Play: use the
  built-in model, Home: back). `llm -l` lists the models and whether they
  fit; `llm -p TEXT` gives one answer without the keyboard. The models are
  TinyStories models: they continue a story, they do not follow
  instructions or remember earlier turns. (Busybox already has a `chat`
  command, for modems, hence the name.)
- `play FILE` (`sound/play.c`): plays a WAV (8, 16, 24 or 32-bit PCM, any
  rate, mono or stereo), an MP3 (minimp3) or AAC in an M4A/MP4 file
  (minimp4 and FAAD2; tested with AAC-LC) through the headphones. A name
  that is not found as given is looked for under `/mnt/ipod`, so
  `play Music/song.mp3` plays `Music/song.mp3` from the iPod. Volume +/-
  change the level by 2 dB (within the ceiling), Play/Pause pauses, `q`
  stops. `play -t [HZ [SECONDS]]` plays a test tone. Songs with Apple's
  DRM (old iTunes Store purchases) cannot be played. `sound/decode.c` is
  the decoder `play` and `music` share.
- `music` (`sound/music.c`): plays the songs already on the iPod. It reads
  the iPod's own library, `iPod_Control/iTunes/iTunesCDB` (zlib-compressed,
  as the nano 6G and 7G keep it) or `iTunesDB`, read-only, in the layout the
  iPodLinux wiki and libgpod document (`sound/itdb.c`: the track records
  and their title, artist, album, genre and file location). Songs list
  sorted by artist, album and track number: drag to scroll, tap to play.
  Now Playing: title, artist, album, format, a time line, and previous /
  play-pause / next. Play/Pause pauses, Volume +/- change the level by
  2 dB (the driver's ceiling still applies), Power switches between the
  list and Now Playing, Home stops and goes back to the home screen. Songs
  play one after the other with nothing lost in between; a song whose file
  cannot be opened is skipped. `music --list [DIR]` prints the library.
- `settings` (`initramfs/settings.c`, the Settings tile): the USB serial
  console switch (off at every start), its status, and a short how-to.
  Home goes back.
- `usbserial on|off|status` (`initramfs/usbserial`): turns the USB serial
  console on or off. On: `nano7_usb.enable=1`, dwc2 started, a configfs
  gadget (Linux Foundation id 1d6b:0104, "iPod nano Linux console") with
  the one function `acm.usb0`, and `usbconsole` (`initramfs/usbconsole`)
  on `/dev/ttyGS0`: the kernel log from the start, then new messages as
  they come. A line `log` sends the log again from the start; a line
  `shell` gives a shell there (`exit` goes back to the log). Nothing is
  written to the iPod.
- `vol [DB|+|-]`: shows or sets the headphone level.
  `sound/nanosnd.h` is the small ALSA client both use (the kernel's ioctls
  directly, no alsa-lib).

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
are gone after a restart; nothing is written to the iPod.

Sound (`doom/doom_sound.c`): the sound effects from the WAD are mixed
there (8-bit DMX sounds, Doom's volume and stereo position). The music is
played the way Doom played it on an AdLib or Sound Blaster card: Chocolate
Doom's OPL music player reads the WAD's MUS songs and its GENMIDI
instruments and drives the Nuked OPL3 chip emulator (both GPL-2.0, fetched
at build time; `doom/choc_compat.h` fits them to doomgeneric's headers).
If the music alone takes more than 60% of the time on the iPod, `doom`
turns the music off by itself and keeps the effects. `doom -nomusic`,
`-nosfx` and `-nosound` work as in Doom.

### Chat (Tiny LLM)

The models are the TinyStories models of karpathy/tinyllamas (MIT licence,
checked on the Hugging Face page), in the Tiny LLM app's file format, made
by the kit. They are never in this repository: `llm` reads them from
`Apps/Data/TinyLLM/` on the iPod (read-only), and the test copies them from
a folder given at test time.

Memory, measured in NanoEmu: Linux has 62 MB of the iPod's 64 MB (the top
2 MB hold the screen buffer and the flash map); the kernel reports
MemTotal 59,616 KB and about 48,900 KB MemAvailable at the shell, plus
about 2.8 to 4 MB of free pages on the kernel's per-CPU lists, which
MemAvailable does not count; `llm` counts them (they are handed out
first), and drops cached files before it measures. With the 6 MB spare,
about 43 to 44 MB is left for a model and its work memory (1 MB = 1024 KB here).

| Model | File | Work memory | Needs with spare | Fits |
|---|---|---|---|---|
| 15M (int8) | 15.1 MB | 2.2 MB | 23.2 MB | yes |
| 42M (int8) | 40.5 MB | 4.5 MB | 51.0 MB | no, 0.5 to 2 MB short |
| 42M (4-bit table) | 33.1 MB | 4.5 MB | 43.6 MB | yes |
| 110M (int8) | about 105 MB | | | no |

tinyllamas has nothing between 42M and 110M. The 42M model does not fit as
the kit makes it, so `tools/emb4.py` (MIT) rewrites one part of it: the
table of 32000 tokens (word pieces) x 512 numbers that the model uses both
to read each token and to score the next one (16 MB of the 40.5 MB). Each row of it is
stored in 4 bits per number (values -7..7) with one 8-bit scale per 32
numbers and one float scale per row, instead of 8 bits per number; the
eight layers stay int8 exactly as before. This is version 2 of the file
format ("4-bit table"); `initramfs/tllm-emb4.patch` adds it to Tiny LLM's
engine (fetched at build time, MIT) and leaves version 1 files working
bit for bit as before (checked: the same stories, the same checksums of
the scores). How much worse it is, as perplexity on the computer (lower is
better):

| Text | 42M int8 | 42M 4-bit table | 15M int8 |
|---|---|---|---|
| 12 stories written for the check (583 tokens) | 4.35 | 4.41 | 4.42 |
| 30 stories written by the 42M model | 2.84 | 2.88 | 3.53 |
| 30 stories written by the 15M model | 4.36 | 4.40 | 3.32 |

So the 4-bit table costs about 1%, and the 42M model with it stays ahead
of the 15M model on most text. To use it, on the computer:
`python3 tools/emb4.py tllm42M.bin tllm42M-4bit.bin`, then copy
`tllm42M-4bit.bin` into `Apps/Data/TinyLLM/` with the copy route.

`llm` locks the model in memory once loaded (`mlock`), so it is read from
flash once and not again for every word; leaving the Chat tile gives all
of it back (a second start has the same memory free).

Speed. The engine is built three times and `llm` picks, from what the
kernel says the CPU has (HWCAP), the fastest it can run: `neon` (NEON for
the integer dot products, VFPv4 for the float parts), `vfp` (VFPv4, with
ARMv6 SIMD for the dot products) or `plain` (soft float, ARMv6 SIMD);
`llm -e` picks one by hand. The iPod's CPU is a Cortex-A5 with VFPv4 and
no NEON (NanoApps' notes on the nano's `/proc/cpuinfo`), so on the iPod it
should be `vfp`; NanoEmu's CPU has NEON. All three give the same results
bit for bit: the dot products are integer sums in every engine and the
float code is built without fused multiply-add (`-ffp-contract=off`).
Checked with a fixed seed and a checksum of the model's state after every
token (`llm -s SEED -k`), against the engine before these changes too: the
260K, 15M, 42M and 42M (4-bit table) models, greedy and sampled, all the
same.

What changed: the matrix products sign-extend the activations once per
matrix into the pairs `SXTB16` makes, so 4 weights cost one load, two
`SXTB16` and two `SMLAD`; the 4-bit table is used in place (masking gives
16 times each value as a signed byte, and each group's sum is shifted back
exactly) instead of being unpacked row by row; with VFPv4 the float steps
(scales, softmax, norms) run on the FPU instead of in software; with NEON,
16 weights per step.

`make chat-speed` runs NanoEmu with one guest instruction counted per
nanosecond (`-icount shift=0`), so `llm`'s tokens/s give the instructions
each token takes (same seed and prompt for all engines; "before" is the
engine before these changes):

| Model | before | plain | vfp (the iPod's) | neon |
|---|---|---|---|---|
| 42M (4-bit table) | about 244 million | 145 million | 127 million | 38 million |
| 15M (int8) | about 62 million | 58 million | 48 million | 18 million |

In NanoEmu itself (wall clock) that is about 27 tokens/s for the 42M and
56 for the 15M with `neon`; NanoEmu's speed is not the iPod's.

Estimate for the iPod (not measured: no iPod run yet), with the `vfp`
engine and assuming the CPU does between 0.5 and 1 of these instructions
per clock (an assumption; the Cortex-A5 is a simple in-order CPU and
cache misses add to it):

| CPU clock | 42M (4-bit table) | 15M (int8) |
|---|---|---|
| 133 MHz (iOS's idle clock) | about 0.5 to 1 tokens/s | about 1.4 to 2.8 tokens/s |
| 342 MHz (stock) | about 1.3 to 2.7 tokens/s | about 3.6 to 7 tokens/s |
| 684 MHz (only if allowed, see `nano7-cpufreq.c`) | about 2.7 to 5.4 tokens/s | about 7 to 14 tokens/s |

Memory can be the real limit: each token reads the whole model once
(about 33 MB for the 42M, 15 MB for the 15M). The only memory figure
measured on a nano 7G is NanoApps' Probe app under iOS: memcpy at about
33 MB/s. If Linux's reads were that slow, the 42M would stay near 1 to 2
tokens/s and the 15M near 2 to 4 whatever the clock; Linux maps its
memory cached, so it may well be faster, but this is not known yet. The
real number is the tokens/s line `llm` prints on the iPod (it also names
the engine it uses).

The 110M model, streamed from flash. A bigger TinyStories model (110M,
tinyllamas, MIT) runs too, with every matrix in 4 bits (59 MB) and its
layers read from the iPod's flash again for every word; only the
embedding table, the key/value cache and as many layers as fit stay in
memory (3 of 12 with Bluetooth off, 1 with it on). Chat never picks it
by itself: it offers it, and you type `big model` (`small model` goes
back). It reads about 33 MB per word, so it is slow: about 2 to 6 s per
word on the iPod by estimate (not measured). Perplexity 1.85 against the
42M's 2.04. Details, measurements and how the estimate is worked out:
`llm110/README.md`.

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

`make sound-test` (NanoEmu, about 5 minutes; needs numpy and ffmpeg with
libmp3lame for its test MP3): NanoEmu's I2S model writes everything the
DMA sends into a WAV file, and the test checks that the codec is found,
the level starts at -36 dB with a -20 dB ceiling, a 2 s 1000 Hz test
tone, a 22050 Hz mono WAV and a 44.1 kHz MP3 with an ID3 tag (made by the
test, read from the emulated iPod) come out at the right length,
frequency and level with no gaps, `vol 0` ends at -20 dB in the codec's
registers, Vol+ during playback, the codec muted when idle, and a Doom
demo with music only and effects only (both heard, no underruns). The
flash file is unchanged. The capture and a spectrogram are kept in
`$(OUT)/sound-test/`.

`make launcher-test` (NanoEmu, about 2 minutes; needs numpy, Pillow and
ffmpeg with libmp3lame): the test makes its own music library: three
3-second tones as MP3, M4A (ffmpeg's own AAC encoder) and WAV in
`iPod_Control/Music/F00`, an `iTunesCDB` written by the test in the
documented layout (compressed, with a playlist section to skip, an
accented title and nine songs whose files are missing), and the same
library as a plain `iTunesDB`. No real music files are used or kept. It
checks: the home screen comes up; `music --list` reads both libraries in
the right order; the Shell, Paint, Story, Doom (no WAD) and Settings (USB
off) tiles open and come back; in Music the list scrolls, a tap plays MP3, M4A and WAV one
after the other (right tone, 3.0 s each to 10 ms, no jumps, in NanoEmu's
capture), the missing ones are skipped, Play pauses (codec muted) and
plays again, twelve Vol+ presses stop at -20 dB in the codec's registers,
Home goes back; the flash file is unchanged. Screenshots in
`$(OUT)/launcher-test/shots`.

`make cpufreq-test` (NanoEmu, about 30 s): the clock driver reports 342
MHz with changes off and 133/342 MHz offered; a change is refused while
off; after `enable`, 133 MHz and back, read from the register, and 684
MHz is capped at 342; `/proc/cpuinfo` lists `vfpv4`; the flash file is
unchanged. NanoEmu only records the clock (for its display and heat
model); it does not run faster or slower, so this checks the register
handling, not the effect.

`make usb-test` (about 3 minutes). NanoEmu has no USB controller (its
0x38400000 block reads 0xffffffff), so the real build is tested for what
must hold anyway (`tests/usb_emu.py`): off at start (nothing enabled, dwc2
not bound, nothing polled); binding dwc2 by hand while off is refused; the
Settings switch makes dwc2 start, find no USB core ("Bad value for
GSNPSID") and stop, the tile says so and USB is off again; `usbserial on`
from the shell fails the same way with exit status 1, and `off` after it is
safe; in configfs only `acm` can be made (mass_storage, ffs, tcm and the
others cannot); the flash file is unchanged. Then a test-only kernel, never
for the iPod, adds a software USB host and controller (`dummy_hcd`) and the
host's serial driver (`tests/usb_loopback.config`); in it the console is
used end to end (`tests/usb_loop_emu.py`): the host sees 1d6b:0104 with
only CDC ACM interfaces, `/dev/ttyACM0` shows the banner and the log from
"Booting Linux" and new messages, an echoing reader does not start a
shell, `shell` gives a working shell and `exit` goes back, `usbserial off`
removes the port; the flash file is unchanged. Last, the Mac helper runs
against a pseudo terminal under dash and bash in POSIX mode
(`tests/nano_usb_log_test.py`).

`make chat-speed` (NanoEmu with `-icount`, about 5 minutes, same
`TLLM_MODELS`): the 42M (4-bit table) and the 15M with each engine, same
seed; prints the instructions per token and fails unless the three state
checksums are the same.

`make chat-test` (NanoEmu, about 6 minutes; `TLLM_MODELS=DIR` with the
kit's `tllm42M.bin` and `tllm15M.bin`; makes `tllm42M-4bit.bin` with
`tools/emb4.py` and puts all three on the emulated iPod): `llm -l` says the
42M int8 does not fit and the other two do; `llm -m` with the 42M int8
says "not enough memory" and loads nothing; the Chat tile picks the 42M
(4-bit table), a beginning typed on the on-screen keyboard and Play give
an answer that streams, then its tokens per second; Home goes back; a
second start still fits the 42M; with 40 MB held in a RAM disk the Chat
tile shows the "Not enough memory" page (naming the 15M, the nearest to
fitting), Play chats with the built-in 260K model, Home goes back; the
flash file is unchanged. Screenshots in `$(OUT)/chat-test/shots`.

`make llm110-test` (NanoEmu, about 6 minutes; `TLLM_MODELS` also needs
`tllm110M.bin`, `mkmodel.py --seq 256` of tinyllamas `stories110M.bin`):
the 110M streamed from flash at both memory levels (Bluetooth off, and on
with NanoEmu's headphones playing), its read pattern, the same words
whole and streamed, Chat offering it and `big model` / `small model`, no
writes to the flash. `make llm110-speed` (with `-icount`) and `make
llm110-ppl` (perplexity on the computer) give the figures in
`llm110/README.md`.

## USB serial console (optional, untested on a real iPod)

For debugging on the device: kernel messages over the iPod's normal dock
cable, with no special serial cable. Off at every start. On the iPod: Linux
home screen, Settings, tap the switch (On). With the dock cable in a Mac,
the Mac gets a port `/dev/cu.usbmodem...`. On the Mac:

    sh nano-usb-log.sh            # waits for the port, shows the log and saves it

(`tools/nano-usb-log.sh`; saves to `~/nano7-tests/usb-logs/`, Ctrl-C stops;
it sends only a Return and the word `log`.) Or by hand:
`screen /dev/cu.usbmodem...` (type `log` or `shell` and Return; Ctrl-A then
K then y leaves), or `stty -f /dev/cu.usbmodem... raw -echo igncr; cat
/dev/cu.usbmodem...`. Only the kernel log is sent; what programs print on
the serial console (hvc0) is not.

Not tested on hardware: the PHY power-up and the controller under Linux,
the Mac seeing the device, and the 10 ms polling being fast enough. The
pieces above it (dwc2 settings, the gadget, the log and shell, the helper)
are tested in NanoEmu with a software USB controller only.

## Bluetooth headphones (optional, untested on a real iPod)

Settings has a Bluetooth card (off at every start): switch, Scan, tap a
device to pair and connect. While headphones are connected, programs play
to them (same volume, same ear-safety ceiling); Rockbox too, with
`iOS/rockbox-bluetooth.txt`. Pairings are in RAM only; the chip's patch
file is read read-only from an iOS image on the iPod. Details, the test
(`make bt-test`) and what is untested: `bt/README.md`.

## Quake (game data optional, untested on a real iPod)

The Quake tile runs `quake` (`quake/`, GPL-2.0: the quakegeneric engine,
id Software's 1996 software renderer, fetched at build time) at the
screen's own 432 x 240, sideways, with a touch stick, touch buttons and
the iPod's buttons. Game data stays on the iPod and is only read:
LibreQuake 0.09-beta (free: BSD-3 art and sounds, GPL-2.0 game code; `make
librequake`) in `Apps/Data/Quake/LibreQuake/`, or your own
`Apps/Data/Quake/id1/pak0.pak`, which is not in this repository or any
kit. Settings and saved games go to `/tmp/quake` (RAM). Needs 22 MB free
(fits with Bluetooth on or off); otherwise a "Not enough memory" page.
Details, the controls, the test (`make quake-test`) and the speed numbers:
`quake/README.md`.

## ScummVM (freeware games optional, untested on a real iPod)

The ScummVM tile runs `scummvm` (`scummvm/`): ScummVM 2026.4.0 (GPL-3.0,
downloaded and checked at build time) built with only four engines and
none of the optional libraries, with our own backend for the iPod's screen,
touch panel, buttons and sound. It plays the four freeware adventures that
scummvm.org distributes (Beneath a Steel Sky, Flight of the Amazon Queen,
Lure of the Temptress, Drascula; `make scummvm-games`), which stay on the
iPod in `Apps/Data/ScummVM/` and are only read; they are not in this
repository. Touch is the mouse (tap: walk or use; press and hold: right
click; slide: move the pointer); Power opens ScummVM's menu (save, load,
quit). Saved games and settings go to `/tmp/scummvm` (RAM). The program is
kept packed in the RAM disk (1.1 MB) and unpacked into RAM only while a
game runs, so Chat's 42M model still fits with Bluetooth off. Each game
needs 11 to 18 MB free (fits with Bluetooth on or off); otherwise a "Not
enough memory" page. Details, the test (`make scummvm-test`) and the speed
numbers: `scummvm/README.md`.

## Game Boy Advance (freely licensed games bundled, untested on a real iPod)

The GBA tile runs `gba` (`gba/`): gpSP (GPL-2.0, downloaded and checked at
build time) with its ARM recompiler and its open-source BIOS (no Nintendo
files), and our own front end for the iPod's screen (the picture at 1.5
times, 360 x 240), touch panel (left half: a D-pad you slide on; right
half: B and A; the side strips: L and R), buttons (Volume +/-: A/B; Play:
Start; Power: the menu with Select, save state, load state and Quit) and
sound. Two freely licensed games come in the kit's extra, not in this
repository: CASCADE7 (MIT, `make gba-games`) and our own check program
(`gba/check`). Your own `.gba` files can go in `Apps/Data/GBA/` too; they
are only read, and a game larger than the free memory is read from the
iPod as needed. Saves go to `/tmp/gba` (RAM). Needs 13 MB free (fits with
Bluetooth on or off). Details, the test (`make gba-test`) and the speed
estimate: `gba/README.md`.

## On a real iPod

The iOS app branch `cursor/linux-boot` (NanoApps) shows a "Linux" row when
`/iOS/linux.bin` is on the iPod and starts it through the same checked path
as nanort (never Auto-Boot). The storage map comes from the branch
`cursor/linux-nand-map`; without it Linux runs without the iPod's files.
See PR notes 19 and 20 for what has not been checked on hardware yet.

The Sunday kit puts all of it on the iPod in one copy step, with the iOS
app that has both (NanoApps branch `cursor/sunday-kit-app`), Doom's WAD
and the 4-bit 42M model: see `kit/README.md` (`make kit`, `make
kit-test`).
