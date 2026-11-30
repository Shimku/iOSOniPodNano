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
measured in the emulator on 29 and 30 Nov 2026 with tile linux.bin
d52434b0, nothing on an iPod. Pass for a button or tap = the screenshot
changed as expected; pass for an app = ActivityManager's "Displayed"
line or the app's window on top; the click passes only if it is in the
I2S capture; the level check reads every codec headphone-gain write.

Reliability, 5 quick boots each (boot, screen on, click, Play, Power,
Volume, Home, touch, sound, level, hold-Home restart, flash unchanged):

| Release | Passed | Home after Start (s) | Click after home (s) | MemAvailable at home |
|---|---|---|---|---|
| 1.6 | 5 of 5 | 22, 22, 23, 22, 23 | no sound file in 1.6 | 9.9 to 13.5 MB |
| 2.2 | 5 of 5 | 31, 34, 33, 33, 32 | 58 to 59 | 6.2 to 8.0 MB |
| 2.3.7 | 5 of 5 | 52, 66, 53, 56, 50 | 23 to 37 | 15.6 to 21.2 MB |

2.2 stalled once before home in 8 tile boots ("MountService: Waiting too
long for mReady", run 20:15); not seen again, cause not found.

Full runs with the apps:

| Release | Result | Apps (open time) |
|---|---|---|
| 2.3.7 | every step PASS | Calculator 3.2 s (7+8=15 tapped), Settings 4.6 s, Browser 12.4 s (data: page plus a "No network connection" box), Clock 4.2 s |
| 4.0.4 (lean image: no keyboard, no status bar) | home 62 s; Home key FAIL (volume panel still up 7 s later) | Calculator 11.7 s, Settings 14.6 s, Browser window on top (screenshots blank), Clock 23.8 s |
| 1.6, 2.2 | see ANDROID_PROGRESS (rerun with apps started in the background: their am does not return and blocked the test's console) | |

The 4.0.4 image with keyboard and status bar reached home in 157 s and
showed "Launcher is not responding" with swap full; the lean one has
15.6 MB available at home.
