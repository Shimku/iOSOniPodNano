"""The Home tiles' boot slot in a Linux bundle (pack_linux.py), for tests.

write_target() does what the iOS app's n7boot_write() does on the iPod
(NanoApps apps/ios/n7boot.h) after its CRC check: "<os> [image]" goes after
the "N7BOOT:" tag in the slot that follows the file table. The table is
outside the bundle's CRC-32, so the bundle stays valid; shim.c then copies
the slot into the device tree for PID 1 (android/tile/init).
"""
import struct

TAG, SLOT = b"N7BOOT:", 96


def regions(b):
    n = struct.unpack_from("<I", b, 0x400 + 16)[0]
    return [struct.unpack_from("<4I", b, 0x400 + 20 + 16 * i) for i in range(n)]


def table_of(b):
    """(offset, size) of the file table copied to 0x0bd00000"""
    for dst, off, ln, _ in regions(b):
        if dst == 0x0BD00000:
            return off, ln
    raise ValueError("no file table: not a pack_linux.py bundle")


def write_target(b, target):
    """b: bytearray of the bundle; target: e.g. 'android Android/android-1.6.sqfs'"""
    off, ln = table_of(b)
    n, size = struct.unpack_from("<I", b, off + 4)[0], struct.unpack_from("<I", b, off + 28)[0]
    if size != 32 + 64 * n + SLOT or ln != size:
        raise ValueError("this bundle has no boot slot (made before the Home tiles)")
    s = off + 32 + 64 * n
    if b[s:s + len(TAG)] != TAG:
        raise ValueError("boot slot without its tag")
    t = target.encode()
    if len(t) >= SLOT - len(TAG):
        raise ValueError("target too long for the slot")
    b[s + len(TAG):s + SLOT] = t.ljust(SLOT - len(TAG), b"\0")
    return b
