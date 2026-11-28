#!/usr/bin/env python3
"""Durable build, install, auto-launch, and persistent-log test harness for iOS.nanoapp.

Canonical source lives in NanoApps/apps/ios/ (SBID: hb.ios, part of NanoApps'
default pack). Supports zero-tap automated iteration cycles on USB-connected
iPod nano 7G (both HFS+ and FAT32 volumes):
  --build          Build NanoApps/apps/ios -> NanoApps/apps/ios/build/ios.{hbapp,reloc.elf}
  --install        Install/update <iPod>/Apps/iOS.nanoapp/ and <iPod>/iOS/xnu_ios.bin
  --launch         Real Home Screen auto-launch (.autolaunch=hb.ios + .nanoboot_autostart + eject)
  --auto-launch    Relocate & execute iOS.nanoapp over FastNano (no manual tapping!)
  --read-log       Read persistent bare-metal NBLG1234 DRAM logs after reboot
  --reboot-after   If iOS boots cleanly, reboot back to RetailOS after confirming XNU USB log
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import usb.core

N31 = Path(__file__).resolve().parent.parent
REPO = N31.parent
BUILD = REPO / "build"

sys.path.insert(0, str(N31 / "chainloader"))
sys.path.insert(0, str(N31 / "tools"))
from host_chainload import FastNano, FN_HEAP_ALLOC
import ipod_vol
import n31_usb_blk_server

NBLOG_SLOTS = (0x095F0000,)


def _nanoapps_dir(auto_clone: bool = True) -> Path:
    return ipod_vol.find_nanoapps_dir(REPO, auto_clone=auto_clone)


def _find_nanoapps_python(nanoapps: Path) -> str:
    venv_py = nanoapps / ".venv/bin/python"
    return str(venv_py) if venv_py.exists() else sys.executable


def build_ios_app(nanoapps: Path | None = None) -> tuple[Path, Path]:
    """Build NanoApps/apps/ios -> build/ios.{hbapp,reloc.elf}."""
    if nanoapps is None:
        nanoapps = _nanoapps_dir(auto_clone=True)
    ios_app_dir = nanoapps / "apps/ios"
    if not (ios_app_dir / "Makefile").is_file():
        raise RuntimeError(f"NanoApps iOS app not found at {ios_app_dir} (set NANOAPPS_DIR)")
    subprocess.run(
        ["make", "-C", str(ios_app_dir), f"PYTHON={_find_nanoapps_python(nanoapps)}", "all"],
        check=True,
    )
    hbapp = ios_app_dir / "build/ios.hbapp"
    elf = ios_app_dir / "build/ios.reloc.elf"
    if not hbapp.is_file() or not elf.is_file():
        raise RuntimeError("iOS.nanoapp build failed to produce ios.hbapp / ios.reloc.elf")
    return hbapp, elf


def install_ios_app(
    nanoapps: Path | None = None,
    disk_spec: str | None = None,
    install_kernel: bool = True,
    eject: bool = False,
    arm_launch: bool = False,
    arm_autostart_img: str | None = None,
) -> Path:
    """Package and install <iPod>/Apps/iOS.nanoapp/ and <iPod>/iOS/xnu_ios.bin cleanly."""
    if nanoapps is None:
        nanoapps = _nanoapps_dir(auto_clone=True)
    vol = ipod_vol.select_ipod_volume(
        disk_spec=disk_spec,
        prefer_with_ios=True,
        timeout=30.0,
        nanoapps_dir=nanoapps,
        interactive=True,
    )
    mount: Path = vol["mount"]

    with tempfile.TemporaryDirectory(prefix="ios-nanoapp-stage-") as td:
        stage = Path(td) / "stage"
        sys.path.insert(0, str(nanoapps / "tools"))
        import build_apps
        build_apps.main(["ios"], out=stage)
        staged_app = stage / "Apps" / "iOS.nanoapp"
        if not staged_app.is_dir():
            raise RuntimeError(f"Expected staged bundle at {staged_app}")

        apps_dir = mount / "Apps"
        apps_dir.mkdir(parents=True, exist_ok=True)
        for legacy in ("iOS 4.nanoapp", "iOS4.nanoapp"):
            lp = apps_dir / legacy
            if lp.exists():
                print(f"[install] Removing legacy {lp}", flush=True)
                shutil.rmtree(lp)

        app_dir = apps_dir / "iOS.nanoapp"
        app_dir.mkdir(parents=True, exist_ok=True)
        for fname in ("manifest.napp", "app.hbapp", "icon.bin"):
            shutil.copy2(staged_app / fname, app_dir / fname)
        print(f"[install] Installed {app_dir} ({(app_dir / 'app.hbapp').stat().st_size} B, {vol['fs_type']})", flush=True)

    if install_kernel:
        ksrc = BUILD / "xnu_ios.bin"
        if ksrc.is_file():
            ios_dir = mount / "iOS"
            ios_dir.mkdir(parents=True, exist_ok=True)
            kdst = ios_dir / "xnu_ios.bin"
            if not kdst.is_file() or kdst.stat().st_size != ksrc.stat().st_size or kdst.read_bytes() != ksrc.read_bytes():
                shutil.copy2(ksrc, kdst)
                print(f"[install] Updated {kdst} ({ksrc.stat().st_size} B)", flush=True)
            else:
                print(f"[install] {kdst} already up to date ({ksrc.stat().st_size} B)", flush=True)
            # Clean up stale root xnu_ios4.bin if present
            stale_k4 = mount / "xnu_ios4.bin"
            if stale_k4.is_file():
                stale_k4.unlink()

    apps_dir = mount / "Apps"
    if arm_launch:
        (apps_dir / ".autolaunch").write_text("hb.ios\n", encoding="ascii")
        print("[install] Armed one-shot /Apps/.autolaunch -> hb.ios", flush=True)
    if arm_autostart_img:
        (apps_dir / ".nanoboot_autostart").write_text(f"{arm_autostart_img}\n", encoding="ascii")
        print(f"[install] Armed one-shot /Apps/.nanoboot_autostart -> {arm_autostart_img}", flush=True)

    subprocess.run(["sync"], check=False)
    if eject:
        ipod_vol.clean_unmount(mount, eject=True)
        print(f"[install] Ejected {mount} cleanly.", flush=True)
    return mount


def _elf_symbol(elf: Path, sym: str) -> int:
    out = subprocess.check_output(["arm-none-eabi-nm", str(elf)], text=True)
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == sym:
            return int(parts[0], 16)
    raise RuntimeError(f"Symbol '{sym}' not found in {elf}")


def read_dram_nblog(n: FastNano | None = None) -> dict[int, str]:
    """Read persistent NBLG1234 bare-metal logs from RetailOS DRAM."""
    if n is None:
        n = FastNano()
    found: dict[int, str] = {}
    for addr in NBLOG_SLOTS:
        raw = n.read(addr, 4096)
        if raw.startswith(b"NBLG1234"):
            text = raw.split(b"\x00", 1)[0].decode("ascii", errors="replace")
            found[addr] = text
    return found


def _stream_xnu_nlog(monitor_sec: float = 25.0) -> tuple[bool, int]:
    """Stream live XNU NLOG continuously (64B chunks via VREQ_LOG_CHUNK).
    Tolerates the intentional 250ms USBMux soft-reconnect when lockdownd:62078 comes online."""
    cursor = 0
    t0 = time.monotonic()
    alive = False
    miss_since: float | None = None
    while time.monotonic() - t0 < monitor_sec:
        dev = usb.core.find(idVendor=0x05AC, idProduct=0x1337) or usb.core.find(idVendor=0x05AC, idProduct=0x1293)
        if dev is None:
            if alive:
                now = time.monotonic()
                if miss_since is None:
                    miss_since = now
                elif now - miss_since >= 4.0:
                    print(f"\n[monitor] XNU USB disconnected at t={now-t0:.1f}s!", flush=True)
                    return False, cursor
            time.sleep(0.25)
            continue
        alive = True
        miss_since = None
        try:
            cursor = n31_usb_blk_server.dump_kernel_log(dev, max_bytes=65536, start_off=cursor)
        except Exception:
            pass
        time.sleep(0.4)
    return alive, cursor


def _xnu_reboot_to_retail(timeout: float = 30.0) -> bool:
    dev = usb.core.find(idVendor=0x05AC, idProduct=0x1293) or usb.core.find(idVendor=0x05AC, idProduct=0x1337)
    if dev is None:
        return False
    print("[reboot] Sending 2-step VREQ_REBOOT(0xFE) -> RetailOS...", flush=True)
    try:
        dev.ctrl_transfer(0x40, n31_usb_blk_server.VREQ_REBOOT, 0, 0, None, timeout=2000)
    except Exception:
        pass
    time.sleep(3.5)
    try:
        dev.ctrl_transfer(0x40, n31_usb_blk_server.VREQ_REBOOT, 1, 0, None, timeout=2000)
    except Exception:
        pass
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        if usb.core.find(idVendor=0x05AC, idProduct=0x1267) is not None:
            print(f"[reboot] RetailOS 05ac:1267 back in {time.monotonic()-t0:.1f}s", flush=True)
            return True
        time.sleep(0.5)
    return False


def wait_for_xnu_or_retail(timeout: float = 30.0, monitor_sec: float = 22.0, reboot_after: bool = False) -> int:
    """Wait after launch for XNU USB (05ac:1293/1337) or RetailOS reboot with NBLG1234."""
    time.sleep(2.0)
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        xnu = usb.core.find(idVendor=0x05AC, idProduct=0x1337) or usb.core.find(idVendor=0x05AC, idProduct=0x1293)
        if xnu is not None:
            dt = time.monotonic() - t0 + 2.0
            print(f"\n[SUCCESS] XNU USB device 05ac:{xnu.idProduct:04x} enumerated in {dt:.1f}s!! Streaming NLOG...", flush=True)
            stayed_alive, _nbytes = _stream_xnu_nlog(monitor_sec=monitor_sec)
            if not stayed_alive:
                print("[ERROR] XNU disconnected/rebooted during boot!", flush=True)
                return 3
            if reboot_after:
                _xnu_reboot_to_retail()
            return 0
        time.sleep(0.4)
    print(f"\n[TIMEOUT] No XNU (05ac:1337/1293) appeared within {timeout:.0f}s.", flush=True)
    return 2


def auto_launch_ios_app(
    hbapp: Path,
    elf: Path,
    img_name: str = "iOS 6.img",
    kernel_name: str = "xnu_ios.bin",
    want_rw: int = 1,
    want_native: int = 1,
    logo_mode: int = 0,
    timeout: float = 25.0,
    monitor_sec: float = 22.0,
    reboot_after: bool = False,
) -> int:
    """Relocate ios.hbapp into live RetailOS RAM and invoke boot directly over FastNano."""
    blob = hbapp.read_bytes()
    magic, _entry_off, img_sz, span_sz, reloc_cnt, _align = struct.unpack_from("<6I", blob, 0)
    if magic != 0x314C5248:
        raise RuntimeError(f"Invalid HRL1 magic 0x{magic:08x} in {hbapp}")

    img_data = bytearray(blob[24 : 24 + img_sz])
    relocs = struct.unpack_from(f"<{reloc_cnt}I", blob, 24 + img_sz)

    sym_exec = _elf_symbol(elf, "execute_boot_svc")
    sym_rw = _elf_symbol(elf, "s_want_rw")
    sym_nat = _elf_symbol(elf, "s_want_native")
    sym_logo = _elf_symbol(elf, "s_logo_mode")
    sym_img = _elf_symbol(elf, "s_img_name")
    sym_kern = _elf_symbol(elf, "s_kernel_name")

    n = FastNano()
    n.ensure_bootstrap()

    zero_hdr = b"\x00" * 64
    for addr in NBLOG_SLOTS:
        n.write(addr, zero_hdr)

    base_raw, _ = n.call(FN_HEAP_ALLOC, span_sz + 0x100, 2)
    if not (0x08000000 <= base_raw < 0x0C000000):
        raise RuntimeError(f"RetailOS heap alloc failed: 0x{base_raw:08x}")
    base = (base_raw + 0xFF) & ~0xFF
    print(f"[auto-launch] Allocated slab base=0x{base:08x} (img={img_sz} B, span={span_sz} B, relocs={reloc_cnt})", flush=True)

    for off in relocs:
        val = struct.unpack_from("<I", img_data, off)[0]
        struct.pack_into("<I", img_data, off, (val + base) & 0xFFFFFFFF)

    n.write(base, bytes(img_data))
    bss_sz = span_sz - img_sz
    if bss_sz > 0:
        for off in (sym_rw, sym_nat, sym_logo, sym_img, sym_kern):
            if off >= img_sz:
                n.write(base + off, b"\x00" * 64)

    n.write(base + sym_rw, struct.pack("<I", want_rw))
    n.write(base + sym_nat, struct.pack("<I", want_native))
    n.write(base + sym_logo, struct.pack("<I", logo_mode))
    n.write(base + sym_img, img_name.encode("ascii") + b"\x00")
    n.write(base + sym_kern, kernel_name.encode("ascii") + b"\x00")

    target = (base + sym_exec) | 1
    print(f"[auto-launch] Calling execute_boot_svc @ 0x{target:08x} (img='{img_name}', kernel='{kernel_name}', rw={want_rw}, native={want_native}, logo={logo_mode})...", flush=True)
    n.call(target, flush_addr=base, flush_len=span_sz, noreturn=True)

    time.sleep(2.0)
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        xnu = usb.core.find(idVendor=0x05AC, idProduct=0x1337) or usb.core.find(idVendor=0x05AC, idProduct=0x1293)
        if xnu is not None:
            dt = time.monotonic() - t0 + 2.0
            print(f"\n[SUCCESS] XNU USB device 05ac:{xnu.idProduct:04x} enumerated in {dt:.1f}s!! Streaming NLOG...", flush=True)
            print("--- XNU NLOG ---")
            stayed_alive, _full = _stream_xnu_nlog(monitor_sec=monitor_sec)
            print("\n----------------", flush=True)
            if not stayed_alive:
                print("[ERROR] XNU disconnected/rebooted during boot!", flush=True)
                return 3
            if reboot_after:
                _xnu_reboot_to_retail()
            return 0
        retail = usb.core.find(idVendor=0x05AC, idProduct=0x1267)
        if retail is not None and (time.monotonic() - t0) > 2.5:
            print(f"\n[REBOOTED] Device returned to RetailOS 05ac:1267 after {time.monotonic()-t0+2.0:.1f}s — reading NBLG1234...", flush=True)
            time.sleep(2.0)
            logs = read_dram_nblog()
            if logs:
                for addr, txt in logs.items():
                    print(f"=== DRAM 0x{addr:08x} ===\n{txt}")
                    break
            else:
                print("(No NBLG1234 marker found in DRAM slots)")
            return 1
        time.sleep(0.4)

    print(f"\n[TIMEOUT] No XNU (05ac:1337/1293) or RetailOS (05ac:1267) appeared within {timeout:.0f}s.", flush=True)
    return 2


def main():
    ap = argparse.ArgumentParser(description="Build, install, auto-launch, and inspect iOS.nanoapp")
    ap.add_argument("--build", action="store_true", help="Rebuild ios.hbapp from NanoApps/apps/ios/")
    ap.add_argument("--install", action="store_true", help="Install <iPod>/Apps/iOS.nanoapp/ (+ /iOS/xnu_ios.bin)")
    ap.add_argument("--disk", default=None, help="Target iPod disk or mount (e.g. /dev/disk45 or '/Volumes/iPod 1')")
    ap.add_argument("--eject", action="store_true", help="Eject iPod cleanly after --install")
    ap.add_argument("--launch", "--relaunch", dest="launch", action="store_true",
                    help="Real Home Screen one-shot auto-launch (install + .autolaunch + .nanoboot_autostart + eject)")
    ap.add_argument("--auto-launch", action="store_true", help="FastNano direct-exec zero-tap launch over USB")
    ap.add_argument("--read-log", action="store_true", help="Read persistent NBLG1234 logs from RetailOS DRAM")
    ap.add_argument("--os", default="6", help="iOS version (1, 2, 3, 4, 4.3.5, 5, 6, 7, 8, 9, 10)")
    ap.add_argument("--kernel", default="xnu_ios.bin", help="Kernel bundle filename in /iOS/")
    ap.add_argument("--ro", action="store_true", help="Boot read-only (n31_nand_rw=0)")
    ap.add_argument("--scaled", action="store_true", help="Boot scaled instead of native 240x432")
    ap.add_argument("--verbose", action="store_true", help="Enable verbose boot log instead of Apple logo")
    ap.add_argument("--timeout", type=float, default=30.0, help="Wait timeout in seconds after launch")
    ap.add_argument("--monitor", type=float, default=22.0, help="Seconds to stream live XNU NLOG")
    ap.add_argument("--reboot-after", action="store_true", help="Reboot back to RetailOS after confirming XNU boot")
    args = ap.parse_args()

    nanoapps = _nanoapps_dir(auto_clone=True)
    hbapp = nanoapps / "apps/ios/build/ios.hbapp"
    elf = nanoapps / "apps/ios/build/ios.reloc.elf"
    img_name = ipod_vol.ipod_img_name(args.os)

    if args.read_log:
        logs = read_dram_nblog()
        if not logs:
            print("No NBLG1234 log found in DRAM slots.")
            sys.exit(1)
        for addr, txt in logs.items():
            print(f"=== DRAM 0x{addr:08x} ===\n{txt}")
        return

    if args.build or (not hbapp.is_file() and (args.install or args.launch or args.auto_launch)):
        hbapp, elf = build_ios_app(nanoapps)

    if args.install or args.launch:
        install_ios_app(
            nanoapps=nanoapps,
            disk_spec=args.disk,
            install_kernel=True,
            eject=(args.eject or args.launch) and not args.auto_launch,
            arm_launch=args.launch,
            arm_autostart_img=img_name if args.launch else None,
        )

    if args.launch and not args.auto_launch:
        print(f"[launch] Ejected to RetailOS Home Screen -> waiting for iOS.nanoapp to boot {img_name}...", flush=True)
        rc = wait_for_xnu_or_retail(timeout=args.timeout, monitor_sec=args.monitor, reboot_after=args.reboot_after)
        sys.exit(rc)

    if args.auto_launch:
        rc = auto_launch_ios_app(
            hbapp,
            elf,
            img_name=img_name,
            kernel_name=args.kernel,
            want_rw=0 if args.ro else 1,
            want_native=0 if args.scaled else 1,
            logo_mode=1 if args.verbose else 0,
            timeout=args.timeout,
            monitor_sec=args.monitor,
            reboot_after=args.reboot_after,
        )
        sys.exit(rc)


if __name__ == "__main__":
    main()
