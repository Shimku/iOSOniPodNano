#!/usr/bin/env python3
"""Pack zImage + device tree into an XBOT bundle for the xboot handoff.

Same stub and header as n31/xboot/pack_bundle.py and nanort's pack.py, so it
starts the same way: NanoEmu loads it at --base (0x0a000000 here), the stub
copies the regions and jumps to the shim, which starts Linux.

Regions copied by the stub:
  shim + zImage -> 0x09000000 (shim first, zImage at +0x1000)
  device tree   -> 0x09f00000
  file table    -> 0x0bd00000 ("NRFS", as for nanort: no files, the CRC-32 of
                   the bundle except the table, and the ".nanort-split" entry),
                   then the 96-byte boot slot ("N7BOOT:" and zeros)
Linux unpacks itself to 0x08008000 and uses 0x08000000-0x0bdfffff.

The boot slot is how the Linux, Android and Sailfish Home tiles (NanoApps
apps/ios, BOOT_TARGET) say what to start, in memory and not in a file on the
iPod: the iOS app writes "N7BOOT:<os> [image]" into it after its CRC check
(the table is outside the CRC), and shim.c copies it into the device tree's
/chosen/nano7,boot slot, where Linux's PID 1 reads it.

Usage: pack_linux.py SHIM.bin zImage DTB OUT.bin [--base ADDR]
"""
import argparse
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "xboot"))
import pack_bundle  # noqa: E402

LOAD_PA = 0x09000000
ZIMAGE_OFF = 0x1000
DTB_PA = 0x09F00000
NRFS_PA = 0x0BD00000
TTB_PA = 0x0BDFC000          # the stub clears 16 KiB here before the jump
LIMIT_PA = 0x0BD00000
NRFS_MAGIC = 0x5346524E
SPLIT_NAME = b".nanort-split"
BOOT_TAG = b"N7BOOT:"        # boot slot: tag, then what to start, NUL-padded
BOOT_SLOT = 96               # bytes, tag included (shim.c, nano7.dts, ios.c)


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("shim")
    ap.add_argument("zimage")
    ap.add_argument("dtb")
    ap.add_argument("out")
    ap.add_argument("--base", type=lambda v: int(v, 0), default=0x0A000000)
    a = ap.parse_args()

    shim = open(a.shim, "rb").read()
    assert len(shim) <= ZIMAGE_OFF
    image = shim + b"\0" * (ZIMAGE_OFF - len(shim)) + open(a.zimage, "rb").read()
    image += b"\0" * (align(len(image), 16) - len(image))
    if LOAD_PA + len(image) > DTB_PA:
        raise SystemExit("zImage too big for the space below the device tree")
    dtb = open(a.dtb, "rb").read()
    dtb += b"\0" * (align(len(dtb), 16) - len(dtb))

    tmp = a.out + ".stub.bin"
    stub = pack_bundle.compile_stub(os.path.join(HERE, "..", "xboot", "stub.S"), tmp)
    os.remove(tmp)
    nregions = 3
    out = bytearray(align(pack_bundle.STUB_AREA + 20 + 16 * nregions, 16))
    out[0:len(stub)] = stub

    def put(blob, al=16):
        nonlocal out
        out += b"\0" * (align(len(out), al) - len(out))
        off = len(out)
        out += blob
        return off

    img_off = put(image)
    dtb_off = put(dtb)
    dir_size = 32 + 64 + BOOT_SLOT
    dir_off = put(b"\0" * dir_size)
    out += b"\0" * (align(len(out), 4096) - len(out))
    base = a.base
    end = base + len(out)
    if base & 0xFFF or end > LIMIT_PA:
        raise SystemExit(f"bad base 0x{base:08x} (bundle ends 0x{end:08x})")
    for dst, n in ((LOAD_PA, len(image)), (DTB_PA, len(dtb))):
        if dst < end and base < dst + n:
            raise SystemExit(f"bundle at 0x{base:08x} overlaps the region at 0x{dst:08x}")

    regions = [(LOAD_PA, img_off, len(image), 0),
               (DTB_PA, dtb_off, len(dtb), 0),
               (NRFS_PA, dir_off, dir_size, 0)]
    hdr = struct.pack("<5I", 0x544F4258, LOAD_PA, 0, TTB_PA, len(regions))
    for r in regions:
        hdr += struct.pack("<4I", *r)
    out[pack_bundle.STUB_AREA:pack_bundle.STUB_AREA + len(hdr)] = hdr
    crc = zlib.crc32(bytes(out[:dir_off]))
    crc = zlib.crc32(bytes(out[dir_off + dir_size:]), crc)
    d = struct.pack("<8I", NRFS_MAGIC, 1, base, end, 0, crc, dir_off, dir_size)
    d += struct.pack("<56s2I", SPLIT_NAME, 0, 0)
    d += BOOT_TAG.ljust(BOOT_SLOT, b"\0")
    assert len(d) == dir_size
    out[dir_off:dir_off + len(d)] = d
    open(a.out, "wb").write(out)
    print(f"{a.out}: {len(out)} bytes, load at 0x{base:08x}-0x{end:08x}, "
          f"zImage {len(image) - ZIMAGE_OFF} bytes, device tree {len(dtb)} bytes")


if __name__ == "__main__":
    main()
