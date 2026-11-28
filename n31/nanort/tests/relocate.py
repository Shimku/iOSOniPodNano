#!/usr/bin/env python3
"""Write a copy of a nanort bundle with its file table pointing at another
load address, as the iOS NanoApp does on an iPod (for testing in NanoEmu).
Usage: relocate.py IN OUT ADDR"""
import struct
import sys

src, dst, addr = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
b = bytearray(open(src, "rb").read())
magic, entry, bootargs, top, n = struct.unpack_from("<5I", b, 0x400)
assert magic == 0x544F4258 and addr % 4096 == 0
for i in range(n):
    d, off, copy, zero = struct.unpack_from("<4I", b, 0x414 + 16 * i)
    if d == 0x0BD00000 and b[off:off + 4] == b"NRFS":
        struct.pack_into("<2I", b, off + 8, addr, addr + len(b))
        break
else:
    sys.exit("no file table")
open(dst, "wb").write(b)
print(f"{dst}: table points at {addr:#010x}-{addr + len(b):#010x}")
