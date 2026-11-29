#!/usr/bin/env python3
"""Fail when an option asked for in android.config did not make it into the
final kernel .config (a missing dependency silently drops it)."""
import re, sys
cfg = open(sys.argv[1]).read()
bad = []
for line in open(sys.argv[2]):
    m = re.match(r"(CONFIG_\w+)=(.*)", line.strip())
    if m and ("%s=%s" % m.groups()) not in cfg:
        bad.append(line.strip())
    m = re.match(r"# (CONFIG_\w+) is not set", line.strip())
    if m and re.search(r"^%s=" % m.group(1), cfg, re.M):
        bad.append(line.strip())
if bad:
    sys.exit("android.config options not in the kernel config: " + ", ".join(bad))
