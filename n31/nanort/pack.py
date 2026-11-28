#!/usr/bin/env python3
"""Pack a nanort binary (and optional read-only files) into an XBOT bundle.

The bundle uses the same stub and header as n31/xboot/pack_bundle.py, so it
boots exactly like xnu_ios.bin: NanoEmu loads it at 0x09e00000, the stub
copies the regions and jumps to the entry point with r0 = boot_args.

Regions copied by the stub:
  nanort image  -> 0x08000000 (entry point)
  file table    -> 0x0bd00000 ("NRFS": path, address, size per file)
  boot_args     -> 0x0bd10000 (same struct as for XNU; CommandLine at +56)
Files are not copied: they stay inside the loaded bundle and the file table
points at them, so nothing is held twice. The heap starts after the image
and skips the bundle.

The bundle normally loads at 0x09e00000 like xnu_ios.bin. Bundles with big
files can be built for a lower address with --base (NanoEmu's loader takes
any address; the stub is position independent).

Usage: pack.py nanort.bin OUT.bin [--base ADDR] [--file /path/on/device=host_file ...]
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "xboot"))
import pack_bundle  # noqa: E402

BUNDLE_BASE = 0x09E00000
IMAGE_PA = 0x08000000
NRFS_PA = 0x0BD00000
BOOTARGS_PA = 0x0BD10000
TTB_PA = 0x0BDFC000          # the stub clears 16 KiB here; nanort's page table
LIMIT_PA = 0x0BD00000        # bundle must end below the reserved area
NRFS_MAGIC = 0x5346524E


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--file", action="append", default=[], help="/device/path=host_file")
    ap.add_argument("--cmdline", default="")
    ap.add_argument("--base", type=lambda v: int(v, 0), default=BUNDLE_BASE)
    args = ap.parse_args()

    stub_tmp = args.out + ".stub.bin"
    stub = pack_bundle.compile_stub(os.path.join(HERE, "..", "xboot", "stub.S"), stub_tmp)
    os.remove(stub_tmp)
    image = open(args.image, "rb").read()

    files = []
    for spec in args.file:
        dev, host = spec.split("=", 1)
        if len(dev.encode()) > 55:
            raise SystemExit(f"path too long: {dev}")
        files.append((dev, open(host, "rb").read()))

    boot_args = pack_bundle.build_boot_args(TTB_PA, 0, 0, args.cmdline)
    nregions = 3
    header_size = 20 + 16 * nregions
    out = bytearray(align(pack_bundle.STUB_AREA + header_size, 16))
    out[0:len(stub)] = stub

    def put(blob, a=16):
        nonlocal out
        out += b"\x00" * (align(len(out), a) - len(out))
        off = len(out)
        out += blob
        return off

    img_off = put(image)
    ba_off = put(boot_args)
    # file table is written after we know where the files go
    base = args.base
    if base & 0xFFF or base < IMAGE_PA + align(len(image), 4096) + 0x100000:
        raise SystemExit("--base must be 4 KiB aligned and leave 1 MiB after the image for .bss")
    dir_size = 32 + 64 * len(files)
    dir_off = put(b"\x00" * dir_size)
    entries = []
    for dev, data in files:
        off = put(data, 4096)
        entries.append((dev, base + off, len(data)))
    bundle_end = base + len(out)
    if bundle_end > LIMIT_PA:
        raise SystemExit(f"bundle too big: ends at 0x{bundle_end:08x}")
    d = struct.pack("<8I", NRFS_MAGIC, len(entries), base, bundle_end, BOOTARGS_PA, 0, 0, 0)
    for dev, addr, size in entries:
        d += struct.pack("<56s2I", dev.encode(), addr, size)
    out[dir_off:dir_off + len(d)] = d

    regions = [(IMAGE_PA, img_off, len(image), 0),
               (NRFS_PA, dir_off, len(d), 0),
               (BOOTARGS_PA, ba_off, len(boot_args), 0x1000 - len(boot_args))]
    hdr = struct.pack("<5I", 0x544F4258, IMAGE_PA, BOOTARGS_PA, TTB_PA, len(regions))
    for r in regions:
        hdr += struct.pack("<4I", *r)
    out[pack_bundle.STUB_AREA:pack_bundle.STUB_AREA + len(hdr)] = hdr
    open(args.out, "wb").write(out)
    print(f"{args.out}: load at 0x{base:08x}, {len(out)} bytes, image {len(image)} bytes, {len(entries)} file(s), "
          f"bundle ends 0x{bundle_end:08x}")
    for dev, addr, size in entries:
        print(f"  {dev}: 0x{addr:08x} ({size} bytes)")


if __name__ == "__main__":
    main()
