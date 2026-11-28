#!/usr/bin/env python3
"""Shared iPod nano 7G volume, image naming, sizing, and NanoApps discovery helpers.

Handles both HFS+ and FAT32 formatted iPods, multiple simultaneously connected
iPods (via --disk / IPOD_DEV / IPOD_MOUNT or interactive selection), the
canonical /iOS/iOS <ver>.img layout (plus >4 GiB FAT32 split parts .img.1/.img.2),
and automatic NanoApps dependency discovery/cloning.
"""
from __future__ import annotations

import os
from pathlib import Path
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import time

NANOAPPS_REPO_URL = "https://github.com/nfzerox/NanoApps.git"
FAT32_SPLIT_BYTES = 3584 * 1024 * 1024  # 3.5 GiB (4 KiB aligned, safely < 4 GiB FAT32 limit)
RETAIL_RESERVE_BYTES = 256 * 1024 * 1024  # Always keep >= 256 MiB free for RetailOS FTL GC


def normalize_os_ver(ver: str) -> str:
    """Normalize CLI/user OS version string ('435' -> '4.3.5')."""
    v = str(ver).strip()
    if v in ("435", "4.3", "4.3.5"):
        return "4.3.5"
    return v


def xnu_ios_ver_int(ver: str) -> str:
    """Return integer token passed to XNU ios_ver= bootarg ('4.3.5' -> '435')."""
    v = normalize_os_ver(ver)
    return "435" if v == "4.3.5" else v


def ipod_img_name(ver: str) -> str:
    """Canonical human-readable image filename inside /iOS/ on the iPod."""
    return f"iOS {normalize_os_ver(ver)}.img"


def build_img_name(ver: str) -> str:
    """Canonical filename inside local build/ directory."""
    v = normalize_os_ver(ver).replace(".", "_")
    return f"ios_{v}.img" if "." in normalize_os_ver(ver) else f"ios{v}.img"


def legacy_img_names(ver: str) -> list[str]:
    """Legacy filenames checked for backward compatibility when reading existing volumes."""
    v = normalize_os_ver(ver)
    xv = xnu_ios_ver_int(v)
    out = [ipod_img_name(v), f"ios{xv}.img"]
    if v == "4.3.5":
        out.extend(["ios_4_3_5.img", "iOS 4.3.5.img"])
    return list(dict.fromkeys(out))


def image_part_paths(base_path: Path) -> list[Path]:
    """Return [base, base.1, base.2, ...] for all existing contiguous split parts."""
    if not base_path.is_file():
        return []
    parts = [base_path]
    idx = 1
    while idx < 16:
        p = Path(f"{base_path}.{idx}")
        if not p.is_file():
            break
        parts.append(p)
        idx += 1
    return parts


def image_total_bytes(base_path: Path) -> int:
    return sum(p.stat().st_size for p in image_part_paths(base_path))


def resolve_ipod_img(mount: Path, ver: str) -> Path | None:
    """Locate an installed iOS image on the iPod (prefers /iOS/iOS <ver>.img, falls back to legacy)."""
    ios_dir = mount / "iOS"
    for name in legacy_img_names(ver):
        p = ios_dir / name
        if p.is_file():
            return p
    for name in legacy_img_names(ver):
        p = mount / name
        if p.is_file():
            return p
    return None


def list_installed_images(mount: Path) -> list[Path]:
    """Return sorted list of installed base .img files on an iPod volume (/iOS/ first, then root)."""
    seen: set[str] = set()
    found: list[Path] = []
    for d in (mount / "iOS", mount):
        if not d.is_dir():
            continue
        for p in sorted(d.iterdir(), key=lambda x: x.name.lower()):
            if not p.is_file():
                continue
            nl = p.name.lower()
            if not nl.endswith(".img"):
                continue
            if nl.startswith("._"):
                continue
            if not (nl.startswith("ios")):
                continue
            key = nl
            if key not in seen:
                seen.add(key)
                found.append(p)
    return found


def find_nanoapps_dir(repo_root: Path, auto_clone: bool = False) -> Path:
    """Locate NanoApps checkout (NANOAPPS_DIR, ../NanoApps, or third_party/NanoApps).
    Optionally clones https://github.com/nfzerox/NanoApps.git into third_party/NanoApps."""
    candidates = []
    env_dir = os.environ.get("NANOAPPS_DIR")
    if env_dir:
        candidates.append(Path(env_dir).expanduser())
    candidates.append(repo_root.parent / "NanoApps")
    candidates.append(repo_root / "third_party/NanoApps")
    for c in candidates:
        if (c / "sdk/hb_app.mk").is_file():
            return c.resolve()
    dst = repo_root / "third_party/NanoApps"
    if auto_clone:
        print(f"==> Cloning NanoApps dependency into {dst} ...", flush=True)
        dst.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["git", "clone", "--depth", "1", NANOAPPS_REPO_URL, str(dst)], check=True)
        if (dst / "sdk/hb_app.mk").is_file():
            return dst.resolve()
    return candidates[-1]


def _diskutil_info(target: str) -> dict:
    try:
        raw = subprocess.check_output(["diskutil", "info", "-plist", target], stderr=subprocess.DEVNULL)
        return plistlib.loads(raw)
    except Exception:
        return {}


def _detect_fs_type(info: dict) -> str:
    fs = str(info.get("FilesystemType") or info.get("FilesystemName") or "").lower()
    if "msdos" in fs or "fat" in fs:
        return "FAT32"
    if "hfs" in fs:
        return "HFS+"
    return fs.upper() or "UNKNOWN"


def _is_ipod_mount(mount: Path) -> bool:
    if not mount.is_dir():
        return False
    return (
        (mount / "iPod_Control").is_dir()
        or (mount / ".VolumeIcon.icns").is_file()
        or (mount / "Apps").is_dir()
    )


def _host_os() -> str:
    """'Darwin', 'Windows' or 'Linux' (any other Unix is treated like Linux)."""
    import platform
    sysname = platform.system()
    return sysname if sysname in ("Darwin", "Windows") else "Linux"


def _volume_dict(mount: Path, dev: str, whole: str, fs_type: str, name: str,
                 uuid: str = "", part_offset_bytes: int = 0) -> dict:
    st = shutil.disk_usage(mount)
    return {
        "mount": mount,
        "dev": dev,
        "whole_disk": whole or dev,
        "fs_type": fs_type,
        "free_bytes": st.free,
        "total_bytes": st.total,
        "name": name,
        "uuid": uuid,
        "part_offset_bytes": part_offset_bytes,
        "images": list_installed_images(mount),
    }


def _find_ipod_volumes_macos() -> list[dict]:
    vols: list[dict] = []
    volumes_dir = Path("/Volumes")
    if not volumes_dir.is_dir():
        return vols
    for entry in sorted(volumes_dir.iterdir(), key=lambda p: p.name):
        if entry.is_symlink() or not entry.is_dir():
            continue
        if not _is_ipod_mount(entry):
            continue
        info = _diskutil_info(str(entry))
        dev = str(info.get("DeviceNode") or "")
        whole = str(info.get("ParentWholeDisk") or "")
        if not dev:
            continue
        # Confirm it's an Apple iPod external disk (never touch internal macOS volumes)
        if info.get("Internal", False):
            continue
        vols.append(_volume_dict(
            entry, dev, f"/dev/{whole}" if whole else dev, _detect_fs_type(info), entry.name,
            uuid=str(info.get("VolumeUUID") or ""),
            part_offset_bytes=int(info.get("PartitionOffset") or 0),
        ))
    return vols


# Filesystems an iPod nano 7G disk can be formatted with, as named in /proc/mounts.
LINUX_IPOD_FS = {"vfat": "FAT32", "msdos": "FAT32", "hfsplus": "HFS+"}


def _unescape_mount_field(field: str) -> str:
    """Undo the octal escapes /proc/mounts uses for spaces, tabs and backslashes."""
    return re.sub(r"\\([0-7]{3})", lambda m: chr(int(m.group(1), 8)), field)


def parse_linux_mounts(text: str) -> list[tuple[str, Path, str]]:
    """Return (device, mount point, fs type) for every iPod-capable filesystem in a /proc/mounts dump."""
    out: list[tuple[str, Path, str]] = []
    for line in text.splitlines():
        fields = line.split()
        if len(fields) < 3:
            continue
        dev, mnt, fstype = _unescape_mount_field(fields[0]), _unescape_mount_field(fields[1]), fields[2]
        if fstype not in LINUX_IPOD_FS or not dev.startswith("/dev/") or mnt == "/":
            continue
        out.append((dev, Path(mnt), LINUX_IPOD_FS[fstype]))
    return out


def _linux_whole_disk(dev: str) -> str:
    """/dev/sdb2 -> /dev/sdb, using sysfs so nvme/mmc names are handled too."""
    name = os.path.basename(os.path.realpath(dev))
    sys_path = Path("/sys/class/block") / name
    if (sys_path / "partition").is_file():
        return "/dev/" + sys_path.resolve().parent.name
    return dev


def _linux_dev_uuid(dev: str) -> str:
    by_uuid = Path("/dev/disk/by-uuid")
    if by_uuid.is_dir():
        real = os.path.realpath(dev)
        for link in by_uuid.iterdir():
            if os.path.realpath(link) == real:
                return link.name
    return ""


def _find_ipod_volumes_linux(mounts_text: str | None = None) -> list[dict]:
    if mounts_text is None:
        try:
            mounts_text = Path("/proc/self/mounts").read_text()
        except OSError:
            return []
    vols: list[dict] = []
    seen: set[str] = set()
    for dev, mnt, fs_type in parse_linux_mounts(mounts_text):
        if str(mnt) in seen or not _is_ipod_mount(mnt):
            continue
        seen.add(str(mnt))
        vols.append(_volume_dict(mnt, dev, _linux_whole_disk(dev), fs_type, mnt.name,
                                 uuid=_linux_dev_uuid(dev)))
    return vols


def _windows_drive_info(root: str) -> tuple[int, str, str, str]:
    """Return (drive type, volume label, filesystem name, serial) for a root like 'E:\\'."""
    import ctypes
    k32 = ctypes.windll.kernel32
    drive_type = int(k32.GetDriveTypeW(ctypes.c_wchar_p(root)))
    label = ctypes.create_unicode_buffer(261)
    fsname = ctypes.create_unicode_buffer(261)
    serial = ctypes.c_uint32(0)
    ok = k32.GetVolumeInformationW(ctypes.c_wchar_p(root), label, 261, ctypes.byref(serial),
                                   None, None, fsname, 261)
    if not ok:
        return drive_type, "", "", ""
    return drive_type, label.value, fsname.value, f"{serial.value >> 16:04X}-{serial.value & 0xFFFF:04X}"


def _find_ipod_volumes_windows() -> list[dict]:
    import ctypes
    DRIVE_REMOVABLE, DRIVE_FIXED = 2, 3
    system_drive = os.environ.get("SystemDrive", "C:").upper().rstrip("\\")
    mask = int(ctypes.windll.kernel32.GetLogicalDrives())
    vols: list[dict] = []
    for i in range(26):
        if not mask & (1 << i):
            continue
        letter = chr(ord("A") + i) + ":"
        if letter == system_drive:
            continue
        root = letter + "\\"
        try:
            drive_type, label, fsname, serial = _windows_drive_info(root)
        except OSError:
            continue
        if drive_type not in (DRIVE_REMOVABLE, DRIVE_FIXED) or not fsname:
            continue
        mount = Path(root)
        if not _is_ipod_mount(mount):
            continue
        vols.append(_volume_dict(mount, letter, letter, _detect_fs_type({"FilesystemType": fsname}),
                                 label or letter, uuid=serial))
    return vols


def find_ipod_volumes() -> list[dict]:
    """Return metadata dicts for all currently mounted iPod nano volumes.

    macOS: /Volumes + diskutil. Linux: /proc/self/mounts (FAT32 or HFS+ mounts that look
    like an iPod). Windows: drive letters (removable or external disks that look like an iPod).
    """
    host = _host_os()
    if host == "Darwin":
        return _find_ipod_volumes_macos()
    if host == "Windows":
        return _find_ipod_volumes_windows()
    return _find_ipod_volumes_linux()


def _match_volume(vols: list[dict], spec: str) -> dict | None:
    s = spec.strip()
    if not s:
        return None
    if _host_os() == "Windows" and re.fullmatch(r"[A-Za-z]:?[\\/]?", s):
        s = s[0].upper() + ":"  # Windows drive letter: 'e', 'E:', 'E:\\' -> 'E:'
    for v in vols:
        if s in (str(v["mount"]), v["name"], v["dev"], v["whole_disk"], v.get("uuid", ""),
                 os.path.basename(v["dev"]), os.path.basename(v["whole_disk"])):
            return v
        # Also match e.g. /dev/disk45 against /dev/disk45s2
        if s.startswith("/dev/") and v["dev"].startswith(s):
            return v
        if not s.startswith("/") and os.path.basename(v["dev"]).startswith(s):
            return v
    return None


def try_mount_ipod(disk_spec: str | None = None, nanoapps_dir: Path | None = None) -> None:
    """Attempt to mount an unmounted/ejected iPod nano volume cleanly."""
    host = _host_os()
    if host == "Windows":
        return  # Windows mounts the iPod's disk by itself when it is plugged in
    if host == "Linux":
        # udisks mounts as the desktop user would (no root needed); otherwise leave it to the user
        if disk_spec and disk_spec.startswith("/dev/") and shutil.which("udisksctl"):
            subprocess.run(["udisksctl", "mount", "-b", disk_spec],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return
    if disk_spec:
        if disk_spec.startswith("/dev/"):
            subprocess.run(["diskutil", "mountDisk", disk_spec], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        else:
            subprocess.run(["diskutil", "mount", disk_spec], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    else:
        subprocess.run(["diskutil", "mount", "iPod"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if find_ipod_volumes():
        return
    # If ejected onto RetailOS Home Screen, reload USB media via NanoApps' MacDevice
    if nanoapps_dir and (nanoapps_dir / "tools/macos/ipod_sg_raw").is_file():
        sys.path.insert(0, str(nanoapps_dir / "tools"))
        try:
            from macos_transport import MacDevice
            MacDevice(nanoapps_dir).mount()
        except Exception:
            pass


def select_ipod_volume(
    disk_spec: str | None = None,
    prefer_with_ios: bool = False,
    timeout: float = 25.0,
    nanoapps_dir: Path | None = None,
    interactive: bool = False,
) -> dict:
    """Resolve and return the target iPod volume dict. Supports HFS+ & FAT32 and multiple iPods."""
    spec = disk_spec or os.environ.get("IPOD_MOUNT") or os.environ.get("IPOD_DEV")
    t0 = time.monotonic()
    while True:
        vols = find_ipod_volumes()
        if spec:
            m = _match_volume(vols, spec)
            if m is not None:
                return m
        elif vols:
            if len(vols) == 1:
                return vols[0]
            if interactive and sys.stdin.isatty():
                print("\nMultiple iPod nano volumes detected:")
                for idx, v in enumerate(vols, 1):
                    free_gb = v["free_bytes"] / (1024 ** 3)
                    tot_gb = v["total_bytes"] / (1024 ** 3)
                    print(f"  {idx}) {v['mount']}  ({v['dev']}, {v['fs_type']}, "
                          f"{free_gb:.1f}/{tot_gb:.1f} GiB free, {len(v['images'])} iOS image(s))")
                raw = input("Select iPod [1]: ").strip() or "1"
                try:
                    pick = int(raw) - 1
                    if 0 <= pick < len(vols):
                        return vols[pick]
                except ValueError:
                    pass
                return vols[0]
            if prefer_with_ios:
                with_ios = [v for v in vols if v["images"]]
                if with_ios:
                    chosen = with_ios[0]
                    print(f"[ipod] Multiple iPods mounted; selected {chosen['mount']} ({chosen['dev']}, "
                          f"{len(chosen['images'])} iOS image(s)). Set IPOD_DEV to override.", flush=True)
                    return chosen
            chosen = vols[0]
            print(f"[ipod] Multiple iPods mounted; selected {chosen['mount']} ({chosen['dev']}). "
                  "Set IPOD_DEV or --disk to override.", flush=True)
            return chosen

        if time.monotonic() - t0 >= timeout:
            hint = f" matching '{spec}'" if spec else ""
            raise RuntimeError(f"Timed out waiting for mounted iPod volume{hint}")
        try_mount_ipod(spec, nanoapps_dir=nanoapps_dir)
        time.sleep(0.8)


def _linux_dev_for_mount(mount: Path) -> str:
    try:
        text = Path("/proc/self/mounts").read_text()
    except OSError:
        return ""
    for dev, mnt, _ in parse_linux_mounts(text):
        if mnt == Path(mount):
            return dev
    return ""


def _clean_unmount_linux(mount: Path, eject: bool) -> None:
    dev = _linux_dev_for_mount(mount)
    if not dev:
        return  # already unmounted
    if shutil.which("udisksctl"):
        cmd = ["udisksctl", "unmount", "-b", dev]
    else:
        cmd = ["umount", str(mount)]
    for i in range(10):
        r = subprocess.run(cmd, text=True, capture_output=True)
        if r.returncode == 0 or not _linux_dev_for_mount(mount):
            break
        print(f"  unmount retry {i+1}: {r.stderr.strip()}", flush=True)
        time.sleep(1.2)
    else:
        raise RuntimeError(f"Failed to cleanly unmount {mount}")
    if eject and shutil.which("udisksctl"):
        subprocess.run(["udisksctl", "power-off", "-b", _linux_whole_disk(dev)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def _clean_unmount_windows(mount: Path) -> None:
    """Ask Explorer to eject the drive (same as 'Eject' in File Explorer; no admin rights needed)."""
    letter = str(mount)[:2].upper()
    ps = ("(New-Object -ComObject Shell.Application).Namespace(17)"
          f".ParseName('{letter}').InvokeVerb('Eject')")
    subprocess.run(["powershell", "-NoProfile", "-Command", ps],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(25):
        if not Path(letter + "\\").exists():
            return
        time.sleep(0.4)
    raise RuntimeError(f"{letter} is still in use. Close any windows using the iPod, "
                       "then use 'Eject' in File Explorer.")


def clean_unmount(mount: Path, eject: bool = False) -> None:
    """Cleanly sync and unmount/eject an iPod volume (NEVER uses force!)."""
    host = _host_os()
    if host == "Windows":
        _clean_unmount_windows(mount)
        return
    subprocess.run(["sync"], check=False)
    if host == "Linux":
        _clean_unmount_linux(mount, eject)
        return
    verb = "eject" if eject else "unmount"
    for i in range(10):
        r = subprocess.run(["diskutil", verb, str(mount)], text=True, capture_output=True)
        if r.returncode == 0 or "not currently mounted" in (r.stderr + r.stdout).lower():
            return
        print(f"  {verb} retry {i+1}: {r.stderr.strip()}", flush=True)
        time.sleep(1.2)
    raise RuntimeError(f"Failed to cleanly {verb} {mount}")


def parse_size_mb(text: str) -> int:
    """Parse a human size string ('4G', '4.5G', '2048M', '6144') into MiB."""
    s = text.strip().upper().replace(" ", "")
    m = re.fullmatch(r"(\d+(?:\.\d+)?)(GB|GIB|G|MB|MIB|M)?", s)
    if not m:
        raise ValueError(f"Invalid size '{text}' (examples: 2G, 4.5G, 6G, 2048M)")
    val = float(m.group(1))
    unit = m.group(2) or "M"
    if unit.startswith("G"):
        mb = int(round(val * 1024.0))
    else:
        mb = int(round(val))
    if mb < 256:
        raise ValueError(f"Size {mb} MiB is too small for an iOS rootfs")
    return mb


def resize_rootfs_copy(src: Path, target_mb: int, dst: Path) -> Path:
    """Create a cleanly resized HFSX copy of src at dst with exact target_mb MiB size."""
    src_mb = (src.stat().st_size + 1048575) // 1048576
    if target_mb <= src_mb:
        print(f"[size] Requested {target_mb} MiB <= built image size {src_mb} MiB; using built image as-is.", flush=True)
        return src
    print(f"[size] Expanding {src.name} ({src_mb} MiB -> {target_mb} MiB) into {dst.name} ...", flush=True)
    if dst.exists():
        dst.unlink()
    shutil.copy2(src, dst)
    subprocess.run([
        "hdiutil", "resize",
        "-imagekey", "diskimage-class=CRawDiskImage",
        "-size", f"{target_mb}m",
        str(dst),
    ], check=True)
    # Verify HFS+ volume header grew cleanly
    with open(dst, "rb") as f:
        f.seek(1024)
        vh = f.read(64)
    if len(vh) >= 48 and vh[:2] in (b"H+", b"HX"):
        blk_sz, total_blks = struct.unpack(">II", vh[40:48])
        hfs_bytes = blk_sz * total_blks
        print(f"[size] HFSX volume resized cleanly: {hfs_bytes / 1048576:.1f} MiB "
              f"({total_blks} x {blk_sz} B blocks)", flush=True)
    return dst
