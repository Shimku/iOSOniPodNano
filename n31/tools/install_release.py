#!/usr/bin/env python3
"""Copy a prebuilt iOS release onto an iPod nano 7G from macOS, Windows or Linux.

This is the README's "unzip and copy the iOS folder to your iPod" step, with checks:
  - finds the iPod by itself (or use --disk E: / --disk /media/me/IPOD / IPOD_MOUNT)
  - takes the release .zip as downloaded, or an already unzipped folder
  - keeps at least 256 MiB free on the iPod for RetailOS
  - splits images too big for FAT32 (4 GiB and up) into .img / .img.1 / ... on FAT32 iPods
  - flushes every file to the iPod and checks it with SHA-256 after copying
  - leaves files that are already on the iPod and identical untouched
  - ejects the iPod cleanly at the end (unless --no-eject)

Only files under the release's "iOS" folder are copied, and only into <iPod>/iOS/.
Nothing else on the iPod is changed. NanoApps must already be installed.
"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path, PurePosixPath
import re
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ipod_vol

CHUNK = 8 * 1024 * 1024
FAT32_MAX_FILE = 0xFFFFFFFF  # largest file FAT32 can hold; smaller images are copied whole, like a manual copy
ALLOWED = re.compile(r"^(xnu_ios\.bin|iOS [0-9.]+\.img(\.[0-9]+)?|ios[0-9_]+\.img(\.[0-9]+)?)$", re.I)


class Source:
    """One file from the release: a zip member or a file in an unzipped folder."""

    def __init__(self, name: str, size: int, opener):
        self.name, self.size, self._opener = name, size, opener

    def open(self):
        return self._opener()


def release_files(path: Path) -> list[Source]:
    """List the files inside the release's iOS folder (zip or directory)."""
    out: list[Source] = []
    if path.is_file() and zipfile.is_zipfile(path):
        zf = zipfile.ZipFile(path)
        for info in zf.infolist():
            parts = PurePosixPath(info.filename).parts
            if info.is_dir() or len(parts) < 2 or parts[-2] != "iOS" or "__MACOSX" in parts:
                continue
            out.append(Source(parts[-1], info.file_size, lambda i=info: zf.open(i)))
    elif path.is_dir():
        ios_dir = path if path.name == "iOS" else path / "iOS"
        if ios_dir.is_dir():
            for f in sorted(ios_dir.iterdir()):
                if f.is_file():
                    out.append(Source(f.name, f.stat().st_size, lambda f=f: open(f, "rb")))
    else:
        raise SystemExit(f"ERROR: {path} is not a release .zip or folder")
    bad = [s.name for s in out if not ALLOWED.match(s.name) and not s.name.startswith(".")]
    out = [s for s in out if ALLOWED.match(s.name)]
    if bad:
        print(f"  Skipping files that are not part of an iOS release: {', '.join(bad)}")
    if not out:
        raise SystemExit(f"ERROR: no iOS folder with images found in {path}")
    return out


def plan_parts(name: str, total: int, fs_type: str) -> list[tuple[str, int, int]]:
    """(file name on iPod, offset, length). Images that fit in one FAT32 file are copied whole;
    bigger ones use deploy_to_ipod.py's .img / .img.1 / ... split at FAT32_SPLIT_BYTES."""
    if fs_type != "FAT32" or total <= FAT32_MAX_FILE or not name.lower().endswith(".img"):
        return [(name, 0, total)]
    parts, off, idx = [], 0, 0
    while off < total:
        ln = min(ipod_vol.FAT32_SPLIT_BYTES, total - off)
        parts.append((name if idx == 0 else f"{name}.{idx}", off, ln))
        off, idx = off + ln, idx + 1
    return parts


def sha256_of_source(src: Source) -> str:
    h = hashlib.sha256()
    with src.open() as f:
        while True:
            b = f.read(CHUNK)
            if not b:
                return h.hexdigest()
            h.update(b)


def sha256_of_parts(paths: list[Path]) -> str:
    h = hashlib.sha256()
    for p in paths:
        with open(p, "rb") as f:
            while True:
                b = f.read(CHUNK)
                if not b:
                    break
                h.update(b)
    return h.hexdigest()


def copy_source(src: Source, dst_dir: Path, fs_type: str) -> list[Path]:
    parts = plan_parts(src.name, src.size, fs_type)
    written: list[Path] = []
    with src.open() as fin:
        for part_name, _off, length in parts:
            dst = dst_dir / part_name
            tmp = dst_dir / (part_name + ".partial")
            done = 0
            with open(tmp, "wb") as fout:
                while done < length:
                    b = fin.read(min(CHUNK, length - done))
                    if not b:
                        raise IOError(f"release file {src.name} ended early")
                    fout.write(b)
                    done += len(b)
                    print(f"\r    {part_name}: {done / 1048576:7.0f} / {length / 1048576:.0f} MiB", end="", flush=True)
                fout.flush()
                os.fsync(fout.fileno())
            os.replace(tmp, dst)
            print()
            written.append(dst)
    return written


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("release", help="Release .zip from GitHub, or the unzipped folder")
    ap.add_argument("--disk", default=None, help="iPod to use, e.g. E: (Windows), /media/me/IPOD (Linux), '/Volumes/iPod' (Mac)")
    ap.add_argument("--no-eject", action="store_true", help="Leave the iPod connected when done")
    ap.add_argument("--dry-run", action="store_true", help="Show what would be copied and stop")
    args = ap.parse_args(argv)

    files = release_files(Path(args.release).expanduser())
    vol = ipod_vol.select_ipod_volume(disk_spec=args.disk, timeout=10.0, interactive=True)
    mount, fs_type = Path(vol["mount"]), vol["fs_type"]
    ios_dir = mount / "iOS"
    print(f"\n  iPod:    {mount} ({fs_type}, {vol['free_bytes'] / 1073741824:.2f} GiB free)")

    todo: list[Source] = []
    for src in files:
        existing = [ios_dir / n for n, _, _ in plan_parts(src.name, src.size, fs_type)]
        if all(p.is_file() for p in existing) and sum(p.stat().st_size for p in existing) == src.size:
            if sha256_of_parts(existing) == sha256_of_source(src):
                print(f"  {src.name}: already on the iPod, unchanged")
                continue
        todo.append(src)

    # Space: new bytes minus whatever the same-named files already take up, plus the RetailOS reserve.
    reclaim = 0
    for src in todo:
        for n, _, _ in plan_parts(src.name, src.size, fs_type):
            p = ios_dir / n
            reclaim += p.stat().st_size if p.is_file() else 0
    need = sum(s.size for s in todo) - reclaim
    if need > 0 and vol["free_bytes"] - need < ipod_vol.RETAIL_RESERVE_BYTES:
        short = (need + ipod_vol.RETAIL_RESERVE_BYTES - vol["free_bytes"]) / 1048576
        print(f"ERROR: not enough room. Free up about {short:.0f} MiB on the iPod and try again.")
        return 1

    for src in todo:
        print(f"  {src.name}: will copy {src.size / 1048576:.0f} MiB")
    if args.dry_run or not todo:
        print("\n  Nothing copied." if args.dry_run else "\n  Everything is already up to date.")
        return 0

    ios_dir.mkdir(exist_ok=True)
    for src in todo:
        print(f"\n  Copying {src.name} ...")
        written = copy_source(src, ios_dir, fs_type)
        print("    Checking the copy (SHA-256) ...", flush=True)
        if sha256_of_parts(written) != sha256_of_source(src):
            print(f"ERROR: {src.name} did not copy correctly. Delete it from the iPod and run this again.")
            return 1
        print("    OK")

    if not args.no_eject:
        print("\n  Ejecting the iPod ...", flush=True)
        ipod_vol.clean_unmount(mount, eject=True)
    print("\n  Done. On the iPod, open the iOS app to start iOS.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
