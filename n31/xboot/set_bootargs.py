#!/usr/bin/env python3
"""Rewrite the boot_args command line inside an existing XBOT bundle (for example
the released xnu_ios.bin), without rebuilding the kernel.

Uses the same layout as pack_bundle.py and the iOS NanoApp's patch_xbot_bundle:
XBOT header at 0x400, 16-byte region entries at 0x414, and the 256-byte
CommandLine at offset 56 inside the boot_args region.
"""
import argparse
import struct
import sys

XBOT_MAGIC = 0x544F4258  # "XBOT"
HDR_OFF = 0x400
REGIONS_OFF = 0x414
CMDLINE_OFF = 56
CMDLINE_LEN = 256


def set_bootargs(data: bytes, cmdline: str) -> bytes:
    b = bytearray(data)
    magic, _entry, bootargs_pa, _top, nregions = struct.unpack_from("<5I", b, HDR_OFF)
    if magic != XBOT_MAGIC:
        raise ValueError("not an XBOT bundle (bad magic at 0x400)")
    raw = cmdline.encode("ascii")
    if len(raw) >= CMDLINE_LEN:
        raise ValueError(f"boot args longer than {CMDLINE_LEN - 1} bytes")
    for i in range(nregions):
        dst_pa, src_off, copy_len, _zero = struct.unpack_from("<4I", b, REGIONS_OFF + 16 * i)
        if dst_pa == bootargs_pa and copy_len >= CMDLINE_OFF + CMDLINE_LEN:
            start = src_off + CMDLINE_OFF
            b[start:start + CMDLINE_LEN] = raw + b"\0" * (CMDLINE_LEN - len(raw))
            return bytes(b)
    raise ValueError("boot_args region not found in bundle")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("bundle")
    ap.add_argument("--bootargs", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    with open(a.bundle, "rb") as f:
        data = f.read()
    try:
        out = set_bootargs(data, a.bootargs)
    except ValueError as e:
        sys.exit(f"ERROR: {e}")
    with open(a.out, "wb") as f:
        f.write(out)
    print(f"Wrote {a.out} with boot args: {a.bootargs}")


if __name__ == "__main__":
    main()
