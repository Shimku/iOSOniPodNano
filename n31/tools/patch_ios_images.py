#!/usr/bin/env python3
"""Patch updated N31 userspace dylibs (libn31ui, libn31gles2) & lightweight fixes into iOS rootfs images.

Safely attaches each raw HFS+ image RW via hdiutil, updates dylibs matching that
release's ABI/install_name, applies lightweight config/daemon fixes, preserves 0755
permissions, and cleanly detaches + syncs.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys

REPO = Path(__file__).resolve().parent.parent.parent
BUILD = REPO / "build"


def detect_ver(name: str) -> str:
    low = name.lower()
    if "10" in low:
        return "10"
    if "4.3.5" in low or "435" in low:
        return "4.3.5"
    for v in ("9", "8", "7", "6", "5", "4", "3", "2", "1"):
        if f"ios {v}" in low or f"ios{v}" in low:
            return v
    return ""


def patch_one(img: Path) -> None:
    ver = detect_ver(img.name)
    is_ios12 = ver in ("1", "2")
    ui_src = BUILD / ("libn31ui_ios2.dylib" if is_ios12 else "libn31ui.dylib")
    gl_ios5 = BUILD / "libn31gles2.dylib"
    gl_ios6 = BUILD / "libn31gles2_ios6.dylib"

    out = subprocess.check_output(
        ["hdiutil", "attach", "-imagekey", "diskimage-class=CRawDiskImage",
         "-nobrowse", "-mountrandom", "/tmp", str(img)],
        text=True,
    )
    dev = out.splitlines()[0].split()[0]
    mp = Path(out.splitlines()[0].split("\t")[-1].strip())
    updated = []
    try:
        ui_dst = mp / "usr/lib/libn31ui.dylib"
        if (ui_dst.exists() or ver == "1") and ui_src.exists():
            ui_dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ui_src, ui_dst)
            os.chmod(ui_dst, 0o755)
            updated.append(f"libn31ui({ui_src.name})")

        # iOS 1: wire DYLD_INSERT_LIBRARIES + N31_NATIVE_240 into SpringBoard LaunchDaemon
        if ver == "1":
            sb_ld = mp / "System/Library/LaunchDaemons/com.apple.SpringBoard.plist"
            if sb_ld.exists():
                sb_pl = plistlib.loads(sb_ld.read_bytes())
                env = sb_pl.setdefault("EnvironmentVariables", {})
                if env.get("DYLD_INSERT_LIBRARIES") != "/usr/lib/libn31ui.dylib" or env.get("N31_NATIVE_240") != "1":
                    env["N31_NATIVE_240"] = "1"
                    env["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libn31ui.dylib"
                    sb_ld.write_bytes(plistlib.dumps(sb_pl, fmt=plistlib.FMT_BINARY))
                    updated.append("iOS1-SB-DYLD")

        # OpenGL ES 2.0 wrapper
        mbx_dir = mp / "System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle"
        if (mbx_dir / "MBXGLEngine_hw").exists():
            mbxgl = mbx_dir / "MBXGL"
            mbxeng = mbx_dir / "MBXGLEngine"
            if mbxgl.exists() and gl_ios6.exists():
                shutil.copyfile(gl_ios6, mbxgl)
                os.chmod(mbxgl, 0o755)
                updated.append("MBXGL")
                if mbxeng.exists():
                    shutil.copyfile(gl_ios6, mbxeng)
                    os.chmod(mbxeng, 0o755)
                    updated.append("MBXGLEngine(ios6)")
            elif mbxeng.exists() and gl_ios5.exists():
                shutil.copyfile(gl_ios5, mbxeng)
                os.chmod(mbxeng, 0o755)
                updated.append("MBXGLEngine(ios5)")

        # iOS 2: suppress first-boot "Edit Home Screen" reorder alert popup (SBDidShowReorderText)
        if ver == "2":
            sb_pref = mp / "private/var/mobile/Library/Preferences/com.apple.springboard.plist"
            if sb_pref.exists():
                rc_pl = subprocess.run(
                    ["plutil", "-replace", "SBDidShowReorderText", "-bool", "YES", str(sb_pref)],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                ).returncode
                if rc_pl == 0:
                    updated.append("iOS2-NoReorderAlert")

        # iOS 5/6/7: restore MobileMail SBMachServices so Mail doesn't crash on XPC listener init
        if ver in ("5", "6", "7"):
            mail_info = mp / "Applications/MobileMail.app/Info.plist"
            if mail_info.exists():
                mi = plistlib.loads(mail_info.read_bytes())
                if "SBMachServices" not in mi:
                    mi["SBMachServices"] = ["com.apple.mobilemail.services.xpc"]
                    mail_info.write_bytes(plistlib.dumps(mi, fmt=plistlib.FMT_BINARY))
                    updated.append("Mail-SBMachServices")

        # iOS 7: ensure Media/iTunes_Control/iTunes is writable + on-demand medialibraryd so Music opens cleanly
        if ver == "7":
            it_dir = mp / "private/var/mobile/Media/iTunes_Control/iTunes"
            it_dir.mkdir(parents=True, exist_ok=True)
            for p in (mp / "private/var/mobile/Media", mp / "private/var/mobile/Media/iTunes_Control", it_dir):
                os.chmod(p, 0o777)
            ml_bin = mp / "System/Library/PrivateFrameworks/MusicLibrary.framework/Support/medialibraryd"
            ml_ld = mp / "System/Library/LaunchDaemons/com.apple.medialibraryd.plist"
            if ml_bin.exists():
                ml_pl = {
                    "Label": "com.apple.medialibraryd",
                    "ProgramArguments": ["/System/Library/PrivateFrameworks/MusicLibrary.framework/Support/medialibraryd"],
                    "UserName": "mobile",
                    "RunAtLoad": True,
                    "KeepAlive": False,
                    "EnableTransactions": True,
                    "MachServices": {
                        "com.apple.medialibraryd": True,
                        "com.apple.medialibraryd.xpc": True,
                    },
                }
                ml_ld.write_bytes(plistlib.dumps(ml_pl, fmt=plistlib.FMT_BINARY))
                updated.append("iOS7-medialibraryd")
            updated.append("iOS7-MusicDir")

        # iOS 8: prune heavy CPU-spinning daemons (frees ~19 MiB RAM + 50% CPU!)
        if ver == "8":
            ld_dir = mp / "System/Library/LaunchDaemons"
            pruned8 = []
            for fn in (
                "com.apple.UserEventAgent-System.plist",
                "com.apple.mobile.lockdown.plist",
                "com.apple.mobileactivationd-iphoneos.plist",
            ):
                p = ld_dir / fn
                if p.exists():
                    p.unlink()
                    pruned8.append(fn)
            if pruned8:
                updated.append(f"iOS8-pruned({len(pruned8)})")

        # iOS 10: prune 7 MiB VideoSubscriberAccount Settings crasher & 30s-stall accessibility XPCs
        if ver == "10":
            pruned10 = 0
            for rel in (
                "System/Library/PreferenceBundles/VideoSubscriberAccountSettings.bundle",
                "System/Library/PreferenceBundles/VideoSubscriberAccountDeveloperSettings.bundle",
                "System/Library/Frameworks/VideoSubscriberAccount.framework/XPCServices",
                "System/Library/Frameworks/VideoSubscriberAccount.framework/Support/VideoSubscriberAccountBulletind",
                "System/Library/PrivateFrameworks/AccessibilityUtilities.framework/XPCServices",
            ):
                p = mp / rel
                if p.is_dir():
                    shutil.rmtree(p, ignore_errors=True)
                    pruned10 += 1
                elif p.is_file():
                    p.unlink(missing_ok=True)
                    pruned10 += 1
            if pruned10:
                updated.append(f"iOS10-pruned({pruned10})")

        print(f"  [patch] {img}: {', '.join(updated) if updated else 'no matching dylibs'}", flush=True)
    finally:
        subprocess.run(["sync"], check=False)
        rc = subprocess.run(["hdiutil", "detach", dev], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
        if rc != 0:
            subprocess.run(["hdiutil", "detach", "-force", dev], check=False)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("images", nargs="+", type=Path)
    args = ap.parse_args()
    for p in args.images:
        if not p.exists():
            print(f"  [skip] missing: {p}", flush=True)
            continue
        patch_one(p)
    subprocess.run(["sync"], check=False)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
