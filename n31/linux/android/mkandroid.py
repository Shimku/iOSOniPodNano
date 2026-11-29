#!/usr/bin/env python3
"""Make the read-only Android image for the nano test bundle from a Google
Android SDK system image (downloaded at build time and checked; neither it
nor anything taken from it is kept in git).

  mkandroid.py REL OUTDIR [--dl DIR] [--keep-apps]
  -> OUTDIR/android-REL.sqfs  (squashfs, lz4, 64 KB blocks)
     OUTDIR/android-REL.txt   what was changed

The root is the image's ramdisk with its system partition at /system.
Changes (all listed in the .txt): init.rc no longer mounts flash
partitions (stage 1 has put the whole image under a RAM overlay) and does
not start the phone, Bluetooth, VPN, adb and dump services; build.prop gets
the nano's screen density and small Dalvik heaps; the iPod's buttons and
touch screen get Android key layout / input files (android/files); apps
that are not needed to reach the home screen are left out unless
--keep-apps.
"""
import gzip, hashlib, io, os, re, shutil, subprocess, sys, zipfile

B = "https://dl.google.com/android/repository/"
S = B + "sys-img/android/"
# REL: (url, sha1, name inside the zip, system format, label)
# sha1: from Google's repository XML (repository2-1.xml / sys-img2-1.xml),
# except 1.5 and 1.6 (no longer listed there; sha1 of the file fetched
# 2026-11-29).
RELS = {
    "1.5": (B + "android-1.5_r04-linux.zip", "5c134b7df5f4b8bd5b61ba93bdaebada8fa3468c", "android-1.5_r04-linux/images/", "yaffs2", "Android 1.5 (API 3, armeabi)"),
    "1.6": (B + "android-1.6_r03-linux.zip", "483ed088e45bbdf3444baaf9250c8b02e5383cb0", "android-1.6_r03-linux/images/", "yaffs2", "Android 1.6 (API 4, armeabi)"),
    "2.1": (B + "android-2.1_r03.zip", "5ce51b023ac19f8738500b1007a1da5de2349a1e", "android-2.1_r03-linux/images/", "yaffs2", "Android 2.1 (API 7, armeabi)"),
    "2.2": (B + "android-2.2_r03.zip", "231262c63eefdff8fd0386e9ccfefeb27a8f9202", "android-2.2_r03-linux/images/", "yaffs2", "Android 2.2 (API 8, armeabi)"),
    "2.3": (S + "armeabi-v7a-10_r05.zip", "8537616a7add47cce24c60f18bc2429e3dc90ae3", "armeabi-v7a/", "ext4", "Android 2.3.7 (API 10, armeabi-v7a)"),
    "4.0": (S + "armeabi-v7a-15_r05.zip", "03d7ed95a9d3b107e3f2e5b166d017ea12529e70", "armeabi-v7a/", "ext4", "Android 4.0.4 (API 15, armeabi-v7a)"),
    "4.1": (S + "armeabi-v7a-16_r06.zip", "69b944b0d5a18c8563fa80d7d229af64890f724e", "armeabi-v7a/", "ext4", "Android 4.1 (API 16, armeabi-v7a)"),
    "4.4": (S + "armeabi-v7a-19_r05.zip", "d1a5fd4f2e1c013c3d3d9bfe7e9db908c3ed56fa", "armeabi-v7a/", "ext4", "Android 4.4 (API 19, armeabi-v7a)"),
    "5.0": (S + "armeabi-v7a-21_r04.zip", "8c606f81306564b65e41303d2603e4c42ded0d10", "armeabi-v7a/", "ext4", "Android 5.0 (API 21, armeabi-v7a)"),
    "7.0": (S + "armeabi-v7a-24_r07.zip", "3454546b4eed2d6c3dd06d47757d6da9f4176033", "armeabi-v7a/", "ext4", "Android 7.0 (API 24, armeabi-v7a)"),
}
# services that need hardware the nano does not have, or are not needed
DROP_SERVICES = {"ril-daemon", "bluetoothd", "dbus", "hfag", "hsag", "opush", "pbap", "racoon",
                 "mtpd", "adbd", "flash_recovery", "dumpstate", "qemud", "goldfish-setup",
                 "goldfish-logcat", "bootanim", "sdcard", "fingerprintd", "gatekeeperd",
                 "perfprofd", "bluetooth", "hciattach", "keystore", "drm", "console_ro"}
# apps kept by default (package file names without .apk); everything else goes
KEEP_APPS = {"Launcher", "Launcher2", "Launcher3", "SystemUI", "SettingsProvider", "Settings", "PackageInstaller",
             "DefaultContainerService", "LatinIME", "ApplicationsProvider", "Calculator",
             "Term", "InputDevices", "FusedLocation", "Shell", "ExternalStorageProvider",
             "MediaProvider", "DownloadProvider", "TelephonyProvider", "WallpaperCropper",
             "Keyguard", "PrintSpooler", "BackupRestoreConfirmation", "CertInstaller",
             "KeyChain", "ProxyHandler", "SharedStorageBackup",
             "UserDictionaryProvider"}   # LatinIME 1.6 dies without user_dictionary
PROPS = {
    "ro.sf.lcd_density": "120",          # 240 x 432 on 1.5": ldpi
    "dalvik.vm.heapsize": "24m",         # CDD 2.x: at least 16 MB per app (ldpi/mdpi)
    "dalvik.vm.heapstartsize": "2m",
    "dalvik.vm.heapgrowthlimit": "16m",
    "dalvik.vm.jit.codecachesize": "0",  # 4.4 low-RAM advice (source.android.com low-ram)
    "ro.config.low_ram": "true",         # 4.4+: ActivityManager.isLowRamDevice()
    "ro.config.max_starting_bg": "2",
    "config.disable_bluetooth": "true",
    "ro.radio.noril": "yes",
    "keyguard.no_require_sim": "true",
    "ro.kernel.android.checkjni": "0",
    "persist.sys.language": "en",
}


def log(m):
    print("mkandroid: " + m, flush=True)


def fetch(url, sha1, dl):
    os.makedirs(dl, exist_ok=True)
    path = os.path.join(dl, os.path.basename(url))
    if not os.path.exists(path):
        subprocess.run(["curl", "-fL", "--retry", "3", "-o", path + ".part", url], check=True)
        os.rename(path + ".part", path)
    h = hashlib.sha1(open(path, "rb").read()).hexdigest()
    if h != sha1:
        sys.exit("%s: sha1 %s, expected %s" % (path, h, sha1))
    return path


def drop_services(rc, names, notes, fname):
    out, skip = [], False
    for line in rc.splitlines():
        s = line.strip()
        m = re.match(r"service\s+(\S+)", s)
        if m:
            skip = m.group(1) in names
            if skip:
                notes.append("%s: service %s not started" % (fname, m.group(1)))
        elif re.match(r"on\s", s) or s.startswith("import "):
            skip = False
        if not skip:
            out.append(line)
    return "\n".join(out) + "\n"


def patch_rc(root, notes):
    for fname in sorted(os.listdir(root)):
        if not fname.endswith(".rc"):
            continue
        p = os.path.join(root, fname)
        rc = open(p, errors="replace").read()
        new = []
        for line in rc.splitlines():
            s = line.strip()
            if re.match(r"mount\s+(yaffs2|ext4|emmc|ext3|vfat)\s", s) or \
               re.match(r"mount\s+rootfs\s+rootfs\s+/\s+ro\s+remount", s) or \
               re.match(r"mount_all\s", s):
                notes.append("%s: dropped '%s'" % (fname, s))
                new.append("    # nano: " + s)
                continue
            new.append(line)
        rc = drop_services("\n".join(new), DROP_SERVICES, notes, fname)
        open(p, "w").write(rc)


# ART (5.0 and up): use the prebuilt boot image in place instead of a
# relocated copy in /data (tmpfs = RAM; 5.0 run 17:25 died of OOM with
# 20 MB of shmem at 19 s), and never compile apps to native code at boot
ART_PROPS = {
    "dalvik.vm.extra-opts": "-Xnorelocate",
    "dalvik.vm.dex2oat-filter": "interpret-only",
    "dalvik.vm.image-dex2oat-filter": "interpret-only",
}


def set_props(path, notes, rel=""):
    props = dict(PROPS, **(ART_PROPS if rel >= "5" else {}))
    lines = open(path, errors="replace").read().splitlines() if os.path.exists(path) else []
    keep = [l for l in lines if l.split("=", 1)[0].strip() not in props]
    keep += ["# nano7 (android/mkandroid.py)"] + ["%s=%s" % kv for kv in props.items()]
    open(path, "w").write("\n".join(keep) + "\n")
    notes.append("%s: set %s" % (os.path.basename(path), ", ".join("%s=%s" % kv for kv in props.items())))


def main():
    rel, out = sys.argv[1], os.path.abspath(sys.argv[2])
    dl = sys.argv[sys.argv.index("--dl") + 1] if "--dl" in sys.argv else os.path.join(out, "dl")
    keep_apps = "--keep-apps" in sys.argv
    if os.geteuid() != 0:
        # owners and modes of the image's files are kept with fakeroot
        os.execvp("fakeroot", ["fakeroot", sys.executable] + sys.argv)
    url, sha1, inner, fmt, label = RELS[rel]
    z = fetch(url, sha1, os.path.join(dl, "android-sdk"))
    work = os.path.join(out, "work-" + rel)
    shutil.rmtree(work, ignore_errors=True)
    root = os.path.join(work, "root")
    os.makedirs(root)
    notes = ["%s from %s (sha1 %s)" % (label, os.path.basename(url), sha1)]
    with zipfile.ZipFile(z) as zf:
        for n in ("ramdisk.img", "system.img"):
            with zf.open(inner + n) as src, open(os.path.join(work, n), "wb") as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
    rd = open(os.path.join(work, "ramdisk.img"), "rb").read()
    subprocess.run(["cpio", "-id", "--quiet"], input=gzip.decompress(rd), cwd=root, check=True)
    sysdir = os.path.join(root, "system")
    os.makedirs(sysdir, exist_ok=True)
    img = os.path.join(work, "system.img")
    if fmt == "yaffs2":
        subprocess.run(["unyaffs", img], cwd=sysdir, check=True, stdout=subprocess.DEVNULL)
    else:
        if open(img, "rb").read(4) == b"\x3a\xff\x26\xed":
            subprocess.run(["simg2img", img, img + ".raw"], check=True)
            os.replace(img + ".raw", img)
        subprocess.run(["/sbin/debugfs", "-R", "rdump / " + sysdir, img], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        lf = os.path.join(sysdir, "lost+found")
        if os.path.isdir(lf):
            shutil.rmtree(lf)
    os.unlink(img)
    os.unlink(os.path.join(work, "ramdisk.img"))
    patch_rc(root, notes)
    set_props(os.path.join(sysdir, "build.prop"), notes, rel)
    # software GL (libagl, GLES 1.1) instead of the emulator's host GL pipe
    egl = os.path.join(sysdir, "lib", "egl")
    if os.path.isdir(egl):
        for f in os.listdir(egl):
            if "emulation" in f:
                os.unlink(os.path.join(egl, f))
                notes.append("removed /system/lib/egl/" + f)
        if os.path.exists(os.path.join(egl, "egl.cfg")) or rel < "5":
            open(os.path.join(egl, "egl.cfg"), "w").write("0 0 android\n")
            notes.append("egl.cfg: 0 0 android (software GL)")
        # 4.4 and up: the EGL loader always skips a file named libGLES_android.so
        # unless it detects the emulator without GPU (Loader.cpp); the same
        # library under another libGLES_*.so name is loaded as the driver
        sw = os.path.join(egl, "libGLES_android.so")
        if rel >= "4.4" and os.path.exists(sw):
            os.rename(sw, os.path.join(egl, "libGLES_swagl.so"))
            notes.append("renamed /system/lib/egl/libGLES_android.so -> libGLES_swagl.so")
    here = os.path.dirname(os.path.abspath(__file__))
    # 4.x: no GLES 2.0 here, so hwui must report "not available" (dexpatch.py)
    if "4" <= rel < "5":
        fw = os.path.join(sysdir, "framework")
        odex, jar = os.path.join(fw, "framework.odex"), os.path.join(fw, "framework.jar")
        args = ["Landroid/view/GLES20Canvas;", "isAvailable", "0"]
        if os.path.exists(odex):
            subprocess.run([sys.executable, os.path.join(here, "dexpatch.py"), odex] + args, check=True)
        else:
            tmp = os.path.join(work, "classes.dex")
            with zipfile.ZipFile(jar) as z:
                open(tmp, "wb").write(z.read("classes.dex"))
                items = [(i, z.read(i.filename)) for i in z.infolist() if i.filename != "classes.dex"]
            subprocess.run([sys.executable, os.path.join(here, "dexpatch.py"), tmp] + args, check=True)
            with zipfile.ZipFile(jar, "w") as z:
                for i, data in items:
                    z.writestr(i, data)
                z.write(tmp, "classes.dex", zipfile.ZIP_DEFLATED)
            os.unlink(tmp)
        notes.append("framework: GLES20Canvas.isAvailable() -> false (software drawing, no GLES 2.0)")
    for f, d in (("iPod_nano_buttons.kl", "usr/keylayout"), ("iPod_nano_touch_screen.idc", "usr/idc")):
        os.makedirs(os.path.join(sysdir, d), exist_ok=True)
        shutil.copy(os.path.join(here, "files", f), os.path.join(sysdir, d, f))
        notes.append("added /system/%s/%s" % (d, f))
    if not keep_apps:
        gone, kept = [], []
        for sub in ("app", "priv-app"):
            appdir = os.path.join(sysdir, sub)
            if not os.path.isdir(appdir):
                continue
            for f in sorted(os.listdir(appdir)):
                base = f.rsplit(".", 1)[0]
                p = os.path.join(appdir, f)
                # 2.1-2.3 LatinIME (contacts dictionary AsyncTask) dies without the contacts provider
                # 2.3 at the Bluetooth-on level thrashed (media ANR, home at 106 s)
                # with the media/download providers (13 MB process) next to contacts
                drop = rel == "2.3" and base in ("MediaProvider", "DownloadProvider")
                # 4.x: 40 MB zram filled and OOM (4.0 run 16:30) with these up at boot
                drop = drop or (rel >= "4" and base in ("MediaProvider", "DownloadProvider", "Settings",
                                                        "UserDictionaryProvider", "TelephonyProvider",
                                                        "Calculator", "WallpaperCropper", "PrintSpooler"))
                if drop or (base not in KEEP_APPS and not (rel in ("2.1", "2.2", "2.3") and base == "ContactsProvider")):
                    shutil.rmtree(p) if os.path.isdir(p) else os.unlink(p)
                    if not f.endswith(".odex"):
                        gone.append(sub + "/" + base)
                elif not f.endswith(".odex"):
                    kept.append(sub + "/" + base)
        notes.append("apps left out: " + " ".join(gone))
        notes.append("apps kept: " + " ".join(kept))
    for d in ("data", "cache", "mnt", "sdcard", "acct", "config"):
        if not os.path.lexists(os.path.join(root, d)):
            os.makedirs(os.path.join(root, d))
    open(os.path.join(root, "android.release"), "w").write(label + "\n")
    # 4.4 and up import /init.${ro.hardware}.rc for the storage setup; the
    # nano's kernel reports "Generic DT based system". Without
    # EXTERNAL_STORAGE, android.os.Debug's static init throws and zygote dies.
    if rel >= "4.4":
        open(os.path.join(root, "init.genericdtbasedsystem.rc"), "w").write(
            "# nano: storage part of init.goldfish.rc (RAM only)\n"
            "on init\n"
            "    mkdir /storage/sdcard 0775 system system\n"
            "    export EXTERNAL_STORAGE /storage/sdcard\n"
            "    symlink /storage/sdcard /sdcard\n"
            "    symlink /storage/sdcard /mnt/sdcard\n")
        if rel >= "5":
            # 5.0+: zygote (class main) starts on "nonencrypted", which init
            # triggers after mount_all; there is no mount_all here
            open(os.path.join(root, "init.genericdtbasedsystem.rc"), "a").write(
                "\non boot\n    trigger nonencrypted\n")
        notes.append("added /init.genericdtbasedsystem.rc (EXTERNAL_STORAGE)")
    # zram size for stage 1 (android.zram= on the command line wins): 4.x and up
    # fill 24 MB of swap before the launcher draws (4.0 run, 16:17)
    open(os.path.join(root, "android.zram"), "w").write(("24" if rel < "4" else "40") + "\n")
    sq = os.path.join(out, "android-%s.sqfs" % rel)
    if os.path.exists(sq):
        os.unlink(sq)
    subprocess.run(["mksquashfs", root, sq, "-comp", "lz4", "-b", "65536", "-noappend",
                    "-no-progress", "-quiet"], check=True)
    open(os.path.join(out, "android-%s.txt" % rel), "w").write("\n".join(notes) + "\n")
    shutil.rmtree(work)
    log("%s: %.1f MB" % (sq, os.path.getsize(sq) / 1e6))


main()
