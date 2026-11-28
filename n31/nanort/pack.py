#!/usr/bin/env python3
"""Pack a nanort binary (and optional read-only files) into an XBOT bundle.

The bundle uses the same stub and header as n31/xboot/pack_bundle.py, so it
boots exactly like xnu_ios.bin: NanoEmu loads it at 0x09e00000, the stub
copies the regions and jumps to the entry point with r0 = boot_args.

Regions copied by the stub:
  nanort image  -> 0x08000000 (entry point)
  file table    -> 0x0bd00000 ("NRFS": path, address, size per file)
  boot_args     -> 0x0bd10000 (same struct as for XNU; CommandLine at +56)
Files are not copied: they stay inside the loaded bundle, and the file table
gives their offsets from the bundle start, so nothing is held twice. The heap
starts after the image and skips the bundle.

The bundle can be loaded at any 4 KiB aligned address that does not overlap
what the stub writes (the image region includes nanort's .bss, so a loader
can see from the header alone what to stay clear of). The loader writes the
address it used into the table (bundle_start/bundle_end): the iOS NanoApp
does this on an iPod; for NanoEmu pack.py fills in --base.

A CRC-32 of the whole bundle except the table is stored in the table, and
nanort checks it before it starts the app.

The last table entry is always ".nanort-split" (off = 0, size = 0). A loader
that cannot find one free block for the whole bundle may load it in two
pieces: the head (stub, header, image, table, the start of the files) where
the whole bundle is meant to end up, and the rest anywhere free. It writes
the head's length into "off" and the rest's address into "size". nanort moves
the rest next to the head before it checks anything (see nr_bundle_gather).

Usage: pack.py nanort.raw OUT.bin --elf nanort.elf [--base ADDR] [--file /path/on/device=host_file ...]
"""
import argparse
import os
import struct
import subprocess
import sys
import zlib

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
SPLIT_NAME = b".nanort-split"


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--file", action="append", default=[], help="/device/path=host_file")
    ap.add_argument("--cmdline", default="")
    ap.add_argument("--base", type=lambda v: int(v, 0), default=BUNDLE_BASE)
    ap.add_argument("--elf", required=True, help="the linked nanort ELF (for the .bss size)")
    args = ap.parse_args()
    nm = os.environ.get("NM", "arm-none-eabi-nm")
    syms = {l.split()[2]: int(l.split()[0], 16)
            for l in subprocess.check_output([nm, args.elf], text=True).splitlines() if len(l.split()) == 3}
    heap_start = syms["__heap_start"]

    stub_tmp = args.out + ".stub.bin"
    stub = pack_bundle.compile_stub(os.path.join(HERE, "..", "xboot", "stub.S"), stub_tmp)
    os.remove(stub_tmp)
    image = open(args.image, "rb").read()
    # The stub copies and zeroes with word stores and runs with the MMU off,
    # where an unaligned word store faults: keep both lengths word multiples.
    image += b"\x00" * (align(len(image), 16) - len(image))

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
    if base & 0xFFF or base < heap_start:
        raise SystemExit(f"--base must be 4 KiB aligned and at or above 0x{heap_start:08x} (end of .bss)")
    dir_size = 32 + 64 * (len(files) + 1)   # + the ".nanort-split" entry
    dir_off = put(b"\x00" * dir_size)
    entries = []
    for dev, data in files:
        off = put(data, 4096)
        entries.append((dev, off, len(data)))
    out += b"\x00" * (align(len(out), 4096) - len(out))
    bundle_end = base + len(out)
    if bundle_end > LIMIT_PA:
        raise SystemExit(f"bundle too big: ends at 0x{bundle_end:08x}")

    regions = [(IMAGE_PA, img_off, len(image), heap_start - IMAGE_PA - len(image)),
               (NRFS_PA, dir_off, dir_size, 0),
               (BOOTARGS_PA, ba_off, len(boot_args), 0x1000 - len(boot_args))]
    hdr = struct.pack("<5I", 0x544F4258, IMAGE_PA, BOOTARGS_PA, TTB_PA, len(regions))
    for r in regions:
        hdr += struct.pack("<4I", *r)
    out[pack_bundle.STUB_AREA:pack_bundle.STUB_AREA + len(hdr)] = hdr
    crc = zlib.crc32(bytes(out[:dir_off]))
    crc = zlib.crc32(bytes(out[dir_off + dir_size:]), crc)
    d = struct.pack("<8I", NRFS_MAGIC, len(entries) + 1, base, bundle_end, BOOTARGS_PA, crc, dir_off, dir_size)
    for dev, off, size in entries:
        d += struct.pack("<56s2I", dev.encode(), off, size)
    d += struct.pack("<56s2I", SPLIT_NAME, 0, 0)
    out[dir_off:dir_off + len(d)] = d
    open(args.out, "wb").write(out)
    print(f"{args.out}: load at 0x{base:08x}, {len(out)} bytes, image {len(image)} bytes, {len(entries)} file(s), "
          f"bundle ends 0x{bundle_end:08x}")
    for dev, off, size in entries:
        print(f"  {dev}: +0x{off:x} ({size} bytes)")


if __name__ == "__main__":
    main()
