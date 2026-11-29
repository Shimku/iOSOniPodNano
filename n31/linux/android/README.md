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
| 7.0 | ART | measured: init reboots to recovery, before zygote | none | n/a | SELinux mandatory: fixed selinuxfs and setenforce (kernel SELinux, permissive); stopped at "restorecon failed: Operation not supported" on the overlayfs root. Estimated next blocker: the same memory as 5.0 (boot.oat 9.0 MB + boot.art 5.3 MB, smaller) |
| 6.0, 8.1 Go, 9, 10+ | ART | estimated, not run | | | 8.1 Go and later need 64-bit binder (not checked here), 512 MB+ in the CDD; 5.0 already does not fit |

Checks that hold for every release run:

- NEON: never executed. `/proc/cpuinfo` Features: `vfp vfpv3 vfpv3d16 tls vfpv4 idiva idivt`, no `neon`. The only undefined-instruction traps are OpenSSL's CNTVCT tick probe (libcrypto, inside its SIGILL guard, harmless); its NEON probe is skipped because AT_HWCAP has no NEON. NEON being required is a CDD rule, not something these 32-bit images ran into.
- Binder: 5.0 and 7.0 libbinder both use the 32-bit BINDER_WRITE_READ (0xc0186201), protocol 7, which this kernel provides.
- GLES 2.0: SurfaceFlinger runs on the software GLES 1.x renderer on every release up to 7.0 boot; only app drawing (hwui) needed it, from 4.0.
- Flash file unchanged after every run.
