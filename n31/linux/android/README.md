# Android on the nano's Linux (NanoEmu results)

Google's Android SDK emulator system images (downloaded and checked at
build time by `mkandroid.py`, never in git), trimmed and packed into a
read-only squashfs, started from Linux 6.18 by `rootfs/init`. Writes go
to RAM only. The kernel adds binder protocol 7, ashmem/logger/alarm shims,
the ARMv5 TLS word, an RGB565 RAM framebuffer, zram and (for 7.0)
SELinux. Every result below comes from NanoEmu (`tests/android_emu.py`,
`-cpu cortex-a7,neon=off,vfp-d32=off`, 64 MB). Times are NanoEmu wall
time on the build box, not iPod times. Nothing ran on an iPod.

Levels: "off" = Bluetooth off (57.5 MB for Linux), "bt" = Bluetooth on
(53.5 MB). Home = ActivityManager logged the launcher as displayed.

| Release | Runtime | Result (off / bt) | Home (off / bt) | After boot, off | Main blocker found and how it was handled |
|---|---|---|---|---|---|
| 1.6 | Dalvik, ARMv5 | measured: home, no crashes / same | 21 s / 25 s | MemAvailable 11.2 MB, swap 8.7 of 24 MB | dynamic misc minors >255 vs 16-bit makedev; READ_IMPLIES_EXEC ashmem rule; RGB565-only SurfaceFlinger |
| 2.2 | Dalvik, ARMv5 | measured: home, no crashes / same | 33 s / 35 s | MemAvailable 8.0 MB, swap full | RGB565 gralloc; LatinIME needs the contacts provider |
| 2.3.7 | Dalvik, ARMv7 | measured: home, no crashes / same | 45 s / 60 s | MemAvailable 16.9 MB, swap 22 of 24 MB | /dev/alarm, power_supply, RGBX colours (RGB565 fb) |
| 4.0.4 | Dalvik | measured: home / home after one SystemUI ANR | 59 s / 74 s | MemAvailable 20.0 MB, swap 37 of 40 MB | GLES 2.0: Launcher died in HardwareRenderer ("eglConfig not initialized"); `dexpatch.py` makes GLES20Canvas.isAvailable() false (software drawing) |
| 4.4.2 low-RAM | Dalvik | measured: home with LatinIME and SystemUI ANRs / Launcher displayed at 166 s, 2 SystemUI ANRs, last screenshot black | 111 s / 166 s | MemAvailable 16.4 MB, swap 40 of 40 MB | EGL loader skips libGLES_android.so (renamed); installd EXDEV on overlayfs (/data on tmpfs); EXTERNAL_STORAGE via init.${ro.hardware}.rc |
| 5.0.2 | ART | measured: no home. system_server reaches "System now ready", then ANR in system, 83 % CPU in the kernel, SystemUI stuck in D state, 40 MB swap full | none in ~4 min | MemFree 5.5 MB, swap 0 free | memory: boot.oat 50.8 MB + boot.art 11.8 MB mapped, apps dex2oat'd into RAM. Fixed on the way: boot image relocation into RAM (OOM panic), SurfaceFlinger EGL config (RGB565), zygote never started (no mount_all) |
| 7.0 | ART | measured: init starts every service, zygote dies with SIGILL every ~24 s (15 restarts in 6 min) | none | MemAvailable 21-27 MB, swap 19-25 of 40 MB free | SELinux mandatory: kernel SELinux, permissive; files labelled in the squashfs and /system bound read-only from it (on the overlay they read as unlabelled and init started no /system service); /init.unknown.rc imports /system/etc/init. Stopped at: "undefined instruction" in ART's precompiled boot image, a VLDR into d31 (code eddd fb22): the iPod and NanoEmu have 16 double registers (vfpv3d16). ART's dex2oat has no option for that and the SDK has no host dex2oat, so going further needs an AOSP 7.0 build with a changed ART (not done) |
| 6.0, 8.1 Go, 9, 10+ | ART | estimated, not run | | | 8.1 Go and later need 64-bit binder (not checked here), 512 MB+ in the CDD; 5.0 already does not fit |

Checks that hold for every release run:

- NEON: never executed. `/proc/cpuinfo` Features: `vfp vfpv3 vfpv3d16 tls vfpv4 idiva idivt`, no `neon`. The only undefined-instruction traps are OpenSSL's CNTVCT tick probe (libcrypto, inside its SIGILL guard, harmless); its NEON probe is skipped because AT_HWCAP has no NEON. Exception: 7.0's boot image uses d16-d31 (see its row). NEON being required is a CDD rule, not something these 32-bit images ran into.
- Binder: 5.0 and 7.0 libbinder both use the 32-bit BINDER_WRITE_READ (0xc0186201), protocol 7, which this kernel provides.
- GLES 2.0: SurfaceFlinger runs on the software GLES 1.x renderer on every release up to 7.0 boot; only app drawing (hwui) needed it, from 4.0.
- Flash file unchanged after every run.

## The Android tile (android-extra), usability runs

`tests/android_tile_emu.py` starts each image from the Linux tile in
NanoEmu (linux-tile.bin, Bluetooth-off level, 64 MB), presses the iPod
buttons and taps the screen through QMP, and opens the stock apps. All
measured in the emulator on 29 and 30 Nov 2026, nothing on an iPod. Pass
for a button or tap = the screenshot changed as expected; pass for an
app = ActivityManager's "Displayed" line or the app's window on top; the
click passes only if it is in the I2S capture; the level check reads
every codec headphone-gain write (always 0x5c = -36 dB, never above 0x6c
= -20 dB). Images: 2.2 and 4.0 are lean (no keyboard; 4.0 also no status
bar and no Launcher first-run hints), the others are the trimmed SDK
images.

Quick boots (boot, screen on, click, Play, Power, Volume, Home, touch,
sound, level, hold-Home restart, flash unchanged):

| Release | Passed | Home after Start (s) | Click after home (s) | MemAvailable at home |
|---|---|---|---|---|
| 1.6 | 6 of 6 (5 on d52434b0, 1 on 30684a60) | 22 to 23 | no sound file in 1.6 | 9.2 to 13.5 MB |
| 2.2 lean | 5 of 5 on 30684a60 (one with a forced watchdog restart) | 28 to 32 | 64 | 8.8 to 11.7 MB |
| 2.3.7 | 7 of 7 (5 on d52434b0, 2 on 30684a60) | 50 to 66 | 23 to 37 | 15.6 to 21.2 MB |

2.2 MountService hang: in 4 of about 30 2.2 boots (normal and lean
image) home never came: "E/VoldConnector: No connection to daemon" at
start-up, then "W/MountService: Waiting too long for mReady!" every 5 s
for good. Estimated cause (2.2 code, matches the log): the vold
connector calls back before its output stream is set, so the first
command fails and its reply never comes; 2.3 does it in the other order.
The image cannot be changed there, so stage 1 leaves a watchdog in the
old root (2.2 only): it restarts system_server (zygote and init bring it
back) after 30 s of that warning, or when Android has not reported boot
completed 180 s after start, at most 4 times. Measured: a hang rescued
by the 180 s rule (restart at 194 s, home at 212 s, run 01:37); a forced
restart (android.bootwatch=6 in an image copy): new system_server 4 s
later, home 32 s after Start; normal boots are not touched.

Full runs with the apps (tile bin 30684a60 unless noted):

| Release | Result | Apps (open time) |
|---|---|---|
| 1.6 | every step PASS (515755fb) | Calculator 1.0 s, Settings 1.2 s, Browser 1.6 s (page loaded), Alarm Clock 1.5 s; swap nearly full after the four |
| 2.2 lean | every step PASS | Calculator 1.4 s, Settings 2.0 s, Browser 3.2 s (page loaded), Alarm Clock 1.4 s; home 28 s |
| 2.3.7 | every step PASS (twice: d52434b0 and 30684a60) | Calculator 3.1 to 3.2 s (7+8=15 tapped), Settings 2.9 to 4.6 s, Browser 12.4 to 12.5 s (data: page plus a "No network connection" box), Clock 4.2 to 5.1 s; home 66 s, 20.9 MB available |
| 4.0.4 lean | home 58 to 67 s, click 25 to 36 s after home, touch, Volume, sound, level and all four apps PASS; Play, Power and Home FAIL on the test's timing (two runs) | Calculator 8.7 to 12.4 s, Settings 14.2 to 14.5 s, Browser window on top (screenshots blank), Clock 19.1 to 22.2 s |

4.0.4 keys: the screenshots show each key working, but late: the
Play menu appeared only about 10 s after the key, and the app list and
the volume panel were still fading out more than 10 s after Power and
Home, even with the test's waits made 3x longer (runs 01:56 and 02:37;
swap 10 to 16 MB free). Usable for a look, not for real use.

The full 2.2 image (with keyboard and contacts) ran out of swap after
Calculator (40 MB zram full, about 1 MB available): Settings, Browser and
Clock did not open (run 01:37), so 2.2 is lean by default. The 4.0.4
image with keyboard and status bar reached home in 157 s and showed
"Launcher is not responding" with swap full.

Chat on this linux.bin: the Android kernel parts take about 1.5 MB
(MemTotal 57524 kB instead of 58304 kB; INET, binder, overlayfs,
squashfs, zram, and a 256 KB INET port table). Chat's first start still
picks the 42M (4-bit table), with 44900 kB available; a second start in
the same session sees 43528 kB and picks the 15M (the extras'
linux.bin: 46400 and 45024 kB, 42M both times). The normal linux.bin is
unchanged; `copy-android.sh --undo` puts it back.
