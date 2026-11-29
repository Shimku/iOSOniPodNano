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

Runs on Linux and on macOS (android-extra/mac/make-android-images.sh) as
a normal user: the ramdisk (cpio) and the yaffs2 system images of 1.x-2.2
are read here in Python, ext4 system images with e2fsprogs' debugfs, and
every file's owner and mode come from the image itself (a mksquashfs
pseudo file), with fixed timestamps, so the same input gives the same
squashfs on both (checked against android-extra/SHA256SUMS-images.txt).
Needs: python3 (3.9+), curl, debugfs (2.3 and up), mksquashfs 4.6 with lz4.
"""
import gzip, hashlib, io, os, re, shutil, stat, struct, subprocess, sys, zipfile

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
             "UserDictionaryProvider",   # LatinIME 1.6 dies without user_dictionary
             "Browser", "AlarmClock", "DeskClock"}   # stock apps to try (usability pass)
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


def tool(name, extra=()):
    """a host tool: $NAME (e.g. DEBUGFS=...), PATH, or the usual places"""
    env = os.environ.get(name.upper())
    if env:
        return env
    for d in os.environ.get("PATH", "").split(os.pathsep) + list(extra):
        p = os.path.join(d, name)
        if os.access(p, os.X_OK):
            return p
    sys.exit("mkandroid: %s not found (see android-extra/README.txt)" % name)


def put(root, meta, rel, mode, uid, gid, data=None, target=None):
    """write one entry of an image under root and keep its owner and mode"""
    path = os.path.join(root, rel)
    t = stat.S_IFMT(mode)
    if os.path.lexists(path) and not os.path.isdir(path):
        os.unlink(path)
    if t == stat.S_IFDIR:
        os.makedirs(path, exist_ok=True)
    elif t == stat.S_IFLNK:
        os.symlink(target, path)
    elif t == stat.S_IFREG:
        with open(path, "wb") as f:
            f.write(data or b"")
    else:
        return          # device nodes: none needed (Android's init makes /dev)
    meta[rel] = (stat.S_IMODE(mode), uid, gid)


def read_cpio(blob, root, meta):
    """newc cpio (the ramdisk)"""
    o = 0
    while o + 110 <= len(blob):
        h = blob[o:o + 110]
        if h[:6] not in (b"070701", b"070702"):
            sys.exit("mkandroid: ramdisk: not a newc cpio")
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        mode, uid, gid, size, namesize = f[1], f[2], f[3], f[6], f[11]
        name = blob[o + 110:o + 110 + namesize - 1].decode()
        o = (o + 110 + namesize + 3) & ~3
        data = blob[o:o + size]
        o = (o + size + 3) & ~3
        if name == "TRAILER!!!":
            break
        if name in (".", ""):
            meta[""] = (stat.S_IMODE(mode), uid, gid)
            continue
        put(root, meta, name, mode, uid, gid, data, data.decode() if stat.S_ISLNK(mode) else None)


def read_yaffs2(img, root, meta):
    """yaffs2 as written by Android's mkyaffs2image (2048 + 64 byte chunks,
    packed tags at the start of the spare): what unyaffs does"""
    CH, SP = 2048, 64
    names = {1: ""}
    data = open(img, "rb").read()
    o, n = 0, len(data) // (CH + SP)
    i = 0
    while i < n:
        chunk = data[i * (CH + SP):i * (CH + SP) + CH]
        _, obj, _, nbytes = struct.unpack_from("<IIII", data, i * (CH + SP) + CH)
        i += 1
        if nbytes != 0xffff:
            continue
        typ, parent = struct.unpack_from("<II", chunk, 0)
        name = chunk[10:266].split(b"\0")[0].decode()
        mode, uid, gid = struct.unpack_from("<III", chunk, 268)
        size, equiv = struct.unpack_from("<Ii", chunk, 292)
        alias = chunk[300:460].split(b"\0")[0].decode("utf-8", "replace") if typ == 2 else ""
        rel = (names.get(parent, "") + "/" + name).lstrip("/")
        names[obj] = rel
        if typ == 1:                                    # file: its data chunks follow
            body, left = [], size
            while left > 0 and i < n:
                nb = struct.unpack_from("<I", data, i * (CH + SP) + CH + 12)[0]
                take = min(left, nb)
                body.append(data[i * (CH + SP):i * (CH + SP) + take])
                left -= take
                i += 1
            put(root, meta, rel, stat.S_IFREG | (mode & 0o7777), uid, gid, b"".join(body))
        elif typ == 2:
            put(root, meta, rel, stat.S_IFLNK | 0o777, uid, gid, target=alias)
        elif typ == 3:
            put(root, meta, rel, stat.S_IFDIR | (mode & 0o7777), uid, gid)
        elif typ == 4:                                  # hard link: a copy
            src = os.path.join(root, names[equiv])
            put(root, meta, rel, stat.S_IFREG | meta[names[equiv]][0], uid, gid, open(src, "rb").read())


def read_ext4(img, root, meta, prefix):
    """ext4 with debugfs (rdump for the files, ls -p for owners and modes)"""
    dbg = tool("debugfs", ["/sbin", "/usr/sbin", "/usr/local/opt/e2fsprogs/sbin",
                           "/opt/homebrew/opt/e2fsprogs/sbin"])
    os.makedirs(root, exist_ok=True)
    subprocess.run([dbg, "-R", "rdump / " + root, img], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    dirs = [""]
    for d, ds, fs in os.walk(root):
        for x in ds:
            dirs.append(os.path.relpath(os.path.join(d, x), root))
    cmds = os.path.join(os.path.dirname(img), "debugfs.cmds")
    open(cmds, "w").write("".join('ls -p "/%s"\n' % x for x in dirs))
    out = subprocess.run([dbg, "-f", cmds, img], check=True, capture_output=True).stdout.decode("utf-8", "replace")
    cur = None
    for line in out.splitlines():
        m = re.match(r'debugfs: ls -p "/(.*)"$', line)
        if m:
            cur = m.group(1)
            continue
        f = line.split("/")
        if cur is None or len(f) < 7 or f[5] == ".." or (f[5] == "." and cur):
            continue
        if int(f[1] or 0) == 0:     # unused directory slot
            continue
        if f[5] == ".":     # the volume's root
            meta[prefix] = (stat.S_IMODE(int(f[2], 8)), int(f[3]), int(f[4]))
            continue
        rel = (cur + "/" + f[5]).lstrip("/")
        mode = int(f[2], 8)
        meta[(prefix + "/" + rel).lstrip("/")] = (stat.S_IMODE(mode), int(f[3]), int(f[4]))
    os.unlink(cmds)


def check_case(meta):
    """macOS volumes are usually case-insensitive: two names that differ
    only in case would land on one file"""
    seen = {}
    for rel in meta:
        k = rel.lower()
        if k in seen and seen[k] != rel:
            sys.exit("mkandroid: %s and %s differ only in case; build on a case-sensitive volume" % (seen[k], rel))
        seen[k] = rel


def pseudo(root, meta, path):
    """owners and modes of every entry, for mksquashfs -pf"""
    lines = []
    lines.append('/ m %o %d %d' % meta.get("", (0o755, 0, 0)))
    for d, ds, fs in os.walk(root):
        ds.sort()
        for x in sorted(ds + fs):
            p = os.path.join(d, x)
            rel = os.path.relpath(p, root)
            st = os.lstat(p)
            if rel in meta:
                mode, uid, gid = meta[rel]
            elif stat.S_ISDIR(st.st_mode):
                mode, uid, gid = 0o755, 0, 0
            else:
                mode, uid, gid = (0o755 if st.st_mode & 0o100 else 0o644), 0, 0
            if stat.S_ISLNK(st.st_mode):
                mode = 0o777
            lines.append('"%s" m %o %d %d' % (rel, mode, uid, gid))
    open(path, "w").write("\n".join(lines) + "\n")
    return len(lines)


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
    url, sha1, inner, fmt, label = RELS[rel]
    z = fetch(url, sha1, os.path.join(dl, "android-sdk"))
    work = os.path.join(out, "work-" + rel)
    shutil.rmtree(work, ignore_errors=True)
    root = os.path.join(work, "root")
    os.makedirs(root)
    notes = ["%s from %s (sha1 %s)" % (label, os.path.basename(url), sha1)]
    meta = {}
    with zipfile.ZipFile(z) as zf:
        for n in ("ramdisk.img", "system.img"):
            with zf.open(inner + n) as src, open(os.path.join(work, n), "wb") as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
    rd = open(os.path.join(work, "ramdisk.img"), "rb").read()
    read_cpio(gzip.decompress(rd), root, meta)
    sysdir = os.path.join(root, "system")
    os.makedirs(sysdir, exist_ok=True)
    img = os.path.join(work, "system.img")
    sysmeta = {}
    if fmt == "yaffs2":
        read_yaffs2(img, sysdir, sysmeta)
    else:
        if open(img, "rb").read(4) == b"\x3a\xff\x26\xed":
            subprocess.run([tool("simg2img"), img, img + ".raw"], check=True)
            os.replace(img + ".raw", img)
        read_ext4(img, sysdir, sysmeta, "")
        lf = os.path.join(sysdir, "lost+found")
        if os.path.isdir(lf):
            shutil.rmtree(lf)
    for k, v in sysmeta.items():
        meta[("system/" + k) if k else "system"] = v
    meta = {k: v for k, v in meta.items() if not k.startswith("system/lost+found")}
    check_case(meta)
    for d, ds, fs in os.walk(root):     # readable for mksquashfs; the real modes are in meta
        for x in ds + fs:
            p = os.path.join(d, x)
            if not os.path.islink(p):
                os.chmod(p, os.lstat(p).st_mode | (0o700 if x in ds else 0o600))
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
                # (Settings and Calculator are kept since the usability pass: started
                # only when opened)
                drop = drop or (rel >= "4" and base in ("MediaProvider", "DownloadProvider",
                                                        "UserDictionaryProvider", "TelephonyProvider",
                                                        "WallpaperCropper", "PrintSpooler"))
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
    open(os.path.join(root, "android.zram"), "w").write(("24" if rel < "2.3" else "40") + "\n")
    sq = os.path.join(out, "android-%s.sqfs" % rel)
    if os.path.exists(sq):
        os.unlink(sq)
    pf = os.path.join(work, "pseudo.txt")
    pseudo(root, meta, pf)
    # fixed times, owners and modes from the image: the same file on Linux and macOS
    subprocess.run([tool("mksquashfs", ["/usr/local/bin", "/opt/homebrew/bin"]), root, sq,
                    "-comp", "lz4", "-b", "65536", "-noappend", "-no-xattrs", "-all-root",
                    "-pseudo-override", "-pf", pf, "-all-time", "1262304000", "-mkfs-time", "1262304000",
                    "-no-progress", "-quiet"], check=True)
    open(os.path.join(out, "android-%s.txt" % rel), "w").write("\n".join(notes) + "\n")
    shutil.rmtree(work)
    log("%s: %.1f MB" % (sq, os.path.getsize(sq) / 1e6))


main()
