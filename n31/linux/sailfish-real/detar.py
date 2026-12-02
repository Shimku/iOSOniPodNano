#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""detar.py DIR > OUT.tar: a tar of DIR that is the same on every computer:
names sorted ("./" first, as tar -C DIR -cf - . gives), owner and group 0
(root), every time 2015-01-01 (1420070400), modes as on disk, symlinks
kept. For sfreal-nano.tar.xz (kit/make-sfos-real-extra.sh) on a Mac or
Linux without GNU tar's --sort=name."""
import os, sys, tarfile

MTIME = 1420070400
root = sys.argv[1]
names = ["."]
for dp, dn, fn in os.walk(root):
    for n in dn + fn:
        names.append("./" + os.path.relpath(os.path.join(dp, n), root))
out = tarfile.open(fileobj=sys.stdout.buffer, mode="w|", format=tarfile.GNU_FORMAT)
for name in sorted(names, key=lambda n: n.encode()):
    p = os.path.join(root, name)
    ti = out.gettarinfo(p, arcname=name)
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = "root"
    ti.mtime = MTIME
    if ti.isreg():
        with open(p, "rb") as f:
            out.addfile(ti, f)
    else:
        out.addfile(ti)
out.close()
