#!/usr/bin/env python3
"""Home tiles' boot slot, end to end on the host, no iPod and no emulator:

  pack_linux.py reserves the slot after the file table  ->
  the iOS app writes "<os> [image]" into it (same rules as NanoApps
  apps/ios/n7boot.h)                                     ->
  shim.c (the real code, tests/boot_slot_host.c) copies it into the
  device tree                                            ->
  the property PID 1 reads (/chosen/nano7,boot) holds it.

Also: the bundle's CRC-32 does not change when the slot is written (the
table is outside it), the rest of the device tree is byte for byte the
same, a device tree without the slot is left alone, and an empty slot means
the Linux home. Needs cc, dtc, arm-none-eabi-gcc (pack_linux.py's stub).

  python3 tests/boot_slot_test.py
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from n7slot import SLOT, TAG, table_of, write_target  # noqa: E402

L = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        fails.append(what)


def dtc(*args):
    return subprocess.run(["dtc", "-q", *args], check=True, capture_output=True).stdout


def crc_of(b):
    """The shim's CRC-32: everything from the bundle start except the table."""
    off, ln = table_of(b)
    return zlib.crc32(bytes(b[off + ln:]), zlib.crc32(bytes(b[:off])))


def chosen_value(dtb_path):
    txt = dtc("-I", "dtb", "-O", "dts", dtb_path).decode()
    for line in txt.splitlines():
        if "nano7,boot" in line:
            return line.strip()
    return None


with tempfile.TemporaryDirectory() as d:
    host = os.path.join(d, "boot_slot_host")
    subprocess.run(["cc", "-O1", "-Wall", "-Wno-unused-function", "-o", host,
                    os.path.join(L, "tests", "boot_slot_host.c")], check=True)
    dtb = os.path.join(d, "nano7.dtb")
    subprocess.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-o", dtb, os.path.join(L, "nano7.dts")], check=True)
    shim = os.path.join(d, "shim.bin")
    open(shim, "wb").write(b"\xfe\xff\xff\xea" * 64)          # stand-ins: only the layout matters here
    zimg = os.path.join(d, "zImage")
    open(zimg, "wb").write(os.urandom(300000))
    bundle = os.path.join(d, "linux.bin")
    subprocess.run([sys.executable, os.path.join(L, "pack_linux.py"), shim, zimg, dtb, bundle],
                   check=True, capture_output=True)
    b = bytearray(open(bundle, "rb").read())
    off, ln = table_of(b)
    check(ln == 32 + 64 + SLOT, "pack_linux.py: table is header + 1 entry + 96-byte slot")
    check(b[off + 96:off + 96 + SLOT] == TAG.ljust(SLOT, b"\0"), "slot is the tag and zeros")
    check(struct.unpack_from("<I", b, off + 20)[0] == crc_of(b), "CRC in the table matches the bundle")
    orig = open(dtb, "rb").read()

    def run(bun, out):
        open(os.path.join(d, "b.bin"), "wb").write(bun)
        r = subprocess.run([host, os.path.join(d, "b.bin"), out], check=True, capture_output=True, text=True)
        return int(r.stdout.strip())

    out = os.path.join(d, "out.dtb")
    check(run(b, out) == 0, "empty slot: nothing copied (Linux home)")
    check(open(out, "rb").read()[:len(orig)] == orig, "empty slot: device tree unchanged")

    for target in ("android Android/android-1.6.sqfs", "sailfish", "linux",
                   "android Android/" + "x" * (SLOT - len(TAG) - len("android Android/") - 1)):
        c = bytearray(b)
        crc0 = crc_of(c)
        write_target(c, target)
        check(crc_of(c) == crc0, "%s: bundle CRC unchanged by the slot" % target[:40])
        check(run(c, out) == 1, "%s: shim copied it" % target[:40])
        got = open(out, "rb").read()[:len(orig)]
        diff = [i for i in range(len(orig)) if got[i] != orig[i]]
        i = orig.find(TAG.ljust(SLOT, b"\0"))
        check(bool(diff) and diff[0] >= i and diff[-1] < i + SLOT, "%s: only the slot changed" % target[:40])
        check(got[i:i + SLOT].rstrip(b"\0") == TAG + target.encode(), "%s: /chosen/nano7,boot holds it" % target[:40])
        check(chosen_value(out) is not None, "%s: device tree still valid (dtc reads it)" % target[:40])

    # a device tree without the slot (an older nano7.dts) is left alone
    src = open(os.path.join(L, "nano7.dts")).read()
    a = src.index("\t\tnano7,boot = [")
    z = src.index("];", a) + 3
    noslot_dts = os.path.join(d, "noslot.dts")
    open(noslot_dts, "w").write(src[:a] + src[z:])
    noslot = os.path.join(d, "noslot.dtb")
    subprocess.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-o", noslot, noslot_dts], check=True)
    subprocess.run([sys.executable, os.path.join(L, "pack_linux.py"), shim, zimg, noslot, bundle],
                   check=True, capture_output=True)
    c = bytearray(open(bundle, "rb").read())
    write_target(c, "android")
    check(run(c, out) == -1, "no slot in the device tree: shim says so")
    check(open(out, "rb").read()[:os.path.getsize(noslot)] == open(noslot, "rb").read(),
          "no slot in the device tree: unchanged")

print("%s: %d failure(s)" % ("FAILED" if fails else "PASSED", len(fails)))
sys.exit(1 if fails else 0)
