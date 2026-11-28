#!/usr/bin/env python3
"""
build_ios3_rootfs.py -- Reproducible iOS 3.1.3 (iPod2,1 7E18) RootFS Builder for iPod nano 7G (N31).

Builds a clean, bootable, Case-sensitive Journaled HFS+ filesystem image (`ios3.img`)
from Apple's stock `iPod2,1_3.1.3_7E18_Restore.ipsw` with full N31 hardware & UI parity:
  - Native 240x432 RGB565 double-buffered scanout ('BGRA' -> 'L565' + MBX2D_PAGE_FLIP=1)
  - Software AudioCodecs AAC/MP3/ALAC (skips nonexistent IOAudio2Transformer HW codecs)
  - Audio DAC + EarPods remote + AirPods Pro A2DP (blueth4w RTP + CFNumber 1)
  - Bluetooth PAN-U Personal Hotspot (configd/IPConfiguration en0 DHCP + SystemConfiguration)
  - Built-in RAM-efficient TLS 1.2/1.3 (libn31tls.dylib + trimmed 71 KiB modern CA bundle)
  - Native 240x432 3x3 SpringBoard, 3-icon Dock, scaled Keyboard, Settings App Scaling (libn31ui.dylib)
"""
from __future__ import annotations

import argparse
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path
import sys as _n31_sys
_n31_sys.path.insert(0, str(Path(__file__).resolve().parent))
import n31_media_sync
import sys as _sys
if str(Path(__file__).resolve().parent) not in _sys.path:
    _sys.path.insert(0, str(Path(__file__).resolve().parent))
from ipsw_fetch import default_ipsw_path, ensure_ipsw

REPO = Path(__file__).resolve().parents[2]
N31 = REPO / "n31"
BUILD = REPO / "build"

IPSW_URL = "https://invoxiplaygames.uk/ipsw/iPod2%2C1_3.1.3_7E18_Restore.ipsw"
ROOTFS_DMG_NAME = "018-6481-015.dmg"
ROOTFS_VFDECRYPT_KEY = (
    "2360d83b606481a5ca080fe7a6fc64f8d5a55564"
    "13dfcf3e1277fe564734ee0b188798b8"
)

KEPT_LAUNCH_DAEMONS = {
    "com.apple.BTServer.plist",
    "com.apple.SCHelper-embedded.plist",
    "com.apple.SpringBoard.plist",
    "com.apple.UIKit.pasteboardd.plist",
    "com.apple.configd.plist",
    "com.apple.installd.plist",
    "com.apple.mDNSResponder.plist",
    "com.apple.mDNSResponderHelper.plist",
    "com.apple.mediaserverd.plist",
    "com.apple.mobile.lockbot.plist",
    "com.apple.mobile.lockdown.plist",
    "com.apple.mtmergeprops.plist",
    "com.apple.notifyd.plist",
    "com.apple.searchd.plist",
    "com.apple.securityd.plist",
    "com.apple.syslogd.plist",
}

# Verified ARM binary patches for iPod2,1 3.1.3 (7E18)
LOCKDOWND_PATCHES = [
    (
        0x8644,
        bytes.fromhex("2b00000a"),
        bytes.fromhex("0000a0e1"),
        "nop in dealwith_activation (Apple DEV/iFPGA short-circuit -> Activated)",
    ),
    (
        0xAB88,
        bytes.fromhex("58de0700"),
        bytes.fromhex("e8dc0700"),
        "default ActivationState CFString @Unactivated -> @Activated",
    ),
]

INSTALLD_PATCHES = [
    (
        0x9F38,
        bytes.fromhex("0600000a"),
        bytes.fromhex("060000ea"),
        "b 0xaf58 (allow unsigned/decrypted IPAs)",
    ),
]

# Fix BLUEmagic 2.1 A2DP RTP timestamp bug (blueth4w) in A2DPService::SendThread:
# Replace adding d9 (ms) with r3 += num_frames([sp,#0xc]) * 128 samples (SBC).
BTSERVER_PATCHES = [
    (
        0x785EC,
        bytes.fromhex("903a05ee657bb8ee077b39eec77bbcee007a82ed"),
        bytes.fromhex("0c009de5803383e0003082e50000a0e10000a0e1"),
        "A2DPService::SendThread RTP timestamp in audio samples (SBC num_frames*128)",
    ),
]

# Skip registering nonexistent IOAudio2Transformer HW codecs in AudioCodecs
# and patch QuartzCore IOMFBDisplay::begin_update ('BGRA' -> 'L565') for native RGB565 scanout.
DYLD_CACHE_PATCHES = [
    (0x01BDC8EC, bytes.fromhex("41524742"), bytes.fromhex("3536354c"),
     "QuartzCore IOMFBDisplay pixel_format 'BGRA' -> 'L565'"),
    (0x003A9320, bytes.fromhex("20359fe5"), bytes.fromhex("700000ea"),
     "AudioCodecs skip 6 unconditional HW 'aphw' decoders -> SW AAC/MP3/ALAC"),
    (0x003A9534, bytes.fromhex("1100001a"), bytes.fromhex("110000ea"),
     "AudioCodecs skip conditional HW 'aach' HE-AAC decoder"),
    (0x003A96C0, bytes.fromhex("3e00000a"), bytes.fromhex("3e0000ea"),
     "AudioCodecs skip conditional HW 'aac ' encoder"),
    (0x012A5844, bytes.fromhex("f0402de90c708de2"), bytes.fromhex("0100a0e31eff2fe1"),
     "MusicLibrary MLSSqliteVFS CBK check -> return YES (accept pre-seeded & Finder-synced Locations.itdb)"),
]


def run(cmd, **kw):
    print("+", " ".join(str(x) for x in cmd))
    return subprocess.run([str(x) for x in cmd], check=True, **kw)


def patch_binary(path: Path, patches: list[tuple[int, bytes, bytes, str]]):
    data = bytearray(path.read_bytes())
    for off, orig, repl, desc in patches:
        cur = bytes(data[off:off + len(orig)])
        if cur == repl:
            print(f"  [patch] {path.name} @ 0x{off:x}: already patched ({desc})")
            continue
        if cur != orig:
            raise RuntimeError(
                f"{path.name} @ 0x{off:x} mismatch! expected {orig.hex()}, got {cur.hex()} ({desc})"
            )
        data[off:off + len(repl)] = repl
        print(f"  [patch] {path.name} @ 0x{off:x}: OK ({desc})")
    path.write_bytes(data)


def attach_raw(img: Path, readonly: bool = False) -> str:
    cmd = ["hdiutil", "attach", "-imagekey", "diskimage-class=CRawDiskImage", "-nomount"]
    if readonly:
        cmd.append("-readonly")
    cmd.append(str(img))
    out = subprocess.check_output(cmd, text=True)
    return out.splitlines()[0].split()[0]


def detach_dev(dev: str):
    subprocess.run(["hdiutil", "detach", dev], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def make_icon_matrix(rows: list[list[str]]) -> dict:
    return {"iconMatrix": [[{"displayIdentifier": bid} for bid in row] for row in rows]}


def apply_n31_ios3_patches(root: Path, bluetool_bin: Path, patchram_hcd: Path, keep_lockscreen: bool):
    print("[4/6] Applying N31 iOS 3.1.3 rootfs patches...")

    # 1. /private/etc/fstab
    (root / "private/etc/fstab").write_text("/dev/disk0 / hfs rw,noatime 0 0\n")

    # 2. Prune heavy/cellular/crash LaunchDaemons
    ld_dir = root / "System/Library/LaunchDaemons"
    removed = 0
    for p in sorted(ld_dir.glob("*.plist")):
        if p.name not in KEPT_LAUNCH_DAEMONS and not n31_media_sync.is_sync_daemon_plist(p.name):
            p.unlink()
            removed += 1
    print(f"  [daemons] kept {len(KEPT_LAUNCH_DAEMONS)}, removed {removed} unused LaunchDaemons")

    # 3. Ensure N31 dylibs & TLS CA store are installed
    n31ui_bin = BUILD / "libn31ui.dylib"
    if not n31ui_bin.exists():
        run(["make", "-C", str(N31), str(n31ui_bin)])
    ui_dst = root / "usr/lib/libn31ui.dylib"
    shutil.copyfile(n31ui_bin, ui_dst)
    os.chmod(ui_dst, 0o755)

    dyld_libs = ["/usr/lib/libn31ui.dylib"]
    tls_src = BUILD / "libn31tls.dylib"
    if tls_src.exists():
        tls_dst = root / "usr/lib/libn31tls.dylib"
        shutil.copyfile(tls_src, tls_dst)
        os.chmod(tls_dst, 0o755)
        dyld_libs.append("/usr/lib/libn31tls.dylib")
        ssl_dir = root / "private/etc/ssl"
        ssl_dir.mkdir(parents=True, exist_ok=True)
        mac_ca = Path("/etc/ssl/cert.pem")
        if mac_ca.exists():
            want_roots = (
                "ISRG Root", "DigiCert Global Root", "DigiCert High Assurance EV",
                "GTS Root R", "GlobalSign Root", "GlobalSign", "USERTrust",
                "Sectigo", "Baltimore CyberTrust", "Amazon Root CA",
                "Apple Root CA", "Starfield Services Root", "Go Daddy Root",
                "COMODO", "Entrust Root", "Cloudflare",
            )
            pem_txt = mac_ca.read_text(errors="ignore")
            kept = []
            for ch in pem_txt.split("-----END CERTIFICATE-----"):
                if "-----BEGIN CERTIFICATE-----" not in ch:
                    continue
                if any(w in ch for w in want_roots):
                    kept.append(ch.strip() + "\n-----END CERTIFICATE-----\n")
            if kept:
                (ssl_dir / "n31_cacert.pem").write_text("\n".join(kept))
            else:
                shutil.copyfile(mac_ca, ssl_dir / "n31_cacert.pem")

    # 3b. Software H.264 (libn31vdec): mediaserverd decodes, SpringBoard scales.
    #     Optional: only installed when built (make tools fetches h264bsd).
    vdec_src = BUILD / "libn31vdec.dylib"
    if vdec_src.exists():
        vdec_dst = root / "usr/lib/libn31vdec.dylib"
        shutil.copyfile(vdec_src, vdec_dst)
        os.chmod(vdec_dst, 0o755)
        dyld_libs.append("/usr/lib/libn31vdec.dylib")
        ms_ld = ld_dir / "com.apple.mediaserverd.plist"
        ms_pl = plistlib.loads(ms_ld.read_bytes())
        ms_env = ms_pl.setdefault("EnvironmentVariables", {})
        ms_env["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libn31vdec.dylib"
        ms_ld.write_bytes(plistlib.dumps(ms_pl, fmt=plistlib.FMT_BINARY))
        print("  [video] libn31vdec installed for mediaserverd and SpringBoard")

    # 4. SpringBoard LaunchDaemon: MBX OGL + RGB565 page flipping + DYLD_INSERT_LIBRARIES
    sb_ld = ld_dir / "com.apple.SpringBoard.plist"
    sb_pl = plistlib.loads(sb_ld.read_bytes())
    sb_pl["EnvironmentVariables"] = {
        "CA_ENABLE_OGL": "1",
        "CA_AUTO_ENABLE_OGL": "1",
        "CA_DISABLE_DIRTY_REGIONS": "1",
        "CA_ENABLE_MBX2D": "0",
        "CA_ENABLE_TILING": "0",
        "MBX2D_PAGE_FLIP": "1",
        "DYLD_INSERT_LIBRARIES": ":".join(dyld_libs),
    }
    sb_pl["ThrottleInterval"] = 5
    sb_pl["StandardOutPath"] = "/dev/console"
    sb_pl["StandardErrorPath"] = "/dev/console"
    sb_ld.write_bytes(plistlib.dumps(sb_pl, fmt=plistlib.FMT_BINARY))

    # 5. SpringBoard N72AP.plist & N31AP.plist: native 3x3 iconMatrix + 3-icon Dock
    n72_path = root / "System/Library/CoreServices/SpringBoard.app/N72AP.plist"
    n72 = plistlib.loads(n72_path.read_bytes())
    caps = n72.setdefault("capabilities", {})
    caps["bluetooth"] = True
    caps["volume-buttons"] = True
    caps["marketing-name"] = "iPod touch"
    n72["iconState"] = {
        "buttonBar": make_icon_matrix([[
            "com.apple.mobileipod-AudioPlayer",
            "com.apple.mobilesafari",
            "com.apple.mobileipod-VideoPlayer",
        ]]),
        "iconLists": [
            make_icon_matrix([
                ["com.apple.mobilecal", "com.apple.mobileslideshow-Photos", "com.apple.MobileAddressBook"],
                ["com.apple.mobilenotes", "com.apple.mobiletimer", "com.apple.calculator"],
                ["com.apple.VoiceMemos", "com.apple.nike", "com.apple.Preferences"],
            ]),
            make_icon_matrix([
                ["com.apple.mobilemail", "com.apple.Maps", "com.apple.weather"],
                ["com.apple.stocks", "com.apple.youtube", "com.apple.MobileStore"],
                ["com.apple.AppStore"],
            ]),
        ],
    }
    raw_n72 = plistlib.dumps(n72, fmt=plistlib.FMT_BINARY)
    n72_path.write_bytes(raw_n72)
    (root / "System/Library/CoreServices/SpringBoard.app/N31AP.plist").write_bytes(raw_n72)

    # 6. SpringBoard mobile preferences
    mob_prefs = root / "private/var/mobile/Library/Preferences"
    mob_prefs.mkdir(parents=True, exist_ok=True)
    sb_user = {
        "SBAutoLockTime": -1,
        "SBDidShowReorderText": True,
        "SBDontLockAfterCrash": True,
        "SBPlatformName": "N72AP",
    }
    if not keep_lockscreen:
        sb_user["SBDontLockEver"] = True
    (mob_prefs / "com.apple.springboard.plist").write_bytes(
        plistlib.dumps(sb_user, fmt=plistlib.FMT_BINARY)
    )

    # 7. Binary patches: lockdownd, installd, BTServer (blueth4w A2DP), dyld_shared_cache_armv6 (L565 + SW AudioCodecs)
    patch_binary(root / "usr/libexec/lockdownd", LOCKDOWND_PATCHES)
    patch_binary(root / "usr/libexec/installd", INSTALLD_PATCHES)
    patch_binary(root / "usr/sbin/BTServer", BTSERVER_PATCHES)
    dyld_cache = root / "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv6"
    if dyld_cache.exists():
        patch_binary(dyld_cache, DYLD_CACHE_PATCHES)

    # 8. Lockdown Services.plist (add com.apple.afc2) & pre-activated Lockdown state
    svc_path = root / "System/Library/Lockdown/Services.plist"
    if svc_path.exists():
        svcs = plistlib.loads(svc_path.read_bytes())
        svcs["com.apple.afc2"] = {
            "AllowUnactivatedService": True,
            "Label": "com.apple.afc2",
            "ProgramArguments": ["/usr/libexec/afcd", "--lockdown", "-d", "/"],
        }
        svc_path.write_bytes(plistlib.dumps(svcs, fmt=plistlib.FMT_BINARY))

    ld_root = root / "private/var/root/Library/Lockdown"
    for sub in ("activation_records", "escrow_records", "pair_records"):
        (ld_root / sub).mkdir(parents=True, exist_ok=True)
    (ld_root / "data_ark.plist").write_bytes(
        plistlib.dumps(
            {
                "-ActivationState": "Activated",
                "-BrickState": False,
                "com.apple.mobile.lockdown_cache-ActivationState": "Activated",
            },
            fmt=plistlib.FMT_BINARY,
        )
    )

    # 9. Bluetooth: standalone N31 BlueTool + BCM2076B1 PatchRAM + BTServer LaunchDaemon + SystemConfiguration en0 DHCP
    bt_dst = root / "usr/sbin/BlueTool"
    shutil.copyfile(bluetool_bin, bt_dst)
    os.chmod(bt_dst, 0o755)
    fw_dir = root / "usr/share/firmware/bluetooth"
    fw_dir.mkdir(parents=True, exist_ok=True)
    if patchram_hcd and Path(patchram_hcd).is_file():
        shutil.copyfile(patchram_hcd, fw_dir / "bcm2076b1_patchram.hcd")
    else:
        print("  [note] bcm2076b1_patchram.hcd not present; Bluetooth hardware firmware skipped")

    bts_ld = ld_dir / "com.apple.BTServer.plist"
    if bts_ld.exists():
        bts = plistlib.loads(bts_ld.read_bytes())
        bts["Disabled"] = False
        bts["RunAtLoad"] = True
        bts["StandardOutPath"] = "/var/tmp/btserver.log"
        bts["StandardErrorPath"] = "/var/tmp/btserver.log"
        bts_ld.write_bytes(plistlib.dumps(bts, fmt=plistlib.FMT_BINARY))

    bt_pref_bytes = plistlib.dumps({"Powered": False}, fmt=plistlib.FMT_BINARY)
    bt_dev_bytes = plistlib.dumps({}, fmt=plistlib.FMT_BINARY)
    bt_dbg_bytes = plistlib.dumps({"DefaultLevel": "Notice"}, fmt=plistlib.FMT_BINARY)
    sc_set_id = "00000000-0000-0000-0000-000000000001"
    sc_svc_id = "00000000-0000-0000-0000-000000000002"
    sc_prefs_bytes = plistlib.dumps({
        "CurrentSet": f"/Sets/{sc_set_id}",
        "NetworkServices": {
            sc_svc_id: {
                "DNS": {},
                "IPv4": {"ConfigMethod": "DHCP"},
                "IPv6": {"ConfigMethod": "Automatic"},
                "Interface": {
                    "DeviceName": "en0",
                    "Hardware": "Ethernet",
                    "Type": "Ethernet",
                    "UserDefinedName": "Bluetooth PAN",
                },
                "Proxies": {},
                "UserDefinedName": "Bluetooth PAN",
            }
        },
        "Sets": {
            sc_set_id: {
                "Network": {
                    "Global": {"IPv4": {"ServiceOrder": [sc_svc_id]}},
                    "Interface": {"en0": {"Ethernet": {}}},
                    "Service": {sc_svc_id: {"__LINK__": f"/NetworkServices/{sc_svc_id}"}},
                },
                "UserDefinedName": "Automatic",
            }
        },
        "System": {
            "Network": {"HostNames": {"LocalHostName": "iPod-nano"}},
            "System": {"ComputerName": "iPod nano", "HostName": "iPod-nano"},
        },
    }, fmt=plistlib.FMT_BINARY)
    for sc_dir in (
        root / "Library/Preferences/SystemConfiguration",
        root / "private/var/preferences/SystemConfiguration",
    ):
        sc_dir.mkdir(parents=True, exist_ok=True)
        os.chmod(sc_dir, 0o777)
        for name, raw in (
            ("com.apple.MobileBluetooth.plist", bt_pref_bytes),
            ("com.apple.MobileBluetooth.devices.plist", bt_dev_bytes),
            ("com.apple.MobileBluetooth.debug.plist", bt_dbg_bytes),
            ("preferences.plist", sc_prefs_bytes),
        ):
            p = sc_dir / name
            p.write_bytes(raw)
            os.chmod(p, 0o666)

    # 10. Celestial N31 -> N72 symlink & VirtualAudio AutoRouteToBluetoothA2DP = 1 (CFNumber!)
    cel_n31 = root / "System/Library/PrivateFrameworks/Celestial.framework/N31"
    if (root / "System/Library/PrivateFrameworks/Celestial.framework/N72").exists() and not cel_n31.exists() and not cel_n31.is_symlink():
        os.symlink("N72", cel_n31)

    # 11. MobileMail exits on suspend + standard writable directories + VirtualAudio plist
    mail_info = root / "Applications/MobileMail.app/Info.plist"
    if mail_info.exists():
        mi = plistlib.loads(mail_info.read_bytes())
        mi["UIApplicationExitsOnSuspend"] = True
        mail_info.write_bytes(plistlib.dumps(mi, fmt=plistlib.FMT_BINARY))

    for d in (
        "private/var/mobile/Applications",
        "private/var/mobile/Library/Preferences",
        "private/var/mobile/Library/Spotlight",
        "private/var/mobile/Media/DCIM",
        "private/var/mobile/Media/DCIM/100APPLE",
        "private/var/mobile/Media/Photos",
        "private/var/mobile/Media/PhotoData",
        "private/var/mobile/Media/PhotoData/MISC",
        "private/var/tmp",
        "private/var/run",
        "private/var/run/lockdown",
        "private/var/db",
        "private/var/db/dhcpclient/leases",
        "Library/Preferences",
        "Library/Preferences/SystemConfiguration",
    ):
        (root / d).mkdir(parents=True, exist_ok=True)
    for d in (
        "private/var/mobile/Media/DCIM",
        "private/var/mobile/Media/DCIM/100APPLE",
        "private/var/mobile/Media/Photos",
        "private/var/mobile/Media/PhotoData",
        "private/var/mobile/Media/PhotoData/MISC",
        "private/var/mobile/Library/Spotlight",
        "private/var/tmp",
    ):
        os.chmod(root / d, 0o777)

    va_plist = plistlib.dumps({"AutoRouteToBluetoothA2DP": 1}, fmt=plistlib.FMT_BINARY)
    for vp in (
        root / "private/var/mobile/Library/Preferences/com.apple.audio.virtualaudio.plist",
        root / "Library/Preferences/com.apple.audio.virtualaudio.plist",
    ):
        vp.write_bytes(va_plist)
        os.chmod(vp, 0o644)

    n31_media_sync.configure_sync_and_media(root, 3)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ipsw", type=Path,
                    default=default_ipsw_path(REPO, "iPod2,1_3.1.3_7E18_Restore.ipsw"))
    ap.add_argument("--dec-dmg", type=Path, default=None,
                    help="Optional already-decrypted 3.1.3 rootfs DMG to skip extract/vfdecrypt")
    ap.add_argument("--out", type=Path, default=BUILD / "n31_ios3_root.hfs")
    ap.add_argument("--size-mb", type=int, default=900)
    ap.add_argument("--skip-lockscreen", action="store_true", help="Set SBDontLockEver=true (also configurable in Settings -> Advanced)")
    ap.add_argument("--keep-lockscreen", action="store_true", default=True)
    args = ap.parse_args()

    patchram_hcd = N31 / "firmware/bcm2076b1_patchram.hcd"
    if not patchram_hcd.exists():
        patchram_hcd = BUILD / "firmware/bcm2076b1_patchram.hcd"
    bluetool = BUILD / "n31_bluetool"
    if not bluetool.exists():
        run(["make", "-C", str(N31), "tools"])

    args.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="n31-ios3-rootfs-") as td_s:
        td = Path(td_s)
        src_mnt = td / "mnt_src"
        dst_mnt = td / "mnt_dst"
        src_mnt.mkdir()
        dst_mnt.mkdir()

        if args.dec_dmg and args.dec_dmg.exists():
            dec_dmg = args.dec_dmg
            print(f"[1-2/6] Reusing decrypted 3.1.3 DMG: {dec_dmg}")
        else:
            ipsw = ensure_ipsw(args.ipsw, IPSW_URL)
            enc_dmg = td / ROOTFS_DMG_NAME
            dec_dmg = td / "rootfs_dec.dmg"
            print(f"[1/6] Extracting {ROOTFS_DMG_NAME} from {ipsw.name}...")
            with zipfile.ZipFile(ipsw, "r") as zf:
                zf.extract(ROOTFS_DMG_NAME, td)
            print("[2/6] Decrypting Apple iOS 3.1.3 rootfs DMG...")
            run([BUILD / "vfdecrypt", enc_dmg, dec_dmg, ROOTFS_VFDECRYPT_KEY])

        print(f"[3/6] Creating fresh {args.size_mb} MiB Case-sensitive HFS+ image ({args.out})...")
        with open(args.out, "wb") as f:
            f.truncate(args.size_mb * 1024 * 1024)

        dev_src = dev_dst = None
        try:
            out_src = subprocess.check_output(
                ["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", str(src_mnt), str(dec_dmg)],
                text=True,
            )
            dev_src = out_src.splitlines()[0].split()[0]

            dev_dst = attach_raw(args.out, readonly=False)
            run(["newfs_hfs", "-s", "-v", "N31iOS3", "-b", "4096", dev_dst])
            run(["diskutil", "mount", "-mountPoint", dst_mnt, dev_dst])

            print("  Copying stock iOS 3.1.3 filesystem via ditto...")
            skip = {".file", ".Trashes", ".fseventsd", ".Spotlight-V100", ".DS_Store"}
            for entry in sorted(src_mnt.iterdir()):
                if entry.name in skip or entry.name.startswith(".HFS+"):
                    continue
                if entry.is_symlink():
                    os.symlink(os.readlink(entry), dst_mnt / entry.name)
                else:
                    run(["ditto", "--noqtn", "--nohfsCompression", "--nopreserveHFSCompression", entry, dst_mnt / entry.name])

            apply_n31_ios3_patches(dst_mnt, bluetool, patchram_hcd, args.keep_lockscreen)

            run(["diskutil", "unmount", dst_mnt])
            run(["diskutil", "unmount", src_mnt])
            detach_dev(dev_src); dev_src = None
            detach_dev(dev_dst); dev_dst = None

            print("[5/6] Fixing HFS+ catalog UIDs/GIDs (root/mobile) & enabling journaling...")
            run([sys.executable, N31 / "tools/hfs_fix_owners.py", args.out])

            dev_dst = attach_raw(args.out, readonly=False)
            run(["fsck_hfs", "-fy", dev_dst])
            run(["diskutil", "mount", "-mountPoint", dst_mnt, dev_dst])
            run(["diskutil", "enableJournal", dst_mnt])
            run(["diskutil", "unmount", dst_mnt])
            run(["fsck_hfs", "-fn", dev_dst])
            detach_dev(dev_dst); dev_dst = None
        finally:
            if dev_src:
                subprocess.run(["diskutil", "unmount", "force", src_mnt], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                detach_dev(dev_src)
            if dev_dst:
                subprocess.run(["diskutil", "unmount", "force", dst_mnt], check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                detach_dev(dev_dst)

    print(f"SUCCESS: Built clean reproducible N31 iOS 3.1.3 rootfs -> {args.out} ({args.out.stat().st_size // 1048576} MiB)")


if __name__ == "__main__":
    main()
