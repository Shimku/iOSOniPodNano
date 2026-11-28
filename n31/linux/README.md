# Linux on the iPod nano 7G (test)

A mainline Linux kernel started by the same xboot handoff that starts iOS
and nanort. It runs from memory only: a busybox shell on the iPod's screen
and on the serial console, the touch screen and buttons as input devices.
There is no storage driver, so nothing is ever written to the iPod.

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

- `timer.c`: the 1 MHz counter as clock, timer channel B (VIC line 8) for
  timer interrupts. The two interrupt controllers are mainline `pl192-vic`.
- `console.c`: UART3 as `/dev/hvc0` (polled) and as earlycon; restart
  through the watchdog.
- `lcd.c`: sends the framebuffer to the DSI panel 20 times a second (the
  panel keeps its own copy and only updates on a "memory write"). The
  framebuffer itself is mainline `simple-framebuffer`, with the mainline
  text console on it.
- `buttons.c`: Home, Power, Play/Pause, Volume +/- as key events, polled
  (same reads as nanort). Holding Home for 2 seconds restarts the iPod.
- `touch.c`: the touch screen as a touch input device, polled every 10 ms.
  It uses `n31_touch_transport.c` from this repository (MIT), copied into
  the kernel tree at build time.

`kernel/0001-arm-add-mach-nano7.patch` adds the folder to the kernel's ARM
build. `kernel/nano7.config` is the kernel configuration (on top of
`allnoconfig`).

## The initramfs

`initramfs/init` mounts the usual file systems, prints a banner and starts a
shell on the serial console whose output is also shown on the screen.
`paint` (`initramfs/paint.c`) is a small test: draw with a finger, buttons
light up a mark, Play clears the screen.

## On a real iPod

The iOS app branch `cursor/linux-boot` (NanoApps) shows a "Linux" row when
`/iOS/linux.bin` is on the iPod and starts it through the same checked path
as nanort (never Auto-Boot). See PR notes 19 for what has not been checked
on hardware yet.
