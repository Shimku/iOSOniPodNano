#!/usr/bin/env python3
"""Checks the Freedoom WADs taken out of the release zip (already checked by
sha256) against the sizes and CRC-32 that doom checks on the iPod."""
import sys, zlib
d = sys.argv[1]
for name, size, crc in (("freedoom1.wad", 28795076, 0x5b55e156),
                        ("freedoom2.wad", 28787748, 0x68a76eb5)):
    data = open("%s/%s" % (d, name), "rb").read()
    if len(data) != size or zlib.crc32(data) != crc:
        sys.exit("freedoom: %s does not match" % name)
print("freedoom: freedoom1.wad and freedoom2.wad match")
