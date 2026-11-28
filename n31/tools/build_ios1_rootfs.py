#!/usr/bin/env python3
"""
Build an HFSX iPhone OS 1.1.5 (iPod1,1 4B1, LittleBear) rootfs image for
iPod nano 7G (N31) from the stock Apple IPSW.

Patches applied (all verified by exact byte-pattern match):
  1. /usr/lib/dyld:
     - 0x16508: bic r3, r3, #0xf0000000 -> bic r3, r3, #0xf8000000 (strips the
       128 MiB ARM split-segment offset in mapSplitSegsInPrivateMemory so all
       standalone MH_SPLIT_SEGS frameworks pack tightly below VM_MAX_ADDRESS).
  2. /System/Library/Frameworks/GraphicsServices.framework/GraphicsServices:
     - _GSMainScreenSize & _GSFullScreenApplicationContentRect 320x480 -> 240x432
       for native zero-copy N31 panel geometry.
  3. /usr/libexec/lockdownd + /private/var/root/Library/Lockdown/data_ark.plist:
     - determine_activation_state default Unactivated -> Activated, BrickState=0.
  4. /System/Library/CoreServices/SpringBoard.app/N72AP.plist (+ N31AP.plist):
     - Derived from N45AP.plist with capabilities.allFeatures = True (unlocks
       Mail, Stocks, Maps, Weather, Notes), 3x3 Home Screen pages, 3-icon Dock
       (Music, Videos, Photos).
  5. /Applications/*.app/Info.plist:
     - Remove 'disabled' flag on MobileCal/MobileNotes and add 'N72' to
       UIRoleInfo Platforms on MobileMusicPlayer & MobileSlideShow.
  6. /System/Library/LaunchDaemons:
     - Keep only core daemons (SpringBoard, lockdown, lockbot, configd, notifyd,
       syslogd) to maximize free RAM on 64 MiB N31 hardware.
"""
import argparse
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
import sys as _n31_sys
_n31_sys.path.insert(0, str(Path(__file__).resolve().parent))
import n31_media_sync
from ipsw_fetch import default_ipsw_path, ensure_ipsw

REPO = Path(__file__).resolve().parents[2]
BUILD = REPO / "build"

IPSW_URL = "https://secure-appldnld.apple.com/iPod/SBML/osx/bundles/061-4841.20080714.bgy8O/iPod1,1_1.1.5_4B1_Restore.ipsw"
ROOTFS_DMG_NAME = "018-3755-1.dmg"
ROOTFS_VFDECRYPT_KEY = (
    "c7973558e8f6af22e38d4573737d1533f1d5eec2"
    "02bf86a32d941975d76f8906c7f0afe4"
)

KEPT_LAUNCH_DAEMONS = {
    "com.apple.SpringBoard.plist",
    "com.apple.configd.plist",
    "com.apple.mediaserverd.plist",
    "com.apple.mobile.lockbot.plist",
    "com.apple.mobile.lockdown.plist",
    "com.apple.notifyd.plist",
    "com.apple.syslogd.plist",
}

DYLD_PATCHES = [
    (
        0x16508,
        struct.pack("<I", 0xE3C3320F),
        struct.pack("<I", 0xE3C3333E),
        "mapSplitSegsInPrivateMemory: bic r3, r3, #0xf0000000 -> #0xf8000000",
    ),
]

GRAPHICSSERVICES_PATCHES = [
    (0x3794, struct.pack("<I", 0x43F00000), struct.pack("<I", 0x43D80000), "GSMainScreenSize height 480 -> 432"),
    (0x3798, struct.pack("<I", 0x43A00000), struct.pack("<I", 0x43700000), "GSMainScreenSize width 320 -> 240"),
    (0x37CC, struct.pack("<I", 0x43F00000), struct.pack("<I", 0x43D80000), "GSFullScreenAppRect height 480 -> 432"),
    (0x37D4, struct.pack("<I", 0x43A00000), struct.pack("<I", 0x43700000), "GSFullScreenAppRect width 320 -> 240"),
]

# iPhone OS 1.1.5 IOKit _IOHIDEventCreateWithData has a pointer-arithmetic bug
# (&events[offset] multiplies the byte offset by sizeof(IOHIDEventData)==20):
#   0x30afb9c4: lsl r3, r0, #4         -> nop
#   0x30afb9c8: add r5, r3, r0, lsl #2 -> mov r5, r0
# Without this fix, any multi-event HID packet (hand + finger + translation)
# reads 1840 bytes past the event payload in the 4 KiB queue, corrupting the
# heap / crashing SpringBoard when sliding to unlock.
IOKIT_PATCHES = [
    (
        0x369C4,
        struct.pack("<II", 0xE1A03200, 0xE0835100),
        struct.pack("<II", 0xE1A00000, 0xE1A05000),
        "_IOHIDEventCreateWithData: fix byte offset * 20 pointer-arithmetic bug",
    ),
]

LOCKDOWND_PATCHES = [
    (0xD63C, struct.pack("<I", 0x00109CF8), struct.pack("<I", 0x00109D08), "determine_activation_state @Unactivated -> @Activated"),
    (0xD414, struct.pack("<I", 0xE3A06001), struct.pack("<I", 0xE3A06000), "determine_activation_state BrickState=0"),
    # Reduce calculate_disk_usage reserved overhead (160 MiB -> 8 MiB) so Settings > General > About
    # reports real Capacity & Available on a lean 350 MiB single-partition image instead of 0 MB.
    (0x3E5C, struct.pack("<I", 0xE3A0064B), struct.pack("<I", 0xE3A00502), "calculate_disk_usage reserve1 75 MiB -> 8 MiB"),
    (0x3E8C, struct.pack("<I", 0xE3A0264B), struct.pack("<I", 0xE3A02502), "calculate_disk_usage reserve2 75 MiB -> 8 MiB"),
    (0x3EA0, struct.pack("<I", 0xE2904655), struct.pack("<I", 0xE2904000), "calculate_disk_usage reserve_add1 85 MiB -> 0"),
    (0x3EC0, struct.pack("<I", 0xE2914519), struct.pack("<I", 0xE2914000), "calculate_disk_usage reserve_add2 100 MiB -> 0"),
    (0x3F04, struct.pack("<I", 0xE3A02623), struct.pack("<I", 0xE3A02502), "calculate_disk_usage AmountDataReserved 35 MiB -> 8 MiB"),
    (0x3F94, struct.pack("<I", 0xE3A02632), struct.pack("<I", 0xE3A02502), "calculate_disk_usage minFree 50 MiB -> 8 MiB"),
]

# SpringBoard SBIconList 3x3 layout for 240x432 N31 panel:
#   - maxIconRows 4 -> 3 (naturally increases verticalIconPadding for clean row breathing room)
#   - maxIconColumns 4 -> 3 (fixes 4th-column wrap/overlap between Clock and Calculator)
#   - originForIconAtX:Y: leftInset 17.0 -> 15.0 (centers 3x59px icons at x=15,91,167 on 240px)
SPRINGBOARD_PATCHES = [
    (0x4BAA4, struct.pack("<I", 0xE3A00004), struct.pack("<I", 0xE3A00003), "SBIconList maxIconRows 4 -> 3"),
    (0x4BAAC, struct.pack("<I", 0xE3A00004), struct.pack("<I", 0xE3A00003), "SBIconList maxIconColumns 4 -> 3"),
    (0x4BFBC, struct.pack("<I", 0xE3550003), struct.pack("<I", 0xE3550002), "SBIconList compactIconsInIconList wrap col > 2 (3 cols)"),
    (0x4DB0C, struct.pack("<d", 17.0), struct.pack("<d", 15.0), "SBIconList originForIconAtX:Y: leftInset 17.0 -> 15.0"),
]


def run(cmd, **kw):
    print("+", " ".join(str(c) for c in cmd))
    return subprocess.run(cmd, check=True, **kw)


def apply_patches(path: Path, patches):
    os.chmod(path, 0o755)
    data = bytearray(path.read_bytes())
    for off, old, new, desc in patches:
        cur = bytes(data[off : off + len(old)])
        if cur == new:
            print(f"  [already patched] {path.name} @0x{off:x}: {desc}")
            continue
        if cur != old:
            raise RuntimeError(
                f"{path} @0x{off:x} mismatch ({desc}): got {cur.hex()}, expected {old.hex()}"
            )
        data[off : off + len(old)] = new
        print(f"  [patched] {path.name} @0x{off:x}: {desc}")
    path.write_bytes(data)
    os.chmod(path, 0o755)


def attach_dmg(path: Path, readonly: bool = False, raw: bool = False):
    cmd = ["hdiutil", "attach", "-nobrowse"]
    if readonly:
        cmd.append("-readonly")
    if raw:
        cmd += ["-imagekey", "diskimage-class=CRawDiskImage"]
    cmd.append(str(path))
    out = subprocess.check_output(cmd).decode()
    for line in out.splitlines():
        if "/Volumes/" in line:
            parts = line.split("\t")
            dev = parts[0].strip()
            mnt = parts[-1].strip()
            return dev, Path(mnt)
    raise RuntimeError(f"Failed to attach {path}:\n{out}")


def detach_dmg(mnt: Path):
    subprocess.run(["hdiutil", "detach", str(mnt)], check=False)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ipsw", type=Path,
                    default=default_ipsw_path(REPO, "iPod1,1_1.1.5_4B1_Restore.ipsw"),
                    help="Path to iPod1,1_1.1.5_4B1_Restore.ipsw (auto-downloaded if missing)")
    ap.add_argument("--out", type=Path, required=True, help="Output raw HFSX rootfs image path")
    ap.add_argument("--size-mb", type=int, default=350, help="Raw HFSX image size in MiB (default: 350)")
    ap.add_argument("--dec-dmg", type=Path, default=None, help="Optional pre-decrypted 018-3755-1.dmg cache")
    args = ap.parse_args()

    vfdecrypt = BUILD / "vfdecrypt"
    if not vfdecrypt.exists():
        run(["make", "-C", str(REPO / "n31"), str(vfdecrypt)])

    with tempfile.TemporaryDirectory(prefix="n31_ios1_") as tmpdir:
        tmp = Path(tmpdir)
        dec_dmg = args.dec_dmg
        if dec_dmg is None or not dec_dmg.exists():
            ipsw = ensure_ipsw(args.ipsw, IPSW_URL)
            enc_dmg = tmp / ROOTFS_DMG_NAME
            print(f"Extracting {ROOTFS_DMG_NAME} from {ipsw}...")
            with zipfile.ZipFile(ipsw, "r") as zf:
                with zf.open(ROOTFS_DMG_NAME) as src, open(enc_dmg, "wb") as dst:
                    shutil.copyfileobj(src, dst)
            dec_dmg = tmp / "rootfs_dec.dmg"
            run([str(vfdecrypt), str(enc_dmg), str(dec_dmg), ROOTFS_VFDECRYPT_KEY])

        # Create raw HFSX image
        args.out.parent.mkdir(parents=True, exist_ok=True)
        if args.out.exists():
            args.out.unlink()
        with open(args.out, "wb") as f:
            f.truncate(args.size_mb * 1024 * 1024)

        raw_dev = subprocess.check_output(
            ["hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", str(args.out)]
        ).decode().strip().split()[0]
        try:
            run(["newfs_hfs", "-s", "-v", "N31_iOS115", "-b", "4096", raw_dev])
        finally:
            subprocess.run(["hdiutil", "detach", raw_dev], check=True)

        _, src_mnt = attach_dmg(dec_dmg, readonly=True)
        _, dst_mnt = attach_dmg(args.out, readonly=False, raw=True)
        try:
            print(f"Copying rootfs {src_mnt} -> {dst_mnt}...")
            run(["ditto", "--noqtn", "--nohfsCompression", "--nopreserveHFSCompression", str(src_mnt), str(dst_mnt)])

            # Ensure standard writable directories exist
            for d in [
                "private/var/run",
                "private/var/run/lockdown",
                "private/var/tmp",
                "private/var/logs",
                "private/var/root/Library/Lockdown",
                "private/var/root/Library/Preferences",
                "private/var/mobile/Library/Preferences",
                "private/var/mobile/Library/SpringBoard",
                "private/var/mobile/Library/Caches",
                "private/var/mobile/Media",
                "dev",
                "mnt",
            ]:
                (dst_mnt / d).mkdir(parents=True, exist_ok=True)
            os.chmod(dst_mnt / "private/var/tmp", 0o1777)

            # 1. /etc/fstab
            (dst_mnt / "private/etc/fstab").write_text("/dev/disk0 / hfs rw,noatime 0 0\n")

            # 2. Binary patches
            apply_patches(dst_mnt / "usr/lib/dyld", DYLD_PATCHES)
            apply_patches(
                dst_mnt / "System/Library/Frameworks/GraphicsServices.framework/GraphicsServices",
                GRAPHICSSERVICES_PATCHES,
            )
            apply_patches(
                dst_mnt / "System/Library/Frameworks/IOKit.framework/IOKit",
                IOKIT_PATCHES,
            )
            apply_patches(dst_mnt / "usr/libexec/lockdownd", LOCKDOWND_PATCHES)

            # 3. Pre-populate Lockdown activation
            with open(dst_mnt / "private/var/root/Library/Lockdown/data_ark.plist", "wb") as f:
                plistlib.dump(
                    {
                        "com.apple.mobile.lockdown_cache-ActivationState": "Activated",
                        "com.apple.mobile.lockdown_cache-ActivationStateAcknowledged": True,
                        "-ActivationState": "Activated",
                        "-ActivationStateAcknowledged": True,
                        "-BrickState": False,
                    },
                    f,
                )

            # 4. Prune heavy/noisy LaunchDaemons
            ld_dir = dst_mnt / "System/Library/LaunchDaemons"
            removed = 0
            for p in list(ld_dir.glob("*.plist")):
                if p.name not in KEPT_LAUNCH_DAEMONS and not n31_media_sync.is_sync_daemon_plist(p.name):
                    p.unlink()
                    removed += 1
            print(f"Pruned {removed} LaunchDaemons; kept {sorted(p.name for p in ld_dir.glob('*.plist'))}")

            # 4b. Install iOS 1/2-compatible libn31ui_ios2.dylib for Slide to Unlock scaling,
            # Settings -> Zoom & Advanced panes, Skip Lock Screen, Screenshot Mode, and N31TestCtl.
            n31ui_bin = BUILD / "libn31ui_ios2.dylib"
            n31ui_src = REPO / "n31/tools/n31_ui_tweak.c"
            if not n31ui_bin.exists() or (n31ui_src.exists() and n31ui_bin.stat().st_mtime < n31ui_src.stat().st_mtime):
                run(["make", "-C", str(REPO / "n31"), str(n31ui_bin)])
            if n31ui_bin.exists():
                ui_dst = dst_mnt / "usr/lib/libn31ui.dylib"
                shutil.copyfile(n31ui_bin, ui_dst)
                os.chmod(ui_dst, 0o755)
                sb_ld = ld_dir / "com.apple.SpringBoard.plist"
                if sb_ld.exists():
                    with open(sb_ld, "rb") as f:
                        sb_pl = plistlib.load(f)
                    env = sb_pl.setdefault("EnvironmentVariables", {})
                    env["N31_NATIVE_240"] = "1"
                    env["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libn31ui.dylib"
                    with open(sb_ld, "wb") as f:
                        plistlib.dump(sb_pl, f, fmt=plistlib.FMT_BINARY)
                    print("Installed /usr/lib/libn31ui.dylib + SpringBoard EnvironmentVariables")

            # 5. Unlock disabled apps + add N72 platform to UIRoleInfo
            apps_dir = dst_mnt / "Applications"
            for app_dir in sorted(apps_dir.glob("*.app")):
                ip = app_dir / "Info.plist"
                if not ip.exists():
                    continue
                with open(ip, "rb") as f:
                    pl = plistlib.load(f)
                changed = False
                if pl.get("disabled"):
                    del pl["disabled"]
                    changed = True
                if "UIRoleInfo" in pl:
                    for entry in pl["UIRoleInfo"]:
                        plats = entry.get("Platforms", [])
                        if "N45" in plats and "N72" not in plats:
                            plats.append("N72")
                            changed = True
                if changed:
                    with open(ip, "wb") as f:
                        plistlib.dump(pl, f, fmt=plistlib.FMT_BINARY)
                    print(f"  Updated {app_dir.name}/Info.plist")

            # 6. SpringBoard binary 3x3 grid patch + N72AP/N31AP.plist (allFeatures + 3x3 grid + 3-icon Dock)
            sb_dir = dst_mnt / "System/Library/CoreServices/SpringBoard.app"
            apply_patches(sb_dir / "SpringBoard", SPRINGBOARD_PATCHES)
            with open(sb_dir / "N45AP.plist", "rb") as f:
                sb_cfg = plistlib.load(f)
            sb_cfg.setdefault("capabilities", {})["allFeatures"] = True
            sb_cfg["iconState"] = {
                "buttonBar": {
                    "iconMatrix": [[
                        {"displayIdentifier": "com.apple.mobileipod-AudioPlayer"},
                        {"displayIdentifier": "com.apple.mobilesafari"},
                        {"displayIdentifier": "com.apple.mobileipod-VideoPlayer"},
                    ]]
                },
                "iconLists": [
                    {
                        "iconMatrix": [
                            [
                                {"displayIdentifier": "com.apple.mobilecal"},
                                {"displayIdentifier": "com.apple.mobileslideshow-Photos"},
                                {"displayIdentifier": "com.apple.MobileAddressBook"},
                            ],
                            [
                                {"displayIdentifier": "com.apple.mobiletimer"},
                                {"displayIdentifier": "com.apple.calculator"},
                                {"displayIdentifier": "com.apple.Preferences"},
                            ],
                            [
                                {"displayIdentifier": "com.apple.youtube"},
                                {"displayIdentifier": "com.apple.MobileStore"},
                            ],
                        ]
                    },
                ],
            }
            for name in ("N45AP.plist", "N72AP.plist", "N31AP.plist"):
                with open(sb_dir / name, "wb") as f:
                    plistlib.dump(sb_cfg, f, fmt=plistlib.FMT_BINARY)
            print("Configured SpringBoard N72AP/N31AP/N45AP.plist (full 3x3 + 3-icon Dock)")

            # 7. SpringBoard preferences (disable auto-lock and first-run reorder alert)
            sb_prefs = {
                "SBAutoLockTime": -1,
                "SBDidShowReorderAlert": True,
                "SBDidShowReorderText": True,
            }
            for pref_dir in (
                dst_mnt / "private/var/mobile/Library/Preferences",
                dst_mnt / "private/var/root/Library/Preferences",
            ):
                with open(pref_dir / "com.apple.springboard.plist", "wb") as f:
                    plistlib.dump(sb_prefs, f, fmt=plistlib.FMT_BINARY)

            # 5b. Patch MusicLibrary.framework hash58 check so synced/sample iTunesDB loads cleanly
            ml_bin = dst_mnt / "System/Library/Frameworks/MusicLibrary.framework/MusicLibrary"
            if ml_bin.exists():
                ml_data = bytearray(ml_bin.read_bytes())
                off = 0x338B8
                orig, repl = bytes.fromhex("9f00009a"), bytes.fromhex("9f0000ea")
                if bytes(ml_data[off:off + 4]) == orig:
                    ml_data[off:off + 4] = repl
                    ml_bin.write_bytes(ml_data)
                    print("Patched MusicLibrary hash58 validation bypass @ 0x338b8")

            # 5c. Install pure static ARMv6 BlueTool + BCM2076B1 PatchRAM for iOS 1 Bluetooth
            bt_static = BUILD / "n31_bluetool_static"
            if not bt_static.exists():
                bt_src = REPO / "n31/tools/n31_bluetool.c"
                bt_obj = BUILD / "n31_bluetool_s.o"
                ld64 = BUILD / "ld64/bin/arm-apple-darwin11-ld"
                if bt_src.exists() and ld64.exists():
                    run(["clang", "-target", "armv6-apple-ios4.0", "-O2", "-fno-builtin", "-fno-stack-protector", "-c", str(bt_src), "-o", str(bt_obj)])
                    run([str(ld64), "-arch", "armv6", "-static", "-e", "__start", str(bt_obj), "-o", str(bt_static)])
            if bt_static.exists():
                shutil.copyfile(bt_static, dst_mnt / "usr/sbin/BlueTool")
                os.chmod(dst_mnt / "usr/sbin/BlueTool", 0o755)
            hcd_src = REPO / "n31/firmware/bcm2076b1_patchram.hcd"
            if not hcd_src.is_file():
                hcd_src = BUILD / "firmware/bcm2076b1_patchram.hcd"
            if hcd_src.is_file():
                fw_dir = dst_mnt / "usr/share/firmware/bluetooth"
                fw_dir.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(hcd_src, fw_dir / "bcm2076b1_patchram.hcd")

            n31_media_sync.configure_sync_and_media(dst_mnt, 1)

            run(["sync"])
        finally:
            detach_dmg(dst_mnt)
            detach_dmg(src_mnt)

        print("Fixing HFS+ catalog UIDs/GIDs (root/mobile) & enabling journaling...")
        run([sys.executable, str(REPO / "n31/tools/hfs_fix_owners.py"), str(args.out)])
        raw_dev = subprocess.check_output(
            ["hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", str(args.out)]
        ).decode().strip().split()[0]
        j_mnt = tmp / "j_mnt"
        j_mnt.mkdir(exist_ok=True)
        try:
            run(["fsck_hfs", "-fy", raw_dev])
            run(["diskutil", "mount", "-mountPoint", str(j_mnt), raw_dev])
            run(["diskutil", "enableJournal", str(j_mnt)])
            run(["diskutil", "unmount", str(j_mnt)])
            run(["fsck_hfs", "-fn", raw_dev])
        finally:
            subprocess.run(["hdiutil", "detach", raw_dev], check=False)

    print(f"SUCCESS: Built {args.out} ({args.out.stat().st_size // (1024 * 1024)} MiB)")


if __name__ == "__main__":
    main()
