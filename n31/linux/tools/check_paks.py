#!/usr/bin/env python3
"""Checks the LibreQuake pak files taken out of the release zip (already
checked by sha256) against the sizes and CRC-32 that quake checks on the
iPod (the -DLQ_PAK*_SIZE/CRC values from quake/quake.mk), and that they hold
the files the game needs."""
import re, struct, sys, zlib
d = sys.argv[1]
defs = dict(re.match(r"-D(\w+)=(\w+?)u?$", a).groups() for a in sys.argv[2:])
names = set()
for n in (0, 1):
    name = "pak%d.pak" % n
    data = open("%s/%s" % (d, name), "rb").read()
    size, crc = int(defs["LQ_PAK%d_SIZE" % n], 0), int(defs["LQ_PAK%d_CRC" % n], 0)
    if len(data) != size or zlib.crc32(data) != crc:
        sys.exit("librequake: %s does not match" % name)
    assert data[:4] == b"PACK"
    off, ln = struct.unpack("<ii", data[4:12])
    names |= {data[i:i + 56].split(b"\0")[0].decode() for i in range(off, off + ln, 64)}
for need in ("gfx.wad", "progs.dat", "maps/start.bsp", "demo1.dem"):
    if need not in names:
        sys.exit("librequake: %s missing" % need)
print("librequake: pak0.pak and pak1.pak match (%d files)" % len(names))
