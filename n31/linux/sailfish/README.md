# Sailfish OS's open parts on the nano's Linux (Nemo, NanoEmu results)

A read-only squashfs with lipstick (Sailfish OS's compositor library, in
Nemo Mobile's Qt 5.15 version), Sailfish OS's open libraries, Debian
trixie's armhf Qt 5.15 and a small home screen for the nano's 240x432
screen (`home/`). It starts from the Android tile's PID 1 and stage 1
(`android/tile/init`, `android/rootfs/init`): the Sailfish tile
(`tile/sailfish.c`) writes the image path to `/tmp/android.go`. Writes go
to RAM only. Every result below comes from NanoEmu
(`-cpu cortex-a7,neon=off,vfp-d32=off`, 64 MB). Times are NanoEmu wall
time on the build box, not iPod times. Nothing ran on an iPod.

## Why not Jolla's Sailfish OS

- Jolla's armv7hl packages are built with NEON: the dynamic loader of
  the official images dies with SIGILL on a CPU without NEON (the nano's
  Cortex-A5 and NanoEmu's `neon=off`).
- Silica (Sailfish's UI components), the Sailfish home screen
  (lipstick-jolla-home) and Jolla's apps are closed source.

So the image uses the open parts only, built for VFPv3-D16 without NEON,
on Debian's armhf packages (which use the same baseline).

## Results (NanoEmu, `make sailfish-test`, measured)

| | Bluetooth off (57.5 MB) | Bluetooth on (53.5 MB) |
|---|---|---|
| Launcher ready | 5 s | 5 s |
| Home screen after Start | 16 to 20 s (several runs) | 16 to 21 s |
| MemAvailable, home screen | 42.0 MB | 38.3 MB |
| MemAvailable, an app open | 38.1 MB | 30.4 to 34.3 MB |
| nano-home RSS | 13.8 MB | 13.9 MB |
| About, Calculator, Clocks, Same Game | open, touch, Power closes, PASS | PASS |
| Home key, back to an open app, Volume OSD | PASS | PASS |
| SIGILL, OOM, flash file changed | none | none |

Known: no sound (Volume shows "No sound in this version"); the clock
starts at 1 January 1970; Calculator (Qt's calqlatr demo, scaled 0.75)
is cut a little on the right; no network, no lock screen, no
notifications UI.

NEON check of the image (`readelf -A` and a disassembly scan of every
ELF file): 573 files are built for VFPv3-D16 without SIMD. 6 Debian
libraries carry NEON code paths that they pick at run time from the
CPU's hwcaps (glibc's string functions, libcrypto, libnettle, libjpeg
and OpenSSL's legacy module, plus ldconfig); with NEON off they did not
run it (no SIGILL in any run).

## Building

- `build-nemo.sh`: how `nemo-nano.tar.xz` (1 MB, the parts built from
  source) is made: a Debian trixie armhf chroot, the repositories and
  commits it lists, `patches/lipstick-1.0-nano.patch`, then
  `assemble-nemo.py`. Written from the steps run one by one on the build
  box; not run end to end in one go.
- `mksfos.py OUTDIR --dl DIR --nemo nemo-nano.tar.xz --lock debs.lock`:
  downloads the Debian packages in `debs.lock` (SHA-256 checked), adds
  the Nemo tar, and writes one sorted tar stream into
  `mksquashfs - sailfish.sqfs -tar -comp lz4` with fixed times and owners,
  so the same inputs give the same image.
- `make sailfish-tile`: linux.bin with the Android and Sailfish tiles.
- `make sfos-extra`: the kit (`kit/make-sfos-extra.sh`); the Mac makes
  the image with `mac/make-sailfish-image.sh`.
- `make sfos-copy-test`: `tests/sfos_copy_test.sh` on a stand-in iPod.

Licences: `licenses/` and `kit/sfos-SOURCES.txt`. No Jolla closed part
and no Debian package is in git: the packages are downloaded at build
time.
