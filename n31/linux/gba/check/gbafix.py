#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Sets a GBA ROM header's complement byte (0xBD) and pads the file to a
multiple of 4 bytes. Usage: gbafix.py ROM"""
import sys
p = sys.argv[1]
b = bytearray(open(p, "rb").read())
b[0xbd] = (-(sum(b[0xa0:0xbd]) + 0x19)) & 0xff
while len(b) % 4:
    b.append(0)
open(p, "wb").write(bytes(b))
