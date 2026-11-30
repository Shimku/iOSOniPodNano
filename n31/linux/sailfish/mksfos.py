#!/usr/bin/env python3
"""Make the Sailfish (Nemo) image for the iPod nano: sailfish.sqfs.

  mksfos.py OUTDIR [--dl DIR] [--nemo nemo-nano.tar.xz] [--lock debs.lock]

Everything in the image comes from two places:
- Debian trixie armhf packages (built for ARMv7 + VFPv3-D16, no NEON, which
  the nano's Cortex-A5 runs), listed with their SHA-256 in debs.lock,
  downloaded from deb.debian.org (or snapshot.debian.org) and checked.
- nemo-nano.tar.xz: lipstick (Nemo Mobile, LGPL-2.1), Sailfish's open
  libraries (mlite, libmce-qt, nemo-keepalive, libresource(qt), libngf-qt,
  nemo-qml-plugin-dbus/devicelock, libusb-moded-qt, timed-qt5, libiodata,
  libiphb), the nano home screen and app runner, Qt's demo apps
  (calqlatr, clocks, samegame, BSD) and /init. Built from source
  (sailfish/build-nemo.sh); its SHA-256 is in nemo-nano.sha256.
No Jolla software is in the image (Jolla's closed parts, and its armv7hl
packages, which need NEON, are not used).

The .deb contents are not unpacked to disk: one tar stream is made in
memory (sorted, owner root, fixed times) and fed to mksquashfs -tar, so
the image is the same file on Linux and macOS (no case-folding problems).
Needs: python3 (3.9+), curl, mksquashfs 4.6 with lz4 (and xz support in
python's lzma for the .debs).
"""
import hashlib, io, lzma, os, subprocess, sys, tarfile, gzip

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else os.getcwd()
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
DL = os.path.abspath(opt("--dl", os.path.join(OUT, "dl")))
NEMO = os.path.abspath(opt("--nemo", os.path.join(HERE, "nemo-nano.tar.xz")))
LOCK = os.path.abspath(opt("--lock", os.path.join(HERE, "debs.lock")))
MIRRORS = ["https://deb.debian.org/debian/"]
SNAP = "https://snapshot.debian.org/archive/debian/%s/"
MTIME = 1262304000

# what the nano does not need from the packages (big, or only for package management)
DROP_PREFIX = ("usr/share/doc/", "usr/share/man/", "usr/share/info/", "usr/share/locale/",
               "usr/share/lintian/", "usr/share/bug/", "usr/share/zoneinfo/", "usr/share/i18n/",
               "usr/share/libwacom/", "usr/share/X11/locale/", "usr/share/bash-completion/",
               "usr/lib/arm-linux-gnueabihf/dri/", "usr/share/gitweb/", "usr/share/zsh/",
               "usr/share/fish/", "usr/share/perl5/", "usr/share/doc-base/", "usr/share/menu/",
               "var/lib/dpkg/", "var/cache/", "var/log/", "etc/apt/", "usr/share/common-licenses/",
               "usr/lib/arm-linux-gnueabihf/perl-base/", "usr/share/mime/")
DROP_SUBSTR = ("/libLLVM", "/libgallium", "/libz3.so", "/libvulkan_", "/gconv/")
KEEP = ("usr/lib/arm-linux-gnueabihf/gconv/gconv-modules", "usr/lib/arm-linux-gnueabihf/gconv/UTF-16.so",
        "usr/lib/arm-linux-gnueabihf/gconv/UTF-32.so", "usr/lib/arm-linux-gnueabihf/gconv/UTF-7.so")


def log(m):
    print("mksfos: " + m, flush=True)


def fetch(name, path, sha, size, snap):
    os.makedirs(DL, exist_ok=True)
    f = os.path.join(DL, os.path.basename(path))
    if os.path.exists(f) and hashlib.sha256(open(f, "rb").read()).hexdigest() == sha:
        return f
    for base in MIRRORS + [SNAP % snap]:
        r = subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", f + ".part", base + path])
        if r.returncode == 0 and hashlib.sha256(open(f + ".part", "rb").read()).hexdigest() == sha:
            os.rename(f + ".part", f)
            return f
    sys.exit("STOPPED: could not download %s with the listed SHA-256 (%s)" % (name, path))


def deb_data(f):
    """the data.tar member of a .deb (ar archive), as a tarfile"""
    b = open(f, "rb").read()
    assert b[:8] == b"!<arch>\n", f
    o = 8
    while o < len(b):
        name = b[o:o + 16].decode().strip().rstrip("/")
        size = int(b[o + 48:o + 58].decode().strip())
        data = b[o + 60:o + 60 + size]
        o += 60 + size + (size & 1)
        if name.startswith("data.tar"):
            if name.endswith(".xz"):
                data = lzma.decompress(data)
            elif name.endswith(".gz"):
                data = gzip.decompress(data)
            elif name.endswith(".zst"):
                data = subprocess.run(["zstd", "-dc"], input=data, capture_output=True, check=True).stdout
            return tarfile.open(fileobj=io.BytesIO(data))
    sys.exit("STOPPED: no data.tar in " + f)


def keep(p):
    if p in KEEP or (p.startswith("usr/share/doc/") and p.endswith("/copyright")):
        return True     # every package's licence and copyright file stays
    return not (p.startswith(DROP_PREFIX) or any(s in "/" + p for s in DROP_SUBSTR))


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = [l.split() for l in open(LOCK) if l.strip() and not l.startswith("#")]
    snap = [l for l in open(LOCK) if l.startswith("# snapshot ")][0].split()[2]
    entries = {}            # path -> (TarInfo, bytes or None)

    def add(ti, data):
        p = ti.name.lstrip("./").rstrip("/")
        if not p or not keep(p):
            return
        ti = tarfile.TarInfo(p)
        entries[p] = (ti, data)
        return ti

    for name, ver, arch, sha, size, path in lines:
        f = fetch(name, path, sha, int(size), snap)
        t = deb_data(f)
        links = []
        for m in t.getmembers():
            p = m.name.lstrip("./").rstrip("/")
            if not p or not keep(p):
                continue
            ti = tarfile.TarInfo(p)
            ti.mode = m.mode & 0o7777
            if m.isdir():
                ti.type = tarfile.DIRTYPE
                entries.setdefault(p, (ti, None))
                continue
            if m.issym():
                ti.type, ti.linkname = tarfile.SYMTYPE, m.linkname
                entries[p] = (ti, None)
            elif m.islnk():
                links.append((ti, m.linkname.lstrip("./")))
            elif m.isfile():
                entries[p] = (ti, t.extractfile(m).read())
        for ti, target in links:      # hard links -> plain copies (squashfs keeps one copy)
            if target in entries and entries[target][1] is not None:
                entries[ti.name] = (ti, entries[target][1])
    log("%d packages, %d entries" % (len(lines), len(entries)))

    # the nemo part (built from source), on top
    if not os.path.exists(NEMO):
        sys.exit("STOPPED: no " + NEMO)
    want = open(os.path.join(HERE, "nemo-nano.sha256")).read().split()[0] if os.path.exists(os.path.join(HERE, "nemo-nano.sha256")) else None
    got = hashlib.sha256(open(NEMO, "rb").read()).hexdigest()
    if want and want != got:
        sys.exit("STOPPED: %s has SHA-256 %s, nemo-nano.sha256 says %s" % (NEMO, got, want))
    t = tarfile.open(NEMO)
    for m in t.getmembers():
        p = m.name.lstrip("./").rstrip("/")
        if not p:
            continue
        ti = tarfile.TarInfo(p)
        ti.mode = m.mode & 0o7777
        if m.isdir():
            ti.type = tarfile.DIRTYPE
            entries.setdefault(p, (ti, None))
        elif m.issym():
            ti.type, ti.linkname = tarfile.SYMTYPE, m.linkname
            entries[p] = (ti, None)
        elif m.isfile():
            entries[p] = (ti, t.extractfile(m).read())
    # parents of everything
    for p in list(entries):
        d = os.path.dirname(p)
        while d and d not in entries:
            ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o755
            entries[d] = (ti, None)
            d = os.path.dirname(d)
    # the Debian merged-/usr links (base-files makes them in its postinst-free
    # form already on trixie; made here if missing)
    for l, tgt in (("bin", "usr/bin"), ("sbin", "usr/sbin"), ("lib", "usr/lib")):
        if l not in entries:
            ti = tarfile.TarInfo(l); ti.type = tarfile.SYMTYPE; ti.linkname = tgt
            entries[l] = (ti, None)
    for d in ("proc", "sys", "dev", "run", "tmp", "root", "mnt", "var/lib/dbus", "var/tmp"):
        if d not in entries:
            ti = tarfile.TarInfo(d); ti.type = tarfile.DIRTYPE; ti.mode = 0o1777 if d.endswith("tmp") else 0o755
            entries[d] = (ti, None)

    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.GNU_FORMAT) as out:
        for p in sorted(entries):
            ti, data = entries[p]
            ti.uid = ti.gid = 0
            ti.uname = ti.gname = ""
            ti.mtime = MTIME
            if data is not None:
                ti.type = tarfile.REGTYPE
                ti.size = len(data)
                out.addfile(ti, io.BytesIO(data))
            else:
                ti.size = 0
                out.addfile(ti)
    tb = buf.getvalue()
    log("tar stream %.1f MB, SHA-256 %s" % (len(tb) / 1e6, hashlib.sha256(tb).hexdigest()))
    sq = os.path.join(OUT, "sailfish.sqfs")
    if os.path.exists(sq):
        os.unlink(sq)
    mk = os.environ.get("MKSQUASHFS", "mksquashfs")
    subprocess.run([mk, "-", sq, "-tar", "-comp", "lz4", "-b", "65536", "-noappend", "-no-xattrs",
                    "-all-root", "-all-time", str(MTIME), "-mkfs-time", str(MTIME),
                    "-no-progress", "-quiet"], input=tb, check=True)
    log("%s: %.1f MB, SHA-256 %s" % (sq, os.path.getsize(sq) / 1e6,
                                     hashlib.sha256(open(sq, "rb").read()).hexdigest()))


main()
