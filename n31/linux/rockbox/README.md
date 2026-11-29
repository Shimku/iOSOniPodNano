# Rockbox on the iPod nano 7G (optional extra)

Rockbox (GPL-2.0-or-later, https://www.rockbox.org) as a Linux program on
the small Linux of `n31/linux`, started through the same handoff as
`linux.bin`. `make rockbox` builds `rockbox-nano7.bin`: the same shim,
kernel and device tree as `linux-nano7.bin`, with a different built-in file
system (Rockbox, its codecs, musl's shared C library, busybox and
`rockbox/init`). Rockbox itself is fetched at build time at a fixed commit
and checked against its SHA-256; nothing of it is kept in this repository.

## Upstream state (checked 2026-11-29)

- Rockbox master (`e9d0a21`, the commit used here) has no nano 7G target.
  The nano 7G's SoC, the S5L8740, appears only as a CPU constant
  (`CPU_S5L87XX` group in `firmware/export/config.h`), added by commit
  `f040c4c` ("Rename CPU_S5L870X to CPU_S5L87XX", 2024-11-20), which
  prepares the S5L8720/8730/8723/8740.
- The closest native port is the iPod nano 4G (S5L8720), commit `545506c`
  ("New port: iPod Nano 4G", 2024-12-18), with NAND/FTL work in 2026.
- The rockbox.org IpodPort wiki page does not list the nano 7G; the
  freemyipod wInd3x README says no Rockbox port is available for it yet.
- The S5L8740 (Cortex-A5) is the same SoC this repository's Linux runs on
  (see also Vencislav Atanasov's U-Boot S5L8740/N31 patches, 2026-10-26).

## Why a Linux program and not a native port

A native port needs new ARMv7-A cache/MMU start-up, interrupt and timer
drivers, a PCM DMA driver and a flash translation layer in Rockbox's own
kernel. This repository already has all of those as tested Linux drivers,
so this target ("ipodnano7glinux", a hosted target like the Linux-based
Sony, HiBy and Surfans players) uses them through Linux:

| Rockbox needs        | Linux driver used (`kernel/arch/arm/mach-nano7`) |
|----------------------|---------------------------------------------------|
| screen               | `lcd.c` + simplefb, 240x432; Rockbox draws 432x240 (Home on the right) and `lcd-nano7.c` turns it |
| touch, buttons       | `touch.c`, `buttons.c` (evdev); `button-nano7.c` |
| sound                | `audio.c` (I2S + DMA, codec), through `sound/nanosnd.h`; the volume stops at -20 dB, the driver's ear-safety ceiling, which the driver also enforces |
| the iPod's files     | `nand.c` (read-only flash driver and map), FAT mounted read-only |

## Read-only

Nothing may be written to the iPod in this phase:

1. The flash driver has no write path (checked at build time by
   `tools/check_nand_ro.py`), and the iPod's FAT volume is mounted
   read-only.
2. Rockbox's root folder is `/tmp/rbroot` in RAM: `.rockbox` (settings,
   database, resume data; lost at power-off) and `iPod` (a read-only bind
   of the iPod's files).
3. Rockbox is linked with `-Wl,--wrap` for every C library function that
   can create, change or remove a file (`overlay/.../nano7/ro-wrap.list`);
   `ro-guard.c` refuses (EROFS) any change outside `/tmp/rbroot/.rockbox`
   and logs `ro-guard: refused ...` on the serial console. It resolves
   folders through `/proc/self/fd` into static buffers, not with
   `realpath()`: Rockbox's audio thread has a 4 KB stack, and
   `realpath()` needs 8 KB (the emulator test found this as a "Stkov
   audio" crash at power-off).
4. `check_rockbox_ro.py` runs after every build and fails it when Rockbox
   uses a C library function that is neither wrapped nor on its list of
   functions that cannot change files by name or start programs, or when
   a codec uses any function outside that list.

## Files

- `rockbox.mk`: fetch, patch, build (included from `../Makefile`)
- `nano7-target.patch`: the small changes to Rockbox's own files
  (configure entry, config.h, SOURCES, rbpaths.h, audiohw.h, root.make)
- `overlay/`: the new target files, copied over the Rockbox tree
- `rb-gcc`: arm-none-eabi GCC with musl as a shared library (Rockbox
  loads its codecs with `dlopen`); `zip.py`: a stand-in for `zip`
- `init`, `files.list`, `mklist.sh`: the bundle's file system
- `check_rockbox_ro.py`: the build-time read-only check

## Build and test

    make rockbox        # $(OUT)/rockbox-nano7.bin
    make rockbox-test   # NanoEmu: menu, files, MP3/AAC, touch, buttons,
                        # volume ceiling, refused delete, power-off, flash unchanged

Not tested on a real iPod yet; see the runbook's optional extra section.
