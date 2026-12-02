# Sailfish OS on the nano (Linux 6.18 base): progress
Scratch: /workspace/sfos-work (repo/ = Sailfish OS repo metadata and sample RPMs for measuring, never committed; bchroot/ = Debian trixie armhf build chroot; src/ = git clones).
Rule: qemu-system-arm only when no other one runs (pgrep), one test at a time. Times below are Europe/London.

## 14:20-14:55 Step 1: can the official Sailfish OS armv7hl user space run on the nano's CPU? (measured)
- Repos: releases.jolla.com/releases/<ver>/jolla/armv7hl/ (directory listing 403, repodata readable). 4.6.0.15 primary.xml: 4256 packages. Licence field, examples: lipstick-qt5 LGPLv2 (oss/), mce LGPLv2, qt5-* LGPL, mesa-llvmpipe MIT; lipstick-jolla-home-qt5, sailfishsilica-qt5, jolla-settings, jolla-clock, sailfish-version: "Proprietary". So the Sailfish home screen and the Silica UI toolkit are closed; the compositor library (lipstick), Qt, mce and the Nemo plugins are open.
- Build attributes (readelf -A) of 380 ARM ELF files from 16 oss packages of 4.6.0.15 (glibc, Qt5 Core/Gui/Qml/Quick, lipstick-qt5, libstdc++, pixman, zlib, mesa swrast, openssl, glib2, systemd, ...): every one is Tag_FP_arch VFPv3 + Tag_Advanced_SIMD_arch NEONv1 (built with -mfpu=neon). Disassembly: libQt5Gui ~20k instructions on d16-d31/q registers, libQt5Core ~5k, libc ~2.7k, ld.so ~100.
- Run test (qemu-arm 10.0.13 user mode, -cpu cortex-a7,neon=off,vfp-d32=off = the nano's Cortex-A5 VFPv4-D16 without NEON):
  - 4.6.0.15 ld-2.30.so: SIGILL at once, in the dynamic loader itself (vldr d16, ld.so offset 0x1704). Same on 5.0.0.67.
  - 3.4.0.24, 2.2.1.18, 1.1.9.30 ld.so start, but every library is still built NEONv1.
  - Same CPU with NEON on: the loader runs (stops only on a missing library).
- Result (measured): the official Sailfish OS armv7hl binaries (any version) cannot run on the nano's CPU. Sailfish OS 4.x/5.x stop in the dynamic loader before main(). Rebuilding the whole OS from Jolla's source RPMs with -mfpu=vfpv3-d16 is thousands of packages; the closed parts (Silica, Sailfish home) cannot be rebuilt at all.
- Debian armhf (trixie) is built for ARMv7 + VFPv3-D16 without NEON (ld.so, libstdc++: Tag_FP_arch VFPv3-D16, no SIMD tag; glibc picks NEON string functions only when the CPU says it has NEON). /usr/bin/ls runs under qemu-arm with neon=off,vfp-d32=off.

## 14:35-14:58 Step 2: route, and the first Wayland compositor on the nano (measured, NanoEmu, Bluetooth-off level)
- Route chosen: the open Sailfish/Nemo stack rebuilt for ARMv7 VFPv3-D16 without NEON, on Debian trixie armhf (Qt 5.15.15) instead of Jolla's binaries:
  - lipstick: Nemo Mobile's lipstick 1.0 (github.com/nemomobile-ux/lipstick tag 1.0, 2023-07, LGPL-2.1): Sailfish's lipstick ported to upstream Qt 5.15 QtWaylandCompositor. Sailfish's own lipstick (github.com/sailfishos/lipstick) needs Jolla's QtCompositor fork of qtwayland 5.4 and Qt 5.6 (include <QtCompositor/...>), which only exist as Sailfish OS packages built with NEON.
  - Its Sailfish middleware from github.com/sailfishos: mlite, mce-dev, libmce-qt, libdsme, libiphb, nemo-keepalive, libresource, libresourceqt, libngf-qt, nemo-qml-plugin-dbus, nemo-qml-plugin-devicelock, usb-moded (headers), libusb-moded-qt.
  - Not available as Qt 5 + open source for this: Silica and Sailfish home (closed), timed and nemo-qml-plugin-systemsettings (need ssu, connman-qt, packagekit, ofono, sailfish-keyprovider, user-managerd: left out of lipstick by a patch).
  - Glacier (Nemo Mobile's home screen) needs Qt 6 since 1.0; its last Qt 5 version (0.40.5) needs Connman, oFono, QtGraphicalEffects (OpenGL only) and ~25 QML modules. Not used.
- Build: debootstrap trixie armhf chroot under qemu-arm (binfmt), native builds of the Sailfish libraries. Runtime image from a second minbase chroot.
- Test image 1 (Debian Qt 5.15 runtime, 87 MB squashfs lz4): a QML Wayland compositor (QtWayland.Compositor 1.15, software Qt Quick on linuxfb) and one Wayland client (qmlscene, software, shm buffers). Booted by the Android tile's PID 1 and stage 1 (read-only image, RAM overlay, 24 MB zram) from Sailfish/sailfish.sqfs.
  - Compositor up 18 s after Start, client window 2 s later. Touch reaches the client: 3 taps counted.
  - Memory with both running: MemAvailable 40.1 MB of 57.5 MB, swap used 1.4 MB. RSS 29.2 MB (compositor) and 28.2 MB (client), mostly shared library pages.
  - Fixes: QtWayland.Compositor in Qt 5.15 is version 1.15 (not 2.x). Debian's Qt uses mtdev for evdevtouch, which needs multi-touch axes; the nano's driver is single-touch (ABS_X/ABS_Y/BTN_TOUCH), so Qt saw a 0..0 range. libinput handles single-touch: without udevd, stage 2 writes the udev data libinput reads (/run/udev/data/c13:6x, ID_INPUT_TOUCHSCREEN / ID_INPUT_KEYBOARD).
  - Flash file unchanged.

## 15:07-15:27 Step 3: lipstick built, the tile, the image, first home screen (measured, NanoEmu, BT-off level)
- Resumed after the interruption. lipstick 1.0 needed three more cuts of nemo-qml-plugin-systemsettings use (VPN agent, ProfileControl tones, the QML plugin's pkg-config line) and -Wno-error=deprecated-declarations (mlite's MGConfItem). Built with nano-home and nano-qmlrun in the trixie armhf chroot.
- Branch cursor/linux-sailfish (worktree /workspace/ios-nano-sailfish, from cursor/linux-android ad60afc): launcher tile 12 "Sailfish" (-DSAILFISH_TILE), sailfish/tile/sailfish.c (Start writes Sailfish/sailfish.sqfs to /tmp/android.go: Android's PID 1 and stage 1 unchanged), sailfish/sailfish.mk. linux-sailfish.bin 6.2 MB.
- Image: sailfish/mksfos.py = 184 Debian trixie armhf packages pinned by SHA-256 in debs.lock (downloaded, never in git) + nemo-nano.tar.xz (1.0 MB: lipstick, Sailfish's open libraries, nano-home, apps, /init; sailfish/assemble-nemo.py). One sorted tar stream into mksquashfs -tar, fixed times: same SHA-256 on every run. 73.5 MB lz4. No package scripts run, so: passwd/group, a D-Bus policy for root, LD_LIBRARY_PATH (no ld.so.cache) come from the nemo part. Left out: apt/dpkg/perl, mesa's gallium + LLVM (Qt Quick draws in software).
- First run: libcom_err missing (dropped by mistake; library closure now checked against the image itself). Second: black screen. lipstick hides its window until mce says the display is on; there is no mce here, so the compositor scene turns drawing on itself (setUpdatesEnabled(true), what mce does on Sailfish). Third: home screen 16 s after Start, launcher model 4 apps. Clock shows 1 January 1970: the nano has no clock set under Linux.

## 15:28-15:50 Step 4: apps, keys, both levels, the kit (measured, NanoEmu)
- Fixes found by the test: QML `count` clash (itemCount); the session bus never started (empty dbus-launch output), now dbus-daemon --session directly; lipstick's org.nemomobile.compositor name needed a D-Bus policy (dbus-nano.conf); the Home key now returns to page 0 and the app grid only flicks when it overflows (it ate the swipe); Calculator scaled 0.75 by nano-qmlrun (still cut a little on the right); the Volume OSD shows 3 s.
- Final image 73.9 MB, SHA-256 2461e6a3... (keeps every package's copyright file, 181). tests/sfos_home_test.py at both levels, all PASS: home, 4 apps in the launcher model, swipe to apps, About/Calculator/Clocks/Same Game open, touch in About, Home key, back to an open app, Volume OSD, Power closes each. No SIGILL, no OOM, flash file unchanged.
  - BT off: launcher 5 s, home 17 s after Start, MemAvailable 42.0 MB at home, 38.1 MB with an app, 37.4 MB at the end; nano-home RSS 13.8 MB.
  - BT on: home 16 s after Start, MemAvailable 38.3 MB at home, 30.4 to 34.3 MB with an app, 38.2 MB at the end.
- NEON scan of the image: 573 ELF files VFPv3-D16 without SIMD; 6 Debian libraries (glibc, libcrypto, OpenSSL legacy module, libnettle, libjpeg, ldconfig) have NEON paths chosen at run time from hwcaps; never executed (no SIGILL).
- Tile text now says "about 20 s (emulator)"; linux-sailfish.bin rebuilt (a55f2734...), tests rerun on it.
- Kit docs: kit/sfos-README.txt, kit/sfos-SOURCES.txt, sailfish/README.md; SUNDAY_RUNBOOK.md Part 8 (S1 to S5) and "Putting everything back" (Sailfish off before Android).
- 15:52 Rerun on the final linux-sailfish.bin (a55f2734..., BT level 49b00849...), image 2461e6a3...: all PASS at both levels. BT off: home 18 s after Start, MemAvailable 42.0 MB at home, 37.6 MB at the end. BT on: home 21 s (the copy-script test ran on the box at the same time), 38.3 MB at home, 30.3 to 34.3 MB with an app. No SIGILL, no OOM, flash unchanged. tests/sfos_copy_test.sh PASS (sh, bash).
- Kit: /workspace/ios-nano-work/sfos-extra (8.1 MB, 88 files, SHA256SUMS.txt OK). Screenshots: pr-shots/36-sailfish/.

# Phase 2: real Jolla Sailfish OS (older release OK), Nikita's ask "can we adjust as much as possible to have a version of SFOS on iPod?"
Rule: Jolla's closed binaries are never committed or put in a kit. The kit downloads them from Jolla's public repo (releases.jolla.com) on the Mac at build time, like the Debian packages. sfos-extra (already on Nikita's Mac) stays unchanged; new work goes into a separate kit, sfos-real-extra.
Scratch: /workspace/sfreal (tools/pk.py, fetch.sh, resolve.py, rpmx.py, fpscan.py, jcc, stage.sh, overlay/, rebuilt/, runs/).

## NEON scan per release (measured, readelf build attributes of Jolla's armv7hl RPMs)
- RPM optflags (meego-rpm-config): 1.0.0.5 armv7hl = -mfpu=vfpv3-d16 -mno-thumb; 2.0.0.10 and later = -mfpu=neon -mthumb.
- 1.0.0.5 to 1.1.6.27: glibc, libsailfishsilica, the Silica QML plugin, lipstick are VFPv3-D16 without SIMD. Only Qt5Gui is tagged NEON (it picks NEON at run time from hwcaps).
- 1.1.7.28 and 1.1.9.30: all NEON. 2.x to 4.x closed binaries: NEON. ld.so itself hit SIGILL on 4.6/5.0 (step 1 earlier).
- Chosen: Sailfish OS 1.1.6.27 (Qt 5.2.1), the last release built without NEON.
- 1.1.6.27 closure for Jolla home + Silica + Jolla apps + mesa llvmpipe EGL: 347 packages, about 126 MB RPMs. 104 of 1713 ARM ELF files are NEON tagged: Qt5Gui (run-time choice), zlib (spec adds -mfpu=neon; real SIGILL in libz at 0x1db4 in jolla-settings, measured), libpng (--enable-arm-neon), libjpeg-turbo, pulseaudio, libav, theora.
- Rebuilt from Jolla's own source RPMs with VFPv3-D16: zlib 1.2.8+git2, libpng 1.5.21 (same exports, only GLIBC_2.4). Open source (zlib, libpng licences).

## 16:00-17:08 First boots of real Jolla home (measured, NanoEmu, BT-off level)
- Stage 2 init (overlay/init): system bus, Jolla's real mce 1.46.1, session bus, mesa egl_gallium softpipe on fbdev, Qt eglfs, dconf theme_pixel_ratio 0.45, lipstick-jolla-home.
- Fixes: root needs a D-Bus policy to own org.nemomobile.compositor (else lipstick never draws); dbus users/groups; /run/systemd/boot-status/init-done must exist before lipstick starts (Jolla home shows its busy spinner until then).
- Result: Jolla's Silica BusyIndicator drawn by real lipstick-jolla-home, centred (runs/p3 t030). Then a black screen: no wallpaper (the ambience packages are not in the 1.1.6.27 repo) and no input: lipstick opened no /dev/input device, because Qt 5.2 eglfs finds input via udev tags and udevd was not running. Starting udevd + trigger live tagged the touch screen (ID_INPUT_TOUCHSCREEN=1).
- Memory at the spinner/black home: lipstick RSS 21.3 MB + swap 22.3 MB; anonymous 31 MB of it (one 34 MB mapping, 8 MB used; ten 1 MB malloc arenas, one per thread; heap 6.3 MB). MemAvailable 24-28 MB, swap free under 2 MB of 24 MB. Too tight: trying MALLOC_ARENA_MAX=1, never-blank in mce (mce has no backlight to drive).
- Next: udev in init, own 240x432 wallpaper via dconf, then input tests and Jolla apps as Wayland clients.

## 17:08-17:50 Touch, logging, orientation: Jolla launcher visible (measured, NanoEmu, BT-off)
- udevd once at boot (trigger, settle, exit) tags the touch screen; Jolla's Qt 5.2 eglfs then opens it.
- Jolla's Qt 5.2 reads touch through mtdev, which needs multi-touch axes; the nano driver is single-touch (same problem as phase 1). Fix: nano-touchfix.so (own code, MIT, 5.5 KB, VFPv3-D16), LD_PRELOAD for lipstick only: makes the touch device look like a type A multi-touch device (ABS_MT_POSITION_X/Y + SYN_MT_REPORT per frame, ranges from ABS_X/Y). Measured: taps reach compositor.qml at the right coordinates (60,100).
- Jolla's Qt logs to journald; QT_NO_JOURNALD_LOG=1 sends QML warnings to stderr (that is how the rest was found).
- Silica sized the home window 432x240 (landscape) because dconf /desktop/jolla/components/screen_rotation_angle is unset here (Jolla's vendor dconf db is not compiled). Setting it to 0 (and default_allowed_orientations=1) gives a 240x432 window.
- Result: swiping up on real lipstick-jolla-home shows Jolla's launcher with the Contacts, Gallery and Settings icons (keep/p6-launcher.png). Icons are at the z1.0 size (the theme has no smaller set).
- Seen in the log: QtCompositor "no EGL_WL_bind_wayland_display" with mesa egl_gallium on fbdev: separate Jolla app processes cannot use wayland-egl. To check next.

## 17:41-17:58 Jolla switcher, status area and Settings app (measured, NanoEmu, BT-off, zram 40 MB)
- New in the image: own /usr/bin/invoker (starts apps directly as Wayland clients; the real one needs the applauncherd boosters), EGL_SOFTWARE=1 for clients (mesa's wayland_shm path: the fbdev compositor has no EGL_WL_bind_wayland_display, shm buffers work), QV4_FORCE_INTERPRETER=1, QT_NO_JOURNALD_LOG=1, android.zram=40.
- Measured: the JIT was not the big anonymous region (lipstick anon still about 31.8 MB, heap 12.6 MB virtual); interpreter kept as it costs nothing visible.
- Tapping Settings in Jolla's launcher: the real Jolla switcher with the status area (clock 12:04 AM, battery 0 %, cellular indicator) and a Settings launch cover with progress circle (keep/p7-switcher-launching.png). Jolla Settings (jolla-settings, closed) then starts as a separate Wayland client and puts up a window (keep/p7-settings.png), but with lipstick + Settings MemAvailable is 14 MB and the 40 MB zram swap is full: very slow.
- Launch via D-Bus activation passes -prestart (wait hidden); the invoker now drops it.

## 17:58-18:15 zram 56 MB run, Mac builder started
- p8 (zram 56 MB, one malloc arena via nano-touchfix's mallopt): home up, measured at 58 s: lipstick VmRSS 21.9 MB + VmSwap 22.7 MB, mce 1.6 MB, MemAvailable 28.1 MB, swap used 24.4 of 56 MB. The app test thread deadlocked the harness's QMP socket (two threads); app tests now run in the harness main loop.
- kitsrc/rpms.lock: the 348 Jolla 1.1.6.27 packages (347 closure + mce-tools), URL + SHA-256 from Jolla's repodata, 113.4 MB.
- kitsrc/mksfreal.py: downloads them on the Mac (curl), checks SHA-256, reads the RPM/cpio payload in Python, same prune rules as the test image, adds sfreal-nano.tar.xz (ours) and users/groups, sorted tar into mksquashfs -tar with fixed times.
- about 18:00 mksfreal.py on the box from the cached RPMs (same files as Jolla's repo, checked by SHA-256): 9350 files, tar 309.6 MB, image 170.9 MB, SHA-256 7ab7bf70... (fix: files under a directory another package made a symlink, etc/ssl/certs, follow the link). Booting it in NanoEmu (run k1).
- about 18:05-18:15 k1 (kit-built image, BT-off): home up, lipstick VmRSS 22.2 MB + VmSwap 23.0 MB, MemAvailable 28.2 MB at home (measured). Settings tapped in Jolla's launcher: jolla-settings starts but ends silently when started by lipstick; the same invoker run from the serial shell keeps it running (window up, MemAvailable 18.6-19.5 MB, swap free 7-9 MB of 56 MB). Cause looks like lipstick not expecting the invoker to stay: invoker now returns at once and runs the app with setsid (as the real invoker does).
- about 18:18-18:28 k2: the setsid invoker did not help: started from lipstick, jolla-settings and its wrapper shell both vanish (no exit message, no OOM in dmesg) before the window is made; started from the serial shell it reaches the window (measured twice). New: init runs a small app starter reading /run/nano-apps (a FIFO); /usr/bin/invoker writes the app's command line there, so apps are children of init, not of lipstick. Building k3 with it.
- about 18:33 Correction: runs k2 and k3 booted the older sfreal-proto.sqfs by mistake (run.sh default), so the setsid and FIFO invokers were not tested there. Rerunning on sfreal-kit.sqfs (SHA-256 8bf52e5d...) as k4.
- about 18:38 k4 (kit image 8bf52e5d..., BT-off, zram 56): FIFO app starter works. Settings tapped in Jolla's launcher: jolla-settings keeps running and shows Jolla Settings' main page (Accounts, applications, system settings; untranslated "!!" labels) about 40-60 s after the tap (keep/k4-jolla-settings.png). Then it shows its cover (Settings icon on white) and stays there; taps do not bring the page back. Measured with Settings open: lipstick RSS 15.5-17.7 MB + swap 28.2-28.4 MB, jolla-settings RSS 7.8 MB + swap 19.2 MB, MemAvailable 20.3-21.3 MB, swap free 6.4-6.8 of 56 MB. No SIGILL, no OOM.
- about 18:42 Kit folder /workspace/ios-nano-work/sfos-real-extra assembled (README, copy-sfos-real.sh, mac/ builder + rpms.lock + sfreal-nano.tar.xz, src/, LICENSES, SOURCES). No Jolla files in it. Second build from the same inputs: same SHA-256 8bf52e5d... (reproducible, measured). tests/sfos_real_copy_test.sh: 14/14 PASS (no backup, no sfos-extra, wrong linux.bin, no image, changed image, no room: all refused with the iPod folder untouched; copy + read-back, Nemo image kept, --check, second copy, --undo, second --undo, foreign file left).

Note (18:50): the times on the entries from "mksfreal.py on the box" to "Kit folder" were first written ahead of the box clock (18:20 to 19:35); they are now corrected from the files' times (box clock, Europe/London) and marked "about".

## 18:43-18:50 Bluetooth-on level, k5 (kit image 8bf52e5d..., linux-sailfish-bt.bin 49b00849..., zram 56 MB; measured)
- Home: MemAvailable 27.4 MB at 45 s (lipstick still loading: RSS 20.0 MB + swap 16.5 MB), 20.3 MB at 322 s (lipstick RSS 17.5 MB + swap 24.9 MB, swap free 30.4 MB).
- Settings tapped at 330 s: Jolla switcher with the Settings launch cover (keep/k5-bt-switcher-launching.png); jolla-settings running at 392 s (RSS 7.5 MB + swap 18.1 MB), MemAvailable 17.0 MB, swap free 5.4 of 56 MB. Then the white Settings cover (keep/k5-bt-settings-cover.png); the main page was not caught on a screenshot at this level.
- Keys (first pass, home screen only, BT-on): Home, Volume up and Power gave no visible change on the home screen (never-blank is set, so Power does not blank).
- Mac image script tested on the box (shasum shim, packages pre-downloaded): SFOS_REAL_IMAGE_OK, "the same file as the tested build" (8bf52e5d...).

# Phase 3 (2 Dec 2026, work Mac): the Sailfish Home tile, rebuilt here, Settings fixed
All in NanoEmu on this Mac (measured there, not on an iPod).

## The os-tiles linux.bin starts it
- The Sailfish tile (NanoApps claude/os-tiles) puts "sailfish" in the boot slot; the os-tiles linux.bin's PID 1 goes straight to Sailfish/sailfish.sqfs with Android's stage 1. Stage 1 now tells images apart: Android images have /init.rc. Any other image gets the shared start (image, RAM overlay, zram from android.zram, the clock, status lines) and none of Android's own steps (key layouts, zygote wait, sound bridge, init.rc lines, nano-boot service). nano-os.name in the image names it on the status lines ("Sailfish OS 1.1.6").
- Before this, the Android status lines would have stayed on the panel for 20 minutes (they end on /dev/.nano7-booted, which only Android wrote). Sailfish's init now writes it when lipstick's Wayland socket is up; the lines go 60 s later (checked by the test).

## zlib, libpng, touchfix rebuilt on the Mac
- build-open-libs.sh + openlibs.py + jcc: clang/lld (Homebrew LLVM 23) against Jolla's own glibc 2.15 sysroot (glibc, glibc-devel, glibc-headers, kernel-headers, libgcc RPMs from the same release, SHA-256 pinned), division helpers from ARM GNU 14.2's thumb/v7-a+fp/hard libgcc.a.
- Same exports and symbol versions as Jolla's builds, no NEON (fpscan: 0 NEON, 0 d16-d31; Jolla's libz 141/192). Two builds from empty folders: byte-identical. Details: BUILD-open-libs.txt.
- Kit tools made Mac-safe: detar.py (sorted, fixed-owner tar without GNU tar), shasum fallback, mksquashfs 4.7's compressor list (it moved from -help to -help-section compression, so the old check said "no lz4").

## Settings showed its cover instead of its page: cause and fix
- Debug image (local only, never shared): Jolla home's onWindowAdded logged each window. Settings' cover window came as title "_CoverWindow", category "" (should be "cover"), so Jolla home treated it as an app window and put it over Settings (the white screen with the big icon, k4/k5's "stuck on cover").
- WAYLAND_DEBUG=1 trace of jolla-settings: qt_surface_extension is bound and extended surfaces are made, but update_generic_property is never sent: no CATEGORY, no SAILFISH_COVER_WINDOW.
- Silica's plugin compares QGuiApplication::platformName() with "wayland" (Config.wayland); our invoker started apps with QT_QPA_PLATFORM=wayland-egl, so Silica took its non-Wayland path. The image has the generic "wayland" plugin (libqwayland-generic.so, same Qt client). The invoker (ours) now uses QT_QPA_PLATFORM=wayland.
- Result: Settings' main page (Accounts, !!system_settings, !!applications) comes up and stays for the whole run, through Home, Volume and Power. ("Invalid allowedOrientations value: 0" is still printed once when Settings starts; no effect seen.)

## Runs (tests/sfreal_tile_emu.py, os-tiles linux.bin, 62 MB level, zram 56 MB)
- Compositor up 5 to 35 s after Start in six runs (the emulator varies a lot); Jolla home drawn by about 60 s after the compositor.
- Swipe in from the right edge with Settings open: Settings goes to Jolla's switcher as its live cover card (black card background: Silica warns the cover window has no alpha buffer).
- MemAvailable at home 23 MB (swap used 20 of 56 MB; lipstick RSS 28 MB + swap 18 MB); with Settings open 16 to 20 MB.
- No SIGILL, no OOM kill, no panic; Hold Home restarts; flash file unchanged.
