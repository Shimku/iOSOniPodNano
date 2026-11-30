# Sailfish OS 1.1.6.27 (Jolla's own userland) on the iPod nano 7G

Phase 2 of the Sailfish tile: instead of the open Nemo stack (`../sailfish/`),
run Jolla's real Sailfish OS programs: lipstick with lipstick-jolla-home,
Silica, Jolla Settings. Tested in NanoEmu only (all numbers measured there).

## Why this release (measured)
The nano's CPU has VFPv3-D16 and no NEON. Scan of Jolla's armv7hl RPMs
(readelf build attributes, Tag_Advanced_SIMD_arch / Tag_FP_arch):

| Release | RPM optflags (meego-rpm-config) | glibc, Silica, lipstick | Result |
|---|---|---|---|
| 1.0.0.5 to 1.1.6.27 | -mfpu=vfpv3-d16 -mno-thumb | VFPv3-D16, no SIMD | usable |
| 1.1.7.28, 1.1.9.30 | -mfpu=neon | NEON | not usable |
| 2.0.0.10 to 4.x | -mfpu=neon -mthumb | NEON (closed parts too) | ld.so SIGILL (4.6, 5.0) |

In the 1.1.6.27 closure (347 packages + mce-tools), 104 of 1713 ARM ELF files
are NEON tagged: Qt5Gui (chooses NEON at run time from hwcaps), zlib
(zlib.spec adds -mfpu=neon: real SIGILL at libz+0x1db4 in jolla-settings),
libpng (--enable-arm-neon), libjpeg-turbo, pulseaudio, libav, theora.
zlib and libpng are rebuilt without NEON from Jolla's source RPMs
(BUILD-open-libs.txt); the rest are not used by the home screen or Settings.
Kernel NEON trap emulation was not needed for this route (not measured).

## What it takes to run (each found in NanoEmu)
- `rootfs/init`: system bus, Jolla's mce, session bus, mesa egl_gallium
  softpipe on fbdev with Qt eglfs, dconf keys, lipstick.
- D-Bus policy for root (`org.nemomobile.compositor`), else lipstick never draws.
- `/run/systemd/boot-status/init-done` before lipstick (Jolla home's spinner).
- udevd once (trigger, settle, exit): Qt 5.2 eglfs finds input via udev tags.
- `touchfix.c` (LD_PRELOAD): Jolla's Qt reads touch via mtdev, which needs
  multi-touch axes; the nano is single-touch. Also limits malloc to one arena.
- dconf `/desktop/jolla/components/screen_rotation_angle` 0: else Silica makes
  a 432x240 (landscape) home window.
- `QT_NO_JOURNALD_LOG=1`: Jolla's Qt logs to journald.
- Own wallpaper: the ambience packages are not in this release's repository.
- `rootfs/usr/bin/invoker` + an app starter FIFO in init: the real invoker
  needs applauncherd; apps started directly from lipstick ended at once.
- Clients use `EGL_SOFTWARE=1` (mesa's wayland shm path): the fbdev compositor
  has no EGL_WL_bind_wayland_display.
- 56 MB zram (lz4).

## Build
`mksfreal.py CACHE OUT.sqfs` downloads the packages in `rpms.lock` from
releases.jolla.com (SHA-256 checked), and adds `sfreal-nano.tar.xz`
(made by `../kit/make-sfos-real-extra.sh` from `rootfs/`, touchfix and the
rebuilt libraries). Jolla's packages are never committed or put in a kit.
Same inputs give the same image (SHA-256 measured twice).

## Results
See `../kit/sfos-real-README.txt` and SAILFISH_PROGRESS.md (runs k4, k5).
