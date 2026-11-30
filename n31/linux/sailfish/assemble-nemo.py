#!/usr/bin/env python3
"""Make nemo-nano.tar.xz: the part of the Sailfish (Nemo) image that is
built from source (everything else is Debian packages, see mksfos.py).

  assemble-nemo.py STAGE QTDOC OUT.tar.xz

STAGE: the install root of build-nemo.sh (lipstick, Sailfish's open
libraries, nano-home, nano-qmlrun); QTDOC: a qtdoc checkout at
v5.15.15-lts-lgpl (the calqlatr, clocks and samegame demos, BSD). The
files next to this script (rootfs/, home/apps/) go in as well. The tar is
sorted with fixed owners and times, so the same inputs give the same file.
"""
import io, lzma, os, subprocess, sys, tarfile

STAGE, QTDOC, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
HERE = os.path.dirname(os.path.abspath(__file__))
STRIP = os.environ.get("STRIP", "arm-none-eabi-strip")
MTIME = 1262304000
ML = "usr/lib/arm-linux-gnueabihf"
entries = {}


def put(path, data=None, mode=0o644, link=None):
    entries[path] = (data, mode, link)


def elf(b):
    return b[:4] == b"\x7fELF"


def strip(b):
    import tempfile
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(b)
    subprocess.run([STRIP, "--strip-unneeded", f.name], check=True)
    out = open(f.name, "rb").read()
    os.unlink(f.name)
    return out


def from_stage(rel):
    p = os.path.join(STAGE, rel)
    if os.path.islink(p):
        put(rel, link=os.readlink(p))
    elif os.path.isfile(p):
        b = open(p, "rb").read()
        put(rel, strip(b) if elf(b) else b, 0o755 if (os.stat(p).st_mode & 0o111) else 0o644)


# from the build: libraries, QML plugins, the two programs, lipstick's data
for dp, dn, fn in os.walk(STAGE):
    for n in fn + [d for d in dn if os.path.islink(os.path.join(dp, d))]:
        rel = os.path.relpath(os.path.join(dp, n), STAGE)
        keep = ((rel.startswith(ML + "/lib") or rel.startswith("usr/lib/lib")) and ".so" in n and "tests" not in rel) \
            or rel.startswith(ML + "/qt5/qml/") \
            or rel in ("usr/bin/nano-home", "usr/bin/nano-qmlrun") \
            or rel.startswith("usr/share/lipstick/") \
            or rel.startswith("etc/dbus-1/system.d/")
        if keep and not rel.endswith((".a", ".la", ".prl", ".pc")):
            from_stage(rel)

# the image's own files
R = os.path.join(HERE, "rootfs")
put("init", open(os.path.join(R, "init"), "rb").read(), 0o755)
put("etc/nano-sailfish.conf", open(os.path.join(R, "nano-sailfish.conf"), "rb").read())
put("etc/passwd", open(os.path.join(R, "passwd"), "rb").read())
put("etc/group", open(os.path.join(R, "group"), "rb").read())
put("etc/hostname", b"nano\n")
# made by package scripts on a normal Debian system, which do not run here
put("usr/bin/sh", link="dash")
put("android.zram", b"24\n")          # stage 1 reads this: zram swap size in MB
for n in sorted(os.listdir(os.path.join(R, "applications"))):
    put("usr/share/applications/" + n, open(os.path.join(R, "applications", n), "rb").read())
for n in sorted(os.listdir(os.path.join(HERE, "home/qml"))):
    put("usr/share/nano-home/qml/" + n, open(os.path.join(HERE, "home/qml", n), "rb").read())
put("etc/dbus-1/system.d/nano.conf", open(os.path.join(R, "dbus-nano.conf"), "rb").read())
put("usr/share/nano-apps/about/about.qml", open(os.path.join(HERE, "home/apps/about/about.qml"), "rb").read())
# Qt's demos (BSD): the QML and content files, not the C++ launchers or docs
for demo in ("calqlatr", "clocks", "samegame"):
    base = os.path.join(QTDOC, "examples/demos", demo)
    for dp, dn, fn in os.walk(base):
        dn[:] = [d for d in dn if d != "doc"]
        for n in fn:
            if n.endswith((".qml", ".js", ".png", ".jpg", ".svg", ".ttf")) or n == "qmldir":
                rel = os.path.relpath(os.path.join(dp, n), base)
                put("usr/share/nano-apps/%s/%s" % (demo, rel), open(os.path.join(dp, n), "rb").read())
put("usr/share/nano-apps/LICENSE-qt-demos.txt",
    b"calqlatr, clocks, samegame: Qt 5.15.15 demos (qtdoc v5.15.15-lts-lgpl),\n"
    b"Copyright (C) The Qt Company Ltd., BSD licence (see the header of each .qml file).\n")

# directories
for p in list(entries):
    d = os.path.dirname(p)
    while d and d not in entries:
        entries[d] = (None, 0o755, "DIR")
        d = os.path.dirname(d)

buf = io.BytesIO()
with tarfile.open(fileobj=buf, mode="w", format=tarfile.GNU_FORMAT) as t:
    for p in sorted(entries):
        data, mode, link = entries[p]
        ti = tarfile.TarInfo(p)
        ti.mtime, ti.uid, ti.gid, ti.mode = MTIME, 0, 0, mode
        if link == "DIR":
            ti.type = tarfile.DIRTYPE
            t.addfile(ti)
        elif link:
            ti.type, ti.linkname, ti.mode = tarfile.SYMTYPE, link, 0o777
            t.addfile(ti)
        else:
            ti.size = len(data)
            t.addfile(ti, io.BytesIO(data))
open(OUT, "wb").write(lzma.compress(buf.getvalue(), preset=9))
print("assemble-nemo: %d entries, %s %.1f MB" % (len(entries), OUT, os.path.getsize(OUT) / 1e6))
