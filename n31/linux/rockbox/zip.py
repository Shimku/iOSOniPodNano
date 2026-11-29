#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""A small stand-in for Info-ZIP's zip, enough for Rockbox's build
(zip [-X] [-9] [-q] [-r] ARCHIVE FILE...), so the build does not need the
zip program. Entries get a fixed date, for repeatable builds."""
import os
import sys
import zipfile

DATE = (2026, 11, 29, 0, 0, 0)


def add(entries, path, recurse):
    if os.path.isdir(path):
        info = zipfile.ZipInfo(path.rstrip("/") + "/", DATE)
        info.external_attr = 0o40755 << 16
        entries[info.filename] = (info, b"")
        if recurse:
            for name in sorted(os.listdir(path)):
                add(entries, os.path.join(path, name), recurse)
        return
    info = zipfile.ZipInfo(path, DATE)
    info.external_attr = (os.stat(path).st_mode & 0o777 | 0o100000) << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    with open(path, "rb") as f:
        entries[info.filename] = (info, f.read())


def main():
    args, recurse = sys.argv[1:], False
    while args and args[0].startswith("-"):
        opt = args.pop(0)
        if "r" in opt:
            recurse = True
    if not args:
        raise SystemExit("zip.py: no archive name")
    archive, files = args[0], args[1:]
    if not archive.endswith(".zip"):
        archive += ".zip"
    # like zip: files already in the archive are replaced
    entries = {}
    if os.path.exists(archive):
        with zipfile.ZipFile(archive) as z:
            for info in z.infolist():
                entries[info.filename] = (info, z.read(info))
    for p in files:
        add(entries, p, recurse)
    tmp = archive + ".tmp"
    with zipfile.ZipFile(tmp, "w") as z:
        for info, data in entries.values():
            z.writestr(info, data, compresslevel=9)
    os.replace(tmp, archive)


if __name__ == "__main__":
    main()
