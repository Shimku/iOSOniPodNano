#!/usr/bin/env python3
"""Copy the iPhone OS 1 software rasterizer out of the kernel source so it can be
compiled and tested on a normal computer. Nothing is changed: the text between
ios1_read_pixel_bgra and the end of execIOS1Quad3D is copied as is."""
import sys
from pathlib import Path

src = Path(sys.argv[1]).read_text()
start = src.index("static inline uint32_t ios1_read_pixel_bgra")
q = src.index("void AppleMBXSharedUserClient::execIOS1Quad3D(")
end = src.index("\n}\n", q) + 3
Path(sys.argv[2]).write_text(src[start:end])
