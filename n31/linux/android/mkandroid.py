#!/usr/bin/env python3
"""Make the read-only Android image for the nano test bundle from a Google
Android SDK system image (downloaded at build time and checked; neither it
nor anything taken from it is kept in git).

  mkandroid.py REL OUTDIR [--dl DIR] [--keep-apps]
  -> OUTDIR/android-REL.sqfs  (squashfs, lz4, 16 KB blocks)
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
# sha1: as listed in Google's repository XML: platform zips in
# dl.google.com/android/repository/repository2-1.xml, system images in
# .../sys-img/android/sys-img2-1.xml (all ten checked 2026-11-29; 4.2 added 2026-12-04).
RELS = {
    "1.5": (B + "android-1.5_r04-linux.zip", "5c134b7df5f4b8bd5b61ba93bdaebada8fa3468c", "android-1.5_r04-linux/images/", "yaffs2", "Android 1.5 (API 3, armeabi)"),
    "1.6": (B + "android-1.6_r03-linux.zip", "483ed088e45bbdf3444baaf9250c8b02e5383cb0", "android-1.6_r03-linux/images/", "yaffs2", "Android 1.6 (API 4, armeabi)"),
    "2.1": (B + "android-2.1_r03.zip", "5ce51b023ac19f8738500b1007a1da5de2349a1e", "android-2.1_r03-linux/images/", "yaffs2", "Android 2.1 (API 7, armeabi)"),
    "2.2": (B + "android-2.2_r03.zip", "231262c63eefdff8fd0386e9ccfefeb27a8f9202", "android-2.2_r03-linux/images/", "yaffs2", "Android 2.2 (API 8, armeabi)"),
    "2.3": (S + "armeabi-v7a-10_r05.zip", "8537616a7add47cce24c60f18bc2429e3dc90ae3", "armeabi-v7a/", "ext4", "Android 2.3.7 (API 10, armeabi-v7a)"),
    "4.0": (S + "armeabi-v7a-15_r05.zip", "03d7ed95a9d3b107e3f2e5b166d017ea12529e70", "armeabi-v7a/", "ext4", "Android 4.0.4 (API 15, armeabi-v7a)"),
    "4.1": (S + "armeabi-v7a-16_r06.zip", "69b944b0d5a18c8563fa80d7d229af64890f724e", "armeabi-v7a/", "ext4", "Android 4.1 (API 16, armeabi-v7a)"),
    "4.2": (S + "armeabi-v7a-17_r06.zip", "a18a3fd0958ec4ef52507f58e414fc5c7dfd59d6", "armeabi-v7a/", "ext4", "Android 4.2.2 (API 17, armeabi-v7a)"),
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
             "Browser", "AlarmClock", "DeskClock",   # stock apps to try (usability pass)
             # the SDK images' first-boot app: sets device_provisioned=1 and disables itself.
             # Without it the Home key did nothing in 1.6 to 4.0 (KeyguardViewMediator
             # treats an unprovisioned device as input-restricted; NanoEmu, 2 Dec). It runs
             # at every start here, as /data is in RAM (and once more later: the
             # stage-1 init's setup-again.sh).
             "SdkSetup"}
# More of the SDK image's own apps per release (5 Dec, after the ninth iPod
# test: "five apps is too few, about nine or ten if the start takes about as
# long"). Every app here costs start-up time on every start (its code is
# compiled at each start: /data is in RAM): on the iPod 2.3 reached its home
# screen in about 1 min 30 s with five apps and Frozen Bubble, 1 min 50 s
# with kit-10's fourteen. Google's own Music (it finds no songs: no SD card),
# Spare Parts, Dev Tools (and 1.6's Gestures Builder), plus the keyboard where
# a release's lean image had none: 2.2 (with the contacts and user dictionary
# providers it needs) and 4.0. 4.0's keyboard fits since the low memory
# killer (os-tiles-10): at the iPod's speed (NanoEmu icount, 5 Dec) home 64 s
# with it, 72 s without, the Browser's keyboard up 5 s after a tap, every key
# check passed. 4.2 stays without one: with it, Home from the app list took
# over 30 s instead of 2 and swap had 1.5 of 56 MB free at home. --keep NAME
# puts any other one back. The F-Droid apps are not in the images: they go in
# the iPod's Android/apps folder (android/rootfs/init).
KEEP_MORE = {
    "1.6": {"Music", "SpareParts", "Development", "GestureBuilder"},
    "2.2": {"LatinIME", "ContactsProvider", "UserDictionaryProvider", "Music", "SpareParts", "Development"},
    "2.3": {"Music", "SpareParts", "Development"},
    "4.0": {"LatinIME", "UserDictionaryProvider", "Music", "Development"},
    "4.2": {"Music", "Development"},
}
# Open-source apps from F-Droid's archive (builds that run on these
# releases): name: (URL, SHA-256 from F-Droid's index, first release).
# Not in the images since kit-11: --get-apps downloads them for the iPod's
# Android/apps folder, where a person adds and deletes apps in Finder.
# DEFAULT_APPS go there with the images; the rest wait in the kit's
# more-apps folder.
EXTRA_APKS = {
    "FrozenBubble": ("https://f-droid.org/archive/org.jfedor.frozenbubble_13.apk",
                     "93b2e25005974b6168b3c6fba98c9aec96a30109d5f06e3fe23a18b4b86fdd60", "1.5"),     # GPL-2.0+
    "OpenSudoku": ("https://f-droid.org/archive/cz.romario.opensudoku_1105.apk",
                   "84d7778cae3560ccb3cc9b3e03d9fe7974d55d50d9cc775ecbb4e7d7b632d75e", "1.5"),       # GPL-3.0
    "Notepad": ("https://f-droid.org/archive/bander.notepad_12.apk",
                "f10b04137a7d9968f65171d97c56d793e559a76584f388589f52def440cb7ae3", "1.5"),          # Apache-2.0
    "Arity": ("https://f-droid.org/archive/arity.calculator_27.apk",
              "7b494b4c0fa0ec3c3047fc980d12b82b8049e125c91baf571df8071e3126dcc9", "1.5"),            # Apache-2.0
    "ReplicaIsland": ("https://f-droid.org/archive/com.replica.replicaisland_14.apk",
                      "35d900fabe6bbc05899c3fcc0fb5926a5a901d807889d0d111b34a1e87d7acde", "1.6"),    # Apache-2.0
    "Blockinger": ("https://f-droid.org/archive/org.blockinger.game_14.apk",
                   "0c51e2255401eeb16ada6ea4eaa8aec1c2b715a789b12a004355a3812fe1c111", "2.2"),       # GPL-3.0+
}
DEFAULT_APPS = {"FrozenBubble", "ReplicaIsland", "OpenSudoku"}


def fetch256(url, sha256, dl):
    os.makedirs(dl, exist_ok=True)
    path = os.path.join(dl, os.path.basename(url))
    if not os.path.exists(path) or hashlib.sha256(open(path, "rb").read()).hexdigest() != sha256:
        subprocess.run(["curl", "-fL", "--retry", "3", "-o", path + ".part", url], check=True)
        os.rename(path + ".part", path)
    h = hashlib.sha256(open(path, "rb").read()).hexdigest()
    if h != sha256:
        sys.exit("%s: sha256 %s, expected %s" % (path, h, sha256))
    return path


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
    # Google's SDK images are "eng" builds, where StrictMode flashes a red
    # border round the screen whenever an app's main thread reads or writes
    # storage, and writes a report of each case to DropBox (4.0 on the iPod,
    # 4 Dec: red borders all the time). On eng builds only this property
    # turns that off (StrictMode.conditionallyEnableDebugLogging, 4.0.4 and
    # 4.2.2); "persist.sys.strictmode.visual" alone does not. 2.3's StrictMode
    # has no flash and no such switch.
    "persist.sys.strictmode.disable": "true",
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


def check_case(meta, root):
    """macOS volumes are usually case-insensitive: two names that differ
    only in case would land on one file (1.6 to 4.4 have none; 7.0 has
    two ringtones, fine on a case-sensitive volume)"""
    probe = os.path.join(root, ".Case-Probe")
    open(probe, "w").close()
    insensitive = os.path.exists(probe.lower())
    os.unlink(probe)
    if not insensitive:
        return
    seen = {}
    for rel in meta:
        k = rel.lower()
        if k in seen and seen[k] != rel:
            sys.exit("mkandroid: %s and %s differ only in case; build on a case-sensitive volume" % (seen[k], rel))
        seen[k] = rel


def pseudo(root, meta, path, extra=()):
    """owners and modes of every entry, for mksquashfs -pf"""
    lines = list(extra)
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


def file_contexts_bin(path):
    """the (regex, file type, context) lines of a compiled SELinux
    file_contexts.bin (libselinux label_file format, versions 2 to 4, as
    in 7.0: only the regex text is used, the compiled PCRE data skipped)"""
    b = open(path, "rb").read()
    o = [0]

    def take(fmt):
        v = struct.unpack_from(fmt, b, o[0])[0]
        o[0] += 4
        return v

    def raw(n):
        o[0] += n
        return b[o[0] - n:o[0]]
    if take("<I") != 0xf97cff8a:
        sys.exit("%s: not a compiled file_contexts" % path)
    ver = take("<I")
    if not 2 <= ver <= 4:
        sys.exit("%s: version %d not known" % (path, ver))
    raw(take("<I"))                         # PCRE version text
    for _ in range(take("<I")):             # stems
        raw(take("<I") + 1)
    specs = []
    for _ in range(take("<I")):
        ctx = raw(take("<I")).rstrip(b"\0").decode()
        rx = raw(take("<I")).rstrip(b"\0").decode()
        mode = take("<I") if ver >= 3 else 0
        take("<i")                          # stem
        take("<I")                          # has meta characters
        if ver >= 4:
            take("<I")                      # prefix length
        raw(take("<I"))                     # compiled regex
        raw(take("<I"))                     # study data
        specs.append((rx, mode, ctx))
    if o[0] != len(b):
        sys.exit("%s: %d bytes left over" % (path, len(b) - o[0]))
    return specs


def selinux_labels(root, meta, specs):
    """security.selinux of every entry, as restorecon would give it: the
    last matching line wins (the compiled file is in libselinux's order)"""
    comp = [(re.compile("^(?:%s)$" % rx), mode, ctx) for rx, mode, ctx in reversed(specs)]
    labels = {}
    for d, ds, fs in os.walk(root):
        for x in ds + fs + ([None] if d == root else []):
            p = d if x is None else os.path.join(d, x)
            rel = os.path.relpath(p, root)
            path = "/" if rel == "." else "/" + rel
            st = os.lstat(p)
            ftype = stat.S_IFMT(st.st_mode)
            for rx, mode, ctx in comp:
                if (not mode or mode == ftype) and rx.match(path):
                    if ctx != "<<none>>":
                        labels["" if rel == "." else rel] = ctx
                    break
    return labels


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
               re.match(r"mount_all\s", s) or \
               re.match(r"init_user0$", s):
                # init_user0 (7.0): init runs "vdc --wait cryptfs init_user0"
                # and waits for vold forever when vold is not up (7.0 run 21:07:
                # init in poll, vdc sleeping, no vold, nothing else started)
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
    if rel >= "4" and ("--lean" in sys.argv or rel in ("4.0", "4.2")):
        # Launcher2 shows no first-run hints ("clings") in a test harness:
        # in run 00:15 they covered the home screen and slowed it down
        props["ro.test_harness"] = "1"
    lines = open(path, errors="replace").read().splitlines() if os.path.exists(path) else []
    keep = [l for l in lines if l.split("=", 1)[0].strip() not in props]
    keep += ["# nano7 (android/mkandroid.py)"] + ["%s=%s" % kv for kv in props.items()]
    open(path, "w").write("\n".join(keep) + "\n")
    notes.append("%s: set %s" % (os.path.basename(path), ", ".join("%s=%s" % kv for kv in props.items())))


def get_apps(default_dir, more_dir, dl):
    """mkandroid.py --get-apps DEFAULT_DIR MORE_DIR [--dl DIR]: every app in
    EXTRA_APKS from F-Droid (checked by SHA-256), DEFAULT_APPS into
    DEFAULT_DIR (for the iPod's Android/apps), the others into MORE_DIR,
    each as NAME.apk; a line per app with its first Android release"""
    for d in (default_dir, more_dir):
        os.makedirs(d, exist_ok=True)
    for name, (url, sha256, first) in sorted(EXTRA_APKS.items()):
        apk = fetch256(url, sha256, os.path.join(dl, "f-droid"))
        dest = default_dir if name in DEFAULT_APPS else more_dir
        for d in (default_dir, more_dir):
            if d != dest and os.path.exists(os.path.join(d, name + ".apk")):
                os.unlink(os.path.join(d, name + ".apk"))
        shutil.copyfile(apk, os.path.join(dest, name + ".apk"))
        print("  %-14s Android %s and up  %s" % (name, first, "Android/apps (on the iPod)" if dest == default_dir else os.path.basename(more_dir)))


def main():
    if sys.argv[1] == "--get-apps":
        dl = sys.argv[sys.argv.index("--dl") + 1] if "--dl" in sys.argv else "dl"
        return get_apps(os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3]), dl)
    rel, out = sys.argv[1], os.path.abspath(sys.argv[2])
    dl = sys.argv[sys.argv.index("--dl") + 1] if "--dl" in sys.argv else os.path.join(out, "dl")
    keep_apps = "--keep-apps" in sys.argv
    keep_names = {sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--keep" and i + 1 < len(sys.argv)}
    keep_names |= KEEP_MORE.get(sys.argv[1], set())
    # research (7.0): SELinux labels from the image's file_contexts as
    # squashfs xattrs; the images for the tile are made without
    labels_on = "--selinux-labels" in sys.argv
    # 4.0 is always lean since run 22:14 (home 58 s instead of 157 s, apps
    # open, swap not full at home); 2.2 since run 01:43 (the full image ran
    # out of swap after Calculator, 01:37; lean: all four apps, 34 of 57 MB
    # swap free at home); --lean is kept for trying it elsewhere
    lean = "--lean" in sys.argv or rel in ("2.2", "4.0", "4.2")	# 4.2 since 4 Dec, as 4.0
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
    check_case(meta, root)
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
    def dexpatch(base, cls_names, method, val):
        """make method (in the first of cls_names found) return val, in
        /system/framework/BASE.odex, or in the classes.dex of BASE.jar"""
        fw = os.path.join(sysdir, "framework")
        odex, jar = os.path.join(fw, base + ".odex"), os.path.join(fw, base + ".jar")
        tmp = None
        if os.path.exists(odex):
            target = odex
        else:
            tmp = target = os.path.join(work, "classes.dex")
            with zipfile.ZipFile(jar) as z:
                open(tmp, "wb").write(z.read("classes.dex"))
                items = [(i, z.read(i.filename)) for i in z.infolist()]
        done = [c for c in cls_names if subprocess.run(
            [sys.executable, os.path.join(here, "dexpatch.py"), target, c, method, str(val)],
            stdout=subprocess.DEVNULL).returncode == 0]
        if not done:
            sys.exit("dexpatch: no %s in %s" % (method, base))
        if tmp:
            # same entries, order and times (the same input gives the same image)
            with zipfile.ZipFile(jar, "w") as z:
                for i, data in items:
                    z.writestr(i, open(tmp, "rb").read() if i.filename == "classes.dex" else data)
            os.unlink(tmp)
        notes.append("%s: %s.%s() -> %s" % (base, done[0].strip("L;").replace("/", "."), method,
                                             "does nothing" if val == "void" else "true" if val else "false"))
    # 4.x: no GLES 2.0 here, so hwui must report "not available": with no GLES
    # 2.0 on the nano (software EGL is GLES 1.x only), apps that ask for
    # hardware drawing die in HardwareRenderer; every process draws in software
    if "4" <= rel < "5":
        dexpatch("framework", ["Landroid/view/GLES20Canvas;"], "isAvailable", 0)
    # Home: Android ignores Home until the lock screen's monitor believes the
    # device is set up (device_provisioned). It reads the flag once and then
    # waits to be told of a change; when SdkSetup writes it at the first start,
    # the settings provider raises sys.settings_secure_version (through init,
    # without waiting) and then tells the monitor, which can re-read its cached
    # 0 before the new number lands: Home then does nothing until the next start
    # (NanoEmu: 1.6 and 2.2 about 1 start in 6, 2.3 too, 5 Dec). Writing the
    # flag again later did not help: the provider skips a write of the value it
    # already has (SettingsCache), so nothing is told. Every start here is a
    # first start, so the monitor's answer is made "set up" outright.
    dexpatch("android.policy", ["Lcom/android/internal/policy/impl/KeyguardUpdateMonitor;",
                                "Lcom/android/internal/policy/impl/keyguard/KeyguardUpdateMonitor;"],
             "isDeviceProvisioned", 1)
    # No lock screen: with the device "set up" from the start, Android would
    # show its lock screen at boot (2.3 in NanoEmu, 5 Dec: the launcher never
    # came to the front), and if it ever goes to sleep (its screen-off
    # timeout; the screen is kept on, see nanostay in the stage-1 init) a
    # button would wake it into the lock screen: on the iPod 4.0 woke into one
    # that touch could not open (ninth test, 5 Dec). 4.x has a switch for it
    # (isLockScreenDisabled); 1.6-2.3 do not, so their doKeyguard() returns
    # at once.
    if "4" <= rel < "5":
        dexpatch("framework", ["Lcom/android/internal/widget/LockPatternUtils;"], "isLockScreenDisabled", 1)
    else:
        dexpatch("android.policy", ["Lcom/android/internal/policy/impl/KeyguardViewMediator;"], "doKeyguard", "void")
    for f, d in (("iPod_nano_buttons.kl", "usr/keylayout"), ("iPod_nano_touch_screen.idc", "usr/idc")):
        os.makedirs(os.path.join(sysdir, d), exist_ok=True)
        shutil.copy(os.path.join(here, "files", f), os.path.join(sysdir, d, f))
        notes.append("added /system/%s/%s" % (d, f))
    # Android's power code opens /sys/power/wake_lock, wake_unlock and state
    # (the Android kernel's wakelock interface). The nano's kernel has no
    # /sys/power (CONFIG_PM off), so the open fails, PowerManagerService never
    # marks the screen as on, and every real key or touch is taken as a
    # "wake the screen" event and dropped (2.3 run 19:20: menu, back and taps
    # did nothing; dumpsys power mLastScreenOnTime=0). The three paths are
    # pointed at /nano/powr/, three null devices (char 1 3) made below: wake
    # locks and "mem"/"on" requests go nowhere, as on a device that never
    # sleeps. Same length strings, nothing else in the libraries changes.
    pw = []
    for lib in ("libhardware_legacy.so", "libpower.so"):
        lp = os.path.join(sysdir, "lib", lib)
        if not os.path.exists(lp):
            continue
        b = open(lp, "rb").read()
        n = 0
        for f in (b"wake_lock", b"wake_unlock", b"state"):
            old, new = b"\0/sys/power/" + f + b"\0", b"\0/nano/powr/" + f + b"\0"
            n += b.count(old)
            b = b.replace(old, new)
        if n:
            open(lp, "wb").write(b)
            pw.append("%s (%d)" % (lib, n))
    if pw:
        os.makedirs(os.path.join(root, "nano", "powr"), exist_ok=True)
        notes.append("power: /sys/power/{wake_lock,wake_unlock,state} -> /nano/powr/ (null devices) in " + ", ".join(pw))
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
                # lean (4.0, 21:50): also no keyboard, no status
                # bar, no backup/search helpers, for memory at home.
                # SystemUI is kept on 4.x since 4 Dec: from 4.0 it also draws the
                # wallpaper (ImageWallpaper), and without it the launcher's
                # see-through window was drawn over old frames on the iPod
                # (doubled clock, repeated icons; in NanoEmu the menu stayed after
                # Back). With it: 15 of 15 in NanoEmu twice, home 51 s and 54 s,
                # no process killed, swap 2-4 of 56 MB free at home
                drop = drop or (lean and base == "SystemUI" and rel < "4")
                drop = drop or (lean and base in ("LatinIME", "ApplicationsProvider",
                                                  "SharedStorageBackup", "BackupRestoreConfirmation",
                                                  "MediaProvider", "DownloadProvider", "TelephonyProvider",
                                                  "UserDictionaryProvider", "Term"))
                # SdkSetup is kept in 1.6 too since 4 Dec. It had been left out of
                # 1.6 after "keys stopped working in 2 of 3 starts" (2 Dec, an
                # older kernel: before the binder wait, the LDRD fix and others)
                # and "no home screen in 3 of 3" (3 Dec, runs made while the Mac
                # slept: pmset shows clamshell sleep 19:58-22:57, which stalls the
                # emulator). With linux.bin c9c3ff4a and the Mac awake, 1.6 with
                # SdkSetup reached its home screen in 5 of 5 starts, keys and touch
                # working (Home in 4: the 5th was the race that setup-again.sh in
                # the stage-1 init deals with; NanoEmu, 4 Dec). Without it Home did nothing in 1.6
                # (also on the iPod, 4 Dec)
                # --keep NAME (repeatable, for trying things): keep that app whatever the rules say
                drop = drop and base not in keep_names
                if drop or (base not in KEEP_APPS and base not in keep_names
                            and not (rel in ("2.1", "2.2", "2.3") and base == "ContactsProvider" and not lean)):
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
    # 4.2 and up import /init.${ro.hardware}.rc for the storage setup; the
    # nano's kernel reports "Generic DT based system". Without
    # EXTERNAL_STORAGE, android.os.Debug's static init throws and zygote dies
    # (4.4; 4.2 too: "could not import file '/init.genericdtbasedsystem.rc'",
    # then the same NullPointerException, zygote every 5 s, NanoEmu 4 Dec).
    if rel >= "4.2":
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
        if rel >= "7":
            # 7.0 init reads /system/etc/init/*.rc (servicemanager, logd,
            # vold, surfaceflinger...) only after mount_all, which is dropped
            # here (7.0 run 21:17: only ueventd, healthd and the console ran)
            open(os.path.join(root, "init.genericdtbasedsystem.rc"), "a").write(
                "\nimport /system/etc/init\n")
        if rel >= "7":
            # 7.0 init sets ro.hardware "unknown" here and imports
            # /init.unknown.rc (run 21:17: "could not import file
            # '/init.unknown.rc'"), so the same file under that name too
            shutil.copy(os.path.join(root, "init.genericdtbasedsystem.rc"), os.path.join(root, "init.unknown.rc"))
            # research: init's own messages (service starts, exits, parse errors)
            # on the console; 7.0 prints nothing at its default level
            open(os.path.join(root, "init.unknown.rc"), "a").write("\non early-init\n    loglevel 7\n")
        notes.append("added /init.genericdtbasedsystem.rc (EXTERNAL_STORAGE)")
    # zram size for stage 1 (android.zram= on the command line wins): 4.x and up
    # fill 24 MB of swap before the launcher draws (4.0 run, 16:17); 2.3 and
    # 2.2 in the tile too (2.3 home 55 s with swap full; 2.2 at home: swap
    # 0 of 24 MB free, 3.4 MB available, run 20:05)
    open(os.path.join(root, "android.zram"), "w").write(("24" if rel < "2.2" else "56" if lean else "40") + "\n")
    sq = os.path.join(out, "android-%s.sqfs" % rel)
    if os.path.exists(sq):
        os.unlink(sq)
    pf = os.path.join(work, "pseudo.txt")
    nulls = ['"nano/powr/%s" c 666 1000 1000 1 3' % f for f in ("wake_lock", "wake_unlock", "state")] \
        if os.path.isdir(os.path.join(root, "nano", "powr")) else []
    xattr = ["-no-xattrs"]
    if labels_on:
        fc = os.path.join(root, "file_contexts.bin")
        if not os.path.exists(fc):
            sys.exit("--selinux-labels: no /file_contexts.bin in this image")
        labels = selinux_labels(root, meta, file_contexts_bin(fc))
        lab = ['"%s" x security.selinux=%s' % (k or "/", v) for k, v in sorted(labels.items())]
        nulls += lab
        xattr = ["-xattrs"]
        notes.append("SELinux labels for %d entries from /file_contexts.bin (squashfs xattrs)" % len(lab))
    pseudo(root, meta, pf, nulls)
    # fixed times, owners and modes from the image: the same file on Linux and macOS.
    # 16 KB blocks (was 64 KB): short of memory, Android reads its image again and
    # again, and each page it needs costs a whole block (NanoEmu, 2.3 at 62 MB:
    # 107 MB read and home in 32 s with 16 KB, 197 MB and 46 s with 64 KB)
    subprocess.run([tool("mksquashfs", ["/usr/local/bin", "/opt/homebrew/bin"]), root, sq,
                    "-comp", "lz4", "-b", "16384", "-noappend"] + xattr + ["-all-root",
                    "-pseudo-override", "-pf", pf, "-all-time", "1262304000", "-mkfs-time", "1262304000",
                    "-no-progress", "-quiet"], check=True)
    open(os.path.join(out, "android-%s.txt" % rel), "w").write("\n".join(notes) + "\n")
    shutil.rmtree(work)
    log("%s: %.1f MB" % (sq, os.path.getsize(sq) / 1e6))


main()
