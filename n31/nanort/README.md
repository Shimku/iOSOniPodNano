# nanort: full-memory mode for our own apps

nanort is a small bare-metal runtime for the iPod nano 7G. It is packed into
the same XBOT bundle format as `xnu_ios.bin` and started by the same xboot
stub, so it boots the way iOS does, but instead of a kernel the whole 64 MiB
of DRAM is left to one app (about 61 MiB of heap).

What it has:
- the display: two 240x432 32-bit frame buffers, presented with the LCD
  window + MIPI-DSI sequence the iOS kernel uses on real hardware
  (`xnu/pexpert/arm/pe_s5l8740_n31.c`)
- touch: the kernel's own SPI2 touch transport (`n31_touch_transport.c`),
  compiled unchanged
- a flat MMU map with caches and VFP on, a microsecond clock, UART logging,
  a heap, and read-only files packed into the bundle
- a test pattern app (`demo.c`): colour bars, gradients, a moving box, live
  heap and frame-rate numbers, and a trail where the screen is touched

## Build and run in NanoEmu

```
make -C n31/nanort          # build/nanort/nanort-demo.bin
make -C n31/nanort run      # boots it in NanoEmu (build NanoEmu first)
```

Files can be packed in with `pack.py IMAGE OUT --file /path=host_file`; apps
get them with `nr_file()`. They are not copied at boot: the file table points
into the loaded bundle.

## Running a nano7kit app: Tiny LLM

`hb/` is a small stand-in for the NanoApps SDK (raw surface, touch, files,
heap, font, time), enough for an unchanged nano7kit app to link against
nanort. Tiny LLM is the first one:

```
make -C n31/nanort tinyllm MODEL=15M       # or 42M, or 260K
make -C n31/nanort run-tinyllm MODEL=15M
```

The app's sources are downloaded at build time from github.com/Shimku/nano7kit
at a pinned commit (MIT). `tinyllm-model.sh` downloads the TinyStories
checkpoint (karpathy/tinyllamas) and converts it with nano7kit's
`mkmodel.py`; set `TLLM_CACHE` to a folder that already has the downloads to
skip them. No model files are kept in this repository.

The model stays where the bundle put it; only the working memory is
allocated. Measured in NanoEmu (emulator speed, not iPod speed):

| Model | File | Working memory | Heap left | Speed in NanoEmu |
|---|---|---|---|---|
| stories15M | 15.8 MB | 2.3 MB | 44 MB | 26.2 tokens/s |
| stories42M | 42.4 MB | 4.7 MB | 16 MB | 9.8 tokens/s |

For comparison, the 260K model is what fits inside a normal NanoApps app.

## Buttons and getting back to the iPod

| Button | In nanort |
|---|---|
| Volume + / - | passed to the app (Tiny LLM: move up / down) |
| Play/Pause | passed to the app (Tiny LLM: start) |
| Home | passed to the app; held for 2 seconds: back to the iPod |
| Power (sleep) | screen off; any button turns it back on |

Buttons are read from the PMU over I2C1 and from two GPIOs, the same way
the iOS kernel's `N31PMU.cpp` reads them. "Back to the iPod" shows a blue
"Restarting" screen and restarts through the watchdog, with the same write
the iOS kernel uses for a reboot, so the iPod starts nanoOS again. Holding
Home and Power together is the iPod's own restart and does not depend on
nanort.

## Error screens

nanort never shows garbage on purpose. Before the app starts it checks the
bundle (file table, the place it was loaded at, and a CRC-32 of everything
except the table) and the free memory. Problems get a red screen in plain
words ("nanort.bin is damaged", "Out of memory", "App stopped" with the
crash address) that says to hold Home to go back, and the iPod restarts by
itself after 60 seconds. If the check fails no files are handed to the app
and the heap is kept to 1 MiB right after the image.

## Starting it on an iPod

The iOS NanoApp (NanoApps `apps/ios`, branch `cursor/nanort-boot`; the
two-piece load below is on `cursor/nanort-boot-split`) shows a "nanort" row
when `/iOS/nanort.bin` exists. It is only started from that row, never by
Auto-Boot. It uses the same handoff as iOS, but:
- nothing is written to the iPod's storage: no rootfs manifest and no write
  pool are made, and nanort has no NAND or USB driver;
- the header (regions word-aligned and inside DRAM) and the CRC-32 are
  checked before the bundle runs; any problem shows a colour and the iPod
  restarts, as for iOS;
- the bundle is put at the 1 MiB step that leaves the most free memory, away
  from the NanoApp itself (2 MiB margins) and from everything the stub
  writes, and the place is written into the file table;
- when no single free block is big enough (a 42 MB bundle with the NanoApp
  near the middle of memory), it is loaded in two pieces: the start of the
  bundle (at least everything the stub copies) goes where the whole bundle
  will end up, below the NanoApp, and the rest goes to a free 1 MiB step
  above it. The last file-table entry, `.nanort-split`, says how long the
  first piece is and where the rest is. nanort moves the rest into place
  before its checks (`nr_bundle_gather` in `mem.c`), so the CRC-32 covers
  the joined bundle. For one-piece loads the entry stays zero.

With the two-piece load the 42M Tiny LLM fits wherever the NanoApp is in
memory: in the host tests a 1.2 MB and a 3 MB NanoApp were placed at every
256 KB step and the bundle loaded at all 240 and 233 places (with the
one-block rule: 134 and 120).

## Host tests

`tests/run.sh BUNDLE ELF` maps 0x08000000-0x0bffffff on the computer it runs
on, loads the bundle with a copy of the NanoApp's rules and the stub's
steps, then runs nanort's own `mem.c`: file checks, the whole heap (no block
may touch the image, the bundle or the reserved area) and random damage to
the file and to memory after loading. `tests/relocate.py` makes a copy of a
bundle for another load address, to boot it in NanoEmu the way the NanoApp
would place it; `tests/split.py` cuts one into the two pieces of a two-piece
load. `tests/conditions.sh` makes the 42M bundles for the error cases (no
model, a model cut short, a model of random bytes, a damaged bundle, a
damaged second piece, too little memory) and prints the NanoEmu command for
each. Each one shows its error screen in NanoEmu, and the two-piece load
tells stories.

Status: tested in NanoEmu and in the host tests only. It has not been run on
an iPod. Not checked without hardware: the NanoApp handoff itself (NanoEmu
cannot run RetailOS), that the display, touch and PMU I2C work after the
handoff (the same code iOS uses), the watchdog restart, and the real
loading speed.

The 8x8 font is Daniel Hepper's public-domain `font8x8_basic.h`
(github.com/dhepper/font8x8).
