#!/usr/bin/env python3
"""Cut a nanort bundle into two pieces the way the iOS NanoApp loads a big
bundle when no single free block fits (for testing in NanoEmu): the head
(HEAD bytes, a 4 KiB multiple) goes to ADDR, the rest to REST. The file
table points at ADDR and its ".nanort-split" entry says where the rest is.
Usage: split.py IN HEAD_OUT REST_OUT ADDR HEAD REST
Boot with two NanoEmu loaders: HEAD_OUT at ADDR, REST_OUT at REST."""
import struct
import sys

src, hout, rout = sys.argv[1:4]
addr, head, rest = (int(v, 0) for v in sys.argv[4:7])
b = bytearray(open(src, "rb").read())
magic, entry, bootargs, top, n = struct.unpack_from("<5I", b, 0x400)
assert magic == 0x544F4258 and addr % 4096 == 0 and head % 4096 == 0 and rest % 4096 == 0
assert 0 < head < len(b)
for i in range(n):
    d, off, copy, zero = struct.unpack_from("<4I", b, 0x414 + 16 * i)
    if d == 0x0BD00000 and b[off:off + 4] == b"NRFS":
        assert off + copy <= head, "the head must hold everything the stub copies"
        struct.pack_into("<2I", b, off + 8, addr, addr + len(b))
        count = struct.unpack_from("<I", b, off + 4)[0]
        e = off + 32 + 64 * (count - 1)
        assert b[e:e + 14] == b".nanort-split\0", "bundle has no .nanort-split entry"
        struct.pack_into("<2I", b, e + 56, head, rest)
        break
else:
    sys.exit("no file table")
open(hout, "wb").write(b[:head])
open(rout, "wb").write(b[head:])
print(f"head {head} bytes at {addr:#010x}, rest {len(b) - head} bytes at {rest:#010x}, "
      f"joined at {addr + head:#010x}-{addr + len(b):#010x}")
