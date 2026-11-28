#!/usr/bin/env python3
"""Make Linux bundles for checking in NanoEmu what the iPod shows when things
go wrong, and print the NanoEmu command for each. Nothing here touches an iPod.
  placed-ADDR     the bundle at ADDR with its file table filled in as the
                  iOS app does (should start Linux)
  damaged         16 bytes zeroed in the zImage (yellow screen, restart)
  two-pieces      the table says "loaded in two pieces" (orange, restart)
  no-table        the file table's magic broken (red, restart)
  wrong-place     loaded 4 MB away from where its table says (yellow, restart)
Usage: tests/conditions.py BUNDLE OUTDIR [QEMU]"""
import os, struct, sys

src, out = sys.argv[1], sys.argv[2]
qemu = sys.argv[3] if len(sys.argv) > 3 else "../../third_party/NanoEmu/emulator/build/qemu-system-arm"
b = bytearray(open(src, "rb").read())
nreg = struct.unpack_from("<I", b, 0x410)[0]
regs = [struct.unpack_from("<4I", b, 0x414 + 16 * i) for i in range(nreg)]
doff = [r[1] for r in regs if r[0] == 0x0BD00000][0]
assert b[doff:doff + 4] == b"NRFS"
base = struct.unpack_from("<I", b, doff + 8)[0]
os.makedirs(out, exist_ok=True)
cases = []

def save(name, data, addr):
    p = os.path.join(out, name + ".bin")
    open(p, "wb").write(data)
    cases.append((name, p, addr))

for addr in (0x08000000, 0x08100000, 0x0A400000, 0x0B500000):
    x = bytearray(b)
    struct.pack_into("<2I", x, doff + 8, addr, addr + len(b))
    save("placed-%08x" % addr, x, addr)
x = bytearray(b); x[0x100000:0x100010] = bytes(16); save("damaged", x, base)
x = bytearray(b); struct.pack_into("<2I", x, doff + 32 + 56, 0x100000, 0x0A800000); save("two-pieces", x, base)
x = bytearray(b); x[doff:doff + 4] = b"XXXX"; save("no-table", x, base)
save("wrong-place", bytearray(b), base + 0x400000)
for name, p, addr in cases:
    print("%s: %s -M nano7,entry=0x%08x,cpsr=0xd3 -device loader,file=%s,addr=0x%08x,force-raw=on"
          % (name, qemu, addr, p, addr))
