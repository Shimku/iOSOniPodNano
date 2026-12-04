#!/usr/bin/env python3
"""mksfreal.py: make the Sailfish OS 1.1.6.27 image for the iPod nano 7G (sfos-real-extra).

  python3 mksfreal.py CACHE_DIR OUT.sqfs

Jolla's Sailfish OS 1.1.6.27 packages (armv7hl, the last release built without NEON)
are downloaded from Jolla's public repository, releases.jolla.com, on this computer,
each one checked against the SHA-256 in rpms.lock. They are never part of this kit:
many of them (Silica, the Jolla home screen, Jolla's apps) are Jolla's closed software.
The image also gets sfreal-nano.tar.xz from this kit (our own parts and the open
zlib/libpng rebuilt without NEON). Files are put in one sorted tar stream with fixed
owner and times and fed to mksquashfs -tar, so the same inputs give the same image.

Needs: python3 (3.8+, with lzma), curl, mksquashfs 4.6 with lz4.
"""
import hashlib, io, lzma, gzip, os, struct, subprocess, sys, tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
MTIME = 1420070400   # 2015-01-01, fixed

def log(m):
    print("mksfreal: " + m, flush=True)

def fetch(url, sha, size, cache):
    path = os.path.join(cache, os.path.basename(url))
    for attempt in (1, 2):
        if not os.path.exists(path) or os.path.getsize(path) != size:
            subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", path + ".part", url], check=True)
            os.replace(path + ".part", path)
        h = hashlib.sha256(open(path, "rb").read()).hexdigest()
        if h == sha:
            return path
        log("checksum differs for %s, downloading again" % os.path.basename(url))
        os.unlink(path)
    sys.exit("mksfreal: %s does not match rpms.lock; stopping" % url)

def rpm_payload(path):
    b = open(path, "rb").read()
    def hdr(o):
        assert b[o:o + 3] == b"\x8e\xad\xe8", path
        n, s = struct.unpack(">II", b[o + 8:o + 16])
        return o + 16 + n * 16 + s
    o = hdr(96); o = (o + 7) & ~7; o = hdr(o)
    p = b[o:]
    if p[:6] == b"\xfd7zXZ\x00":
        return lzma.decompress(p)
    if p[:2] == b"\x1f\x8b":
        return gzip.decompress(p)
    return lzma.decompress(p, format=lzma.FORMAT_ALONE)

def cpio_entries(d):
    """newc cpio: yields (name, mode, data, nlink, ino). Hard links: data on the last one."""
    o = 0
    while True:
        h = d[o:o + 110]
        assert h[:6] in (b"070701", b"070702"), "bad cpio"
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        ino, mode, nlink, fsize, nsize = f[0], f[1], f[4], f[6], f[11]
        name = d[o + 110:o + 110 + nsize - 1].decode()
        o = (o + 110 + nsize + 3) & ~3
        data = d[o:o + fsize]
        o = (o + fsize + 3) & ~3
        if name == "TRAILER!!!":
            return
        yield name, mode, data, nlink, ino

DROP_DIRS = ("usr/src/", "usr/lib/debug/", "usr/include/", "usr/share/doc/", "usr/share/man/", "usr/share/info/",
             "usr/share/locale/", "usr/share/sounds/", "usr/share/gtk-doc/", "usr/share/ringtones/", "var/cache/", "var/lib/rpm/")
KEEP_SERVICES = ("dconf", "settings", "NonGraphic")

# Byte patches to open (MIT, LGPL) files, each checked: the file's SHA-256
# before, then for each patch the old bytes found exactly once and the new
# bytes the same length. egl_gallium.so (mesa-llvmpipe 9.2.5, MIT) carries
# LLVM 3.3 (University of Illinois/NCSA), built with assertions on:
# - its ARM triple parser gives a plain armv7 target
#   "+v7,+neon,+db,+t2dsp,+t2xtpk": llvmpipe's generated code then uses NEON
#   and d16-d31, which the iPod's Cortex-A5 (VFPv4-D16, no NEON) does not
#   have, and lipstick died of SIGILL (NanoEmu, neon=off,vfp-d32=off, 3 Dec).
#   The patch gives LLVM what the CPU has: v7, VFP3/VFP4, 16 D registers.
# - then opening Settings stopped LLVM at LegalizeTypes.cpp:618, the
#   assertion "Mapped to new node!" in DAGTypeLegalizer::RemapValue, and
#   lipstick restarted (NanoEmu, 3 Dec). LLVM 3.4 deleted that assertion
#   ("it is possible to have N.getNode()->getNodeId() == NewNode at this
#   point because it is possible for a node to be put in the map before
#   being processed"). The patch turns its one branch, "beq" to the
#   __assert_fail block after "cmn r3, #1" (NodeId == NewNode) at
#   +0x6dbd14, into a NOP: RemapValue then does what LLVM 3.4's does.
PATCHES = {
    "usr/lib/egl/egl_gallium.so": (
        "4d4f76325dd1ed5beaf0da360baa935d125718c6fc29420d92d368b844b40ed7", [
            ("LLVM's armv7 features without NEON, 16 D registers",
             b"+v7,+neon,+db,+t2dsp,+t2xtpk\x00", b"+v7,+vfp3,+vfp4,+d16,+t2xtpk\x00"),
            ("LLVM 3.3's RemapValue assertion gone, as in LLVM 3.4",
             # stm r6, {r0, r1}; cmn r3, #1; beq +0x30 (-> nop); add sp, sp, #24
             bytes.fromhex("030086e8" "010073e3" "0c00000a" "18d08de2"),
             bytes.fromhex("030086e8" "010073e3" "00f020e3" "18d08de2")),
        ]),
}


def patched(p, data):
    if p not in PATCHES:
        return data
    want, patches = PATCHES[p]
    if hashlib.sha256(data).hexdigest() != want:
        sys.exit("mksfreal: %s is not the file the patches were made for" % p)
    for what, old, new in patches:
        assert len(old) == len(new)
        if data.count(old) != 1:
            sys.exit("mksfreal: %s: the bytes for \"%s\" are not there exactly once" % (p, what))
        data = data.replace(old, new)
        log("patched %s: %s" % (p, what))
    return data

def place(name):
    """Where a file goes in the image, or None to leave it out (same rules as the emulator tests)."""
    n = name.lstrip("./")
    if not n:
        return None
    for d in DROP_DIRS:
        if (n + "/").startswith(d):
            return None
    if n.startswith("usr/lib/locale/locale-archive") or n.endswith(".a") or n.endswith(".la"):
        return None
    # no daemon is started by D-Bus activation unless the nano needs it
    if n.startswith("usr/share/dbus-1/system-services/") and n != "usr/share/dbus-1/system-services":
        return ".disabled-dbus/" + os.path.basename(n)
    if n.startswith("usr/share/dbus-1/services/") and not any(k in os.path.basename(n) for k in KEEP_SERVICES):
        return ".disabled-dbus/" + os.path.basename(n)
    return n

def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    cache, out = sys.argv[1], os.path.abspath(sys.argv[2])
    os.makedirs(cache, exist_ok=True)
    lock = [l.split() for l in open(os.path.join(HERE, "rpms.lock")) if l.strip() and not l.startswith("#")]
    files = {}        # path -> (TarInfo, data)
    total = 0
    for i, (name, ver, url, sha, size, lic) in enumerate(lock):
        assert sha.startswith("sha256:")
        path = fetch(url, sha[7:], int(size), cache)
        total += int(size)
        if i % 25 == 0:
            log("%d/%d packages (%s)" % (i + 1, len(lock), name))
        links = {}
        for fn, mode, data, nlink, ino in cpio_entries(rpm_payload(path)):
            p = place(fn)
            if p is None:
                continue
            ti = tarfile.TarInfo(p)
            ti.mode = mode & 0o7777; ti.uid = ti.gid = 0; ti.uname = ti.gname = "root"; ti.mtime = MTIME
            kind = mode & 0o170000
            if kind == 0o040000:
                ti.type = tarfile.DIRTYPE; data = b""
            elif kind == 0o120000:
                ti.type = tarfile.SYMTYPE; ti.linkname = data.decode(); data = b""
            elif kind == 0o100000:
                ti.type = tarfile.REGTYPE
                if nlink > 1:
                    links.setdefault(ino, []).append(p)
                    if not data:
                        continue
            else:
                continue          # device nodes etc: /dev is devtmpfs at run time
            files[p] = (ti, patched(p, data) if kind == 0o100000 else data)
        for ino, paths in links.items():   # hard links become plain copies
            src = next((q for q in paths if files.get(q) and files[q][1]), None)
            for q in paths:
                if src and q not in files:
                    ti = tarfile.TarInfo(q); ti.mode = files[src][0].mode; ti.mtime = MTIME
                    files[q] = (ti, files[src][1])
    log("%d packages, %.1f MB downloaded, %d files kept" % (len(lock), total / 1e6, len(files)))
    # our parts (init, D-Bus policy, touch fix, invoker, wallpaper, rebuilt zlib/libpng)
    with tarfile.open(os.path.join(HERE, "sfreal-nano.tar.xz")) as t:
        for m in t.getmembers():
            p = m.name.lstrip("./")
            if not p:
                continue
            data = t.extractfile(m).read() if m.isfile() else b""
            m.name = p; m.uid = m.gid = 0; m.uname = m.gname = "root"; m.mtime = MTIME
            files[p] = (m, data)
    # users and groups the daemons need (no package scripts run)
    def append(p, lines):
        ti, data = files[p]; text = data.decode()
        for l in lines:
            if not any(x.split(":")[0] == l.split(":")[0] for x in text.splitlines()):
                text += l + "\n"
        files[p] = (ti, text.encode())
    append("etc/passwd", ["dbus:x:81:81:dbus:/:/sbin/nologin", "radio:x:1001:1001:radio:/:/sbin/nologin",
                          "nemo:x:100000:100000:nemo:/home/nemo:/bin/sh"])
    append("etc/group", ["dbus:x:81:", "radio:x:1001:", "system:x:1000:", "privileged:x:999:", "input:x:998:",
                         "graphics:x:997:", "sailfish-system:x:996:", "timed:x:995:", "mce:x:994:"])
    # a file under a directory that another package made a symlink (etc/ssl/certs): put it where the link points
    def resolve(p):
        for _ in range(20):
            parts = p.split("/"); changed = False
            for i in range(1, len(parts)):
                q = "/".join(parts[:i])
                e = files.get(q)
                if e and e[0].type == tarfile.SYMTYPE:
                    t = e[0].linkname
                    base = t.lstrip("/") if t.startswith("/") else os.path.normpath(os.path.join(os.path.dirname(q), t))
                    p = "/".join([base] + parts[i:]); changed = True
                    break
            if not changed:
                return p
        return p
    for p in sorted(files):
        r = resolve(p)
        if r != p:
            ti, data = files.pop(p)
            if r not in files:
                ti.name = r; files[r] = (ti, data)
    # parent directories
    for p in list(files):
        d = os.path.dirname(p)
        while d and d not in files:
            ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o755; ti.mtime = MTIME
            files[d] = (ti, b""); d = os.path.dirname(d)
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.GNU_FORMAT) as t:
        for p in sorted(files):
            ti, data = files[p]
            ti.size = len(data) if ti.type in (tarfile.REGTYPE, tarfile.AREGTYPE) else 0
            t.addfile(ti, io.BytesIO(data) if ti.size else None)
    log("tar stream %.1f MB; making the squashfs image" % (buf.tell() / 1e6))
    if os.path.exists(out):
        os.unlink(out)
    mk = os.environ.get("MKSQUASHFS", "mksquashfs")
    subprocess.run([mk, "-", out, "-tar", "-comp", "lz4", "-b", "65536", "-all-root", "-noappend", "-quiet",
                    "-mkfs-time", str(MTIME), "-all-time", str(MTIME)], input=buf.getvalue(), check=True)
    h = hashlib.sha256(open(out, "rb").read()).hexdigest()
    log("%s: %.1f MB, SHA-256 %s" % (out, os.path.getsize(out) / 1e6, h))

if __name__ == "__main__":
    main()
