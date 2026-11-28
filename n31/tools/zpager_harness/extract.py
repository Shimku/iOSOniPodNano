#!/usr/bin/env python3
"""Copy the LZ4 page compressor out of n31_zpager.c (unchanged) so it can be
compiled and tested on a normal computer."""
import sys
from pathlib import Path

src = Path(sys.argv[1]).read_text()
a = src.index("#define LZ4_HASH_LOG")
b = src.index("/* ============================================================================\n * 2.")
Path(sys.argv[2]).write_text(src[a:b])
