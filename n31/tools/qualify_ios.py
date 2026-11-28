#!/usr/bin/env python3
"""Autonomous real-hardware qualification, benchmarking, and visual UI inspection harness.

Boots one or more iOS releases via untethered iOS.nanoapp on a connected iPod nano 7G,
streams live XNU telemetry ([N31-HB], [N31-PROF], N31-PROCS, N31-ZONES, N31DISP, N31MBX),
captures live 240x432 framebuffer PNGs, injects real touch/button sequences (Slide to Unlock,
Home, Power lock/wake, Power-hold Slide to Power Off, taps) over USB EP0, and reboots
cleanly back to RetailOS between releases.
"""
from __future__ import annotations

import argparse
import contextlib
import io
import json
import os
from pathlib import Path
import sys
import time
import usb.core

N31 = Path(__file__).resolve().parent.parent
REPO = N31.parent
BUILD = REPO / "build"
sys.path.insert(0, str(N31 / "tools"))
import ipod_vol
import n31_usb_blk_server
import test_nanoboot

VREQ_INJECT_BTN = 0xE0
VREQ_INJECT_TCH = 0xE1
VREQ_REBOOT = 0xFE

BTN_HOME = 0x0040
BTN_POWER = 0x0030
BTN_PLAY = 0x00CD
BTN_VOLUP = 0x00E9
BTN_VOLDOWN = 0x00EA


def find_xnu_dev(exclude: set[tuple[int, int]] | None = None):
    ex = exclude or set()
    for pid in (0x1293, 0x1337):
        for d in usb.core.find(find_all=True, idVendor=0x05AC, idProduct=pid):
            if (d.bus, d.address) not in ex:
                return d
    return None


def inject_btn(dev, usage: int, hold_sec: float = 0.12) -> None:
    dev.ctrl_transfer(0x40, VREQ_INJECT_BTN, usage, 1, None, timeout=2000)
    time.sleep(hold_sec)
    dev.ctrl_transfer(0x40, VREQ_INJECT_BTN, usage, 0, None, timeout=2000)


def inject_tap(dev, x: int, y: int, hold_sec: float = 0.08) -> None:
    dev.ctrl_transfer(0x40, VREQ_INJECT_TCH, (x & 0x7FFF) | 0x8000, y & 0xFFFF, None, timeout=2000)
    time.sleep(hold_sec)
    dev.ctrl_transfer(0x40, VREQ_INJECT_TCH, x & 0x7FFF, y & 0xFFFF, None, timeout=2000)


def inject_swipe(dev, x0: int, y0: int, x1: int, y1: int, steps: int = 12, duration: float = 0.35) -> None:
    dt = duration / max(1, steps)
    for i in range(steps + 1):
        t = i / float(steps)
        x = int(round(x0 + (x1 - x0) * t))
        y = int(round(y0 + (y1 - y0) * t))
        dev.ctrl_transfer(0x40, VREQ_INJECT_TCH, (x & 0x7FFF) | 0x8000, y & 0xFFFF, None, timeout=2000)
        time.sleep(dt)
    dev.ctrl_transfer(0x40, VREQ_INJECT_TCH, x1 & 0x7FFF, y1 & 0xFFFF, None, timeout=2000)


def wait_xnu_dev(exclude: set[tuple[int, int]] | None = None, timeout: float = 6.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        d = find_xnu_dev(exclude)
        if d is not None:
            return d
        time.sleep(0.25)
    return None


def safe_usb(exclude, fn, retries: int = 3):
    last_err = None
    for _ in range(retries):
        d = wait_xnu_dev(exclude, timeout=4.0)
        if d is None:
            raise RuntimeError("XNU USB device disappeared")
        try:
            return fn(d)
        except Exception as e:
            last_err = e
            time.sleep(0.4)
    raise last_err


def read_retailos_crash_log(out_dir: Path, tag: str, vol_uuid: str, nanoapps: Path) -> str:
    try:
        vol = ipod_vol.select_ipod_volume(disk_spec=vol_uuid, timeout=30.0, nanoapps_dir=nanoapps)
        raw_disk = str(vol["dev"])
        if "s" in raw_disk[9:]:
            raw_disk = raw_disk.rsplit("s", 1)[0]
        os.environ["IPOD_DEV"] = raw_disk
        found = test_nanoboot.read_dram_nblog()
        if found:
            txt = "\n\n".join(f"--- 0x{a:08x} ---\n{s}" for a, s in found.items())
            (out_dir / f"ios_{tag}_crash.log").write_text(txt, encoding="utf-8", errors="replace")
            print(f"  [CRASH-LOG] Captured RetailOS persistent DRAM log -> ios_{tag}_crash.log", flush=True)
            for line in txt.splitlines()[-20:]:
                print("    " + line, flush=True)
            return txt
    except Exception as e:
        print(f"  [CRASH-LOG] Could not read RetailOS log: {e}", flush=True)
    return ""


def drain_log(dev, cursor: int) -> tuple[int, str]:
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        new_cur = n31_usb_blk_server.dump_kernel_log(dev, max_bytes=65536, start_off=cursor)
    return new_cur, buf.getvalue()


def reboot_xnu(dev, vol_uuid: str, nanoapps: Path) -> Path:
    print("  [reboot] 2-step VREQ_REBOOT(0xFE) -> RetailOS...", flush=True)
    try:
        dev.ctrl_transfer(0x40, VREQ_REBOOT, 0, 0, None, timeout=2000)
    except Exception:
        pass
    time.sleep(3.5)
    try:
        dev.ctrl_transfer(0x40, VREQ_REBOOT, 1, 0, None, timeout=2000)
    except Exception:
        pass
    time.sleep(6.0)
    vol = ipod_vol.select_ipod_volume(disk_spec=vol_uuid, timeout=45.0, nanoapps_dir=nanoapps)
    return vol["mount"]


def qualify_one(
    ver: str,
    vol_uuid: str,
    nanoapps: Path,
    out_dir: Path,
    settle_sec: float = 12.0,
    max_boot_sec: float = 95.0,
    test_interactions: bool = True,
    ui_sweep: bool = False,
) -> dict:
    v = ipod_vol.normalize_os_ver(ver)
    tag = v.replace(".", "_")
    img_name = ipod_vol.ipod_img_name(v)
    res: dict = {
        "os": v,
        "img": img_name,
        "status": "FAIL",
        "usb_sec": None,
        "first_present_sec": None,
        "panic": False,
        "hb": [],
        "prof": [],
        "procs": "",
        "zones": "",
        "screenshots": [],
    }

    before_xnu = {
        (d.bus, d.address)
        for pid in (0x1293, 0x1337)
        for d in usb.core.find(find_all=True, idVendor=0x05AC, idProduct=pid)
    }

    print(f"\n==================== QUALIFYING iOS {v} ({img_name}) ====================", flush=True)
    test_nanoboot.install_ios_app(
        nanoapps=nanoapps,
        disk_spec=vol_uuid,
        install_kernel=True,
        eject=True,
        arm_launch=True,
        arm_autostart_img=img_name,
    )

    t0 = time.monotonic()
    dev = None
    while time.monotonic() - t0 < 35.0:
        dev = find_xnu_dev(before_xnu)
        if dev is not None:
            break
        time.sleep(0.3)

    if dev is None:
        print(f"  [FAIL] iOS {v}: timed out waiting for XNU USB!", flush=True)
        res["status"] = "TIMEOUT_USB"
        return res

    res["usb_sec"] = round(time.monotonic() - t0, 1)
    print(f"  [USB] 05ac:{dev.idProduct:04x} online in {res['usb_sec']}s", flush=True)

    is_modern = v in ("7", "8", "9", "10")
    if settle_sec > 0:
        eff_settle = settle_sec
    elif v in ("9", "10"):
        eff_settle = 55.0
    elif v in ("7", "8"):
        eff_settle = 30.0
    elif v in ("4.3.5", "5", "6"):
        eff_settle = 14.0
    else:
        eff_settle = 8.0
    eff_max_boot = max_boot_sec if max_boot_sec > 0 else (180.0 if is_modern else 95.0)

    cursor = 0
    full_log = ""
    first_present_at = None
    t_boot_end = time.monotonic() + eff_max_boot
    while time.monotonic() < t_boot_end:
        cur = find_xnu_dev(before_xnu)
        if cur is None:
            time.sleep(0.3)
            continue
        dev = cur
        try:
            cursor, chunk = drain_log(dev, cursor)
            if chunk:
                full_log += chunk
                for line in chunk.splitlines():
                    if ("display_present ZERO-COPY #1" in line or
                        "PE_S5L8740_N31: display_present #1" in line or
                        (is_modern and "N31MBX: scene #4 OK" in line)) and first_present_at is None:
                        first_present_at = time.monotonic()
                        res["first_present_sec"] = round(first_present_at - t0, 1)
                        print(f"  [DISP] First present at t={res['first_present_sec']}s!", flush=True)
                    elif "[N31-HB" in line:
                        res["hb"].append(line.strip())
                        print("  " + line.strip(), flush=True)
                    elif "[N31-PROF]" in line:
                        res["prof"].append(line.strip())
                        print("  " + line.strip(), flush=True)
                    elif "N31GLES2:" in line or "N31MBX: perf" in line or "N31DISP" in line:
                        res.setdefault("gpu", []).append(line.strip())
                        print("  " + line.strip(), flush=True)
                    elif "N31-PROCS(" in line:
                        res["procs"] = line.strip()
                    elif "N31-ZONES:" in line:
                        res["zones"] = line.strip()
                    elif "panic(" in line.lower() or "debugger called" in line.lower() or "CRITICAL gUart1" in line:
                        res["panic"] = True
                        print("  [PANIC] " + line.strip(), flush=True)
        except Exception:
            pass
        if first_present_at is not None and (time.monotonic() - first_present_at) >= eff_settle:
            break
        time.sleep(0.8)

    (out_dir / f"ios_{tag}.log").write_text(full_log, encoding="utf-8", errors="replace")

    cur = find_xnu_dev(before_xnu)
    if cur is None:
        res["status"] = "CRASHED_OR_REBOOTED"
        return res
    dev = cur

    def snap(suffix: str) -> int:
        p = out_dir / f"ios_{tag}_{suffix}.png"
        t_s = time.monotonic()
        try:
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                safe_usb(before_xnu, lambda d: n31_usb_blk_server.dump_framebuffer(d, p))
            msg = buf.getvalue().strip()
            if msg:
                print(msg, flush=True)
            res["screenshots"].append(str(p))
            print(f"  [FB] Saved {p.name} ({time.monotonic() - t_s:.2f}s)", flush=True)
            # Parse lit px from "(240x432, N/103680 lit px)"
            if " lit px)" in msg and ", " in msg:
                try:
                    return int(msg.split(", ")[-1].split("/")[0])
                except Exception:
                    return 1
            return 1
        except Exception as e:
            print(f"  [FB] Failed {suffix}: {e}", flush=True)
            return -1

    lit = snap("boot")
    if lit == 0 and first_present_at is not None:
        print("  [UI] Screen auto-slept before boot snap -> waking with Home...", flush=True)
        try:
            safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.12))
            time.sleep(1.5)
            snap("boot")
        except Exception as e:
            print(f"  [UI] Wake failed: {e}", flush=True)

    if test_interactions and first_present_at is not None:
        try:
            # 1. Slide to unlock across bottom bar (y=396 on iOS 1-6; y=350 on iOS 7-9; Home on iOS 10)
            y_slide = 396 if v in ("1", "2", "3", "4", "4.3.5", "5", "6") else 350
            if v == "10":
                print("  [UI] Injecting Home button unlock (iOS 10)...", flush=True)
                safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.12))
            else:
                print(f"  [UI] Injecting Slide to Unlock swipe (x=28..218, y={y_slide})...", flush=True)
                safe_usb(before_xnu, lambda d: inject_swipe(d, 28, y_slide, 218, y_slide, steps=14, duration=0.4))
            time.sleep(2.0)
            snap("unlocked")

            # 1b. Quick-flick swipe test on Home Screen (page 1 -> page 2 -> back)
            if v not in ("1",):
                print("  [UI] Testing quick-flick Home Screen swipe (x=210..25, y=200, 0.10s)...", flush=True)
                safe_usb(before_xnu, lambda d: inject_swipe(d, 210, 200, 25, 200, steps=5, duration=0.10))
                time.sleep(1.0)
                snap("flick_p2")
                safe_usb(before_xnu, lambda d: inject_swipe(d, 25, 200, 210, 200, steps=5, duration=0.10))
                time.sleep(1.0)

            # 2. Power button tap (lock screen) -> verify display_power OFF -> wake with Home -> re-unlock
            if v not in ("1",):
                print("  [UI] Testing Power button lock + Home wake...", flush=True)
                safe_usb(before_xnu, lambda d: inject_btn(d, BTN_POWER, hold_sec=0.12))
                time.sleep(2.5)
                try:
                    cursor, chunk = safe_usb(before_xnu, lambda d: drain_log(d, cursor))
                    if chunk:
                        full_log += chunk
                        for line in chunk.splitlines():
                            if "display_power" in line or "[N31-PROF]" in line or "N31GLES2:" in line or "N31MBX: perf" in line:
                                print("  " + line.strip(), flush=True)
                except Exception:
                    pass
                safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.12))
                time.sleep(1.2)
                snap("woke_lock")
                if v == "10":
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.12))
                else:
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 28, y_slide, 218, y_slide, steps=14, duration=0.4))
                time.sleep(1.5)
                snap("reunlocked")

                # 3. Power button hold (4.6s) -> Slide to Power Off layout check -> Cancel
                print("  [UI] Testing Power-hold Slide to Power Off layout...", flush=True)
                safe_usb(before_xnu, lambda d: d.ctrl_transfer(0x40, VREQ_INJECT_BTN, BTN_POWER, 1, None, timeout=2000))
                time.sleep(4.6)
                snap("poweroff")
                safe_usb(before_xnu, lambda d: d.ctrl_transfer(0x40, VREQ_INJECT_BTN, BTN_POWER, 0, None, timeout=2000))
                time.sleep(0.6)
                # Dismiss Power Off (Cancel button at bottom center)
                safe_usb(before_xnu, lambda d: inject_tap(d, 120, 396))
                time.sleep(1.0)

            # 4. System-wide UI & App Launch Usability Sweep (--ui-sweep)
            if ui_sweep and v not in ("1",):
                print("  [UI-SWEEP] Testing Spotlight, NC/CC, App Switcher & App Launches...", flush=True)
                # 4a. Spotlight
                if v in ("3", "4", "4.3.5", "5", "6"):
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 25, 200, 215, 200, steps=6, duration=0.14))
                    time.sleep(1.2)
                    snap("spotlight")
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 215, 200, 25, 200, steps=6, duration=0.14))
                    time.sleep(1.0)
                elif v in ("7", "8", "9", "10"):
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 120, 140, 120, 300, steps=8, duration=0.20))
                    time.sleep(1.5)
                    snap("spotlight")
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.10))
                    time.sleep(1.2)

                # 4b. Notification Center (iOS 5-10)
                if v in ("5", "6", "7", "8", "9", "10"):
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 120, 4, 120, 360, steps=10, duration=0.25))
                    time.sleep(1.5)
                    snap("notif_center")
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.10))
                    time.sleep(1.2)

                # 4c. Control Center (iOS 7-10)
                if v in ("7", "8", "9", "10"):
                    safe_usb(before_xnu, lambda d: inject_swipe(d, 120, 426, 120, 150, steps=10, duration=0.25))
                    time.sleep(1.5)
                    snap("ctrl_center")
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.10))
                    time.sleep(1.2)

                # 4d. Cold App Launches (Dock left = Music/iPod, Dock center = Safari/Photos, Grid (120, 55) = Calendar/Clock)
                app_targets = [
                    ("app_dock0", 45, 385),
                    ("app_dock1", 120, 385),
                    ("app_grid1", 120, 55),
                ]
                for aname, ax, ay in app_targets:
                    print(f"  [UI-SWEEP] Launching {aname} via tap ({ax},{ay})...", flush=True)
                    safe_usb(before_xnu, lambda d, x=ax, y=ay: inject_tap(d, x, y))
                    time.sleep(5.0 if is_modern else 3.5)
                    snap(aname)
                    try:
                        cursor, chunk = safe_usb(before_xnu, lambda d: drain_log(d, cursor))
                        if chunk:
                            full_log += chunk
                            for line in chunk.splitlines():
                                if "N31UI: active bid=" in line or "[N31-HB" in line or "[N31-PROF]" in line:
                                    print("    " + line.strip(), flush=True)
                    except Exception:
                        pass
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.10))
                    time.sleep(1.5)

                # 4e. App Switcher (double-tap Home on iOS 4-10)
                if v in ("4", "4.3.5", "5", "6", "7", "8", "9", "10"):
                    print("  [UI-SWEEP] Opening App Switcher (double-Home)...", flush=True)
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.06))
                    time.sleep(0.12)
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.06))
                    time.sleep(1.5)
                    snap("switcher")
                    safe_usb(before_xnu, lambda d: inject_btn(d, BTN_HOME, hold_sec=0.10))
                    time.sleep(1.0)
        except Exception as e:
            print(f"  [UI] Interaction interrupted: {e}", flush=True)
            if find_xnu_dev(before_xnu) is None:
                res["panic"] = True
                read_retailos_crash_log(out_dir, tag, vol_uuid, nanoapps)

    # Drain final log tail before rebooting and re-check for late panics/GPU stats
    try:
        cursor, chunk = safe_usb(before_xnu, lambda d: drain_log(d, cursor), retries=1)
        if chunk:
            full_log += chunk
    except Exception:
        pass
    for line in full_log.splitlines():
        ll = line.lower()
        if "panic(" in ll or "debugger called" in ll or "critical guart1" in ll:
            res["panic"] = True
        elif "N31GLES2:" in line or "N31MBX: perf" in line or "N31DISP" in line:
            if line.strip() not in res.setdefault("gpu", []):
                res["gpu"].append(line.strip())

    (out_dir / f"ios_{tag}.log").write_text(full_log, encoding="utf-8", errors="replace")
    d = find_xnu_dev(before_xnu)
    res["status"] = "PASS" if (first_present_at is not None and not res["panic"] and d is not None) else "CRASH_OR_FAIL"

    if d is not None:
        reboot_xnu(d, vol_uuid, nanoapps)
    else:
        # Ensure RetailOS volume is back before next release
        ipod_vol.select_ipod_volume(disk_spec=vol_uuid, timeout=45.0, nanoapps_dir=nanoapps)
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--disk", required=True, help="Target iPod disk or mount (e.g. '/Volumes/iPod 1')")
    ap.add_argument("--os", nargs="+", default=["1", "2", "3", "4", "4.3.5", "5", "6", "7", "9"])
    ap.add_argument("--settle", type=float, default=0.0, help="Seconds after first present (0=auto: 6s for iOS 1-6, 35s for 7-10)")
    ap.add_argument("--max-boot", type=float, default=0.0, help="Max boot timeout per OS (0=auto: 90s for iOS 1-6, 165s for 7-10)")
    ap.add_argument("--no-ui", action="store_true", help="Skip UI swipe/lock/wake checks")
    ap.add_argument("--ui-sweep", action="store_true", help="Also capture Spotlight, NC/CC, App Switcher & cold app launches")
    ap.add_argument("--out-dir", type=Path, default=BUILD / "qual")
    args = ap.parse_args()

    args.out_dir.mkdir(parents=True, exist_ok=True)
    nanoapps = ipod_vol.find_nanoapps_dir(REPO, auto_clone=False)
    vol = ipod_vol.select_ipod_volume(disk_spec=args.disk, timeout=20.0, nanoapps_dir=nanoapps)
    vol_uuid = vol["uuid"]
    os_list = []
    for item in args.os:
        for tok in item.split(","):
            tok = tok.strip()
            if tok:
                os_list.append(tok)
    for ver in os_list:
        img_name = ipod_vol.ipod_img_name(ipod_vol.normalize_os_ver(ver))
        if not (vol["mount"] / "iOS" / img_name).exists():
            raise SystemExit(f"[qual] Missing image on {vol['mount']}: /iOS/{img_name}")
    args.os = os_list

    results = []
    for ver in args.os:
        r = qualify_one(
            ver=ver,
            vol_uuid=vol_uuid,
            nanoapps=nanoapps,
            out_dir=args.out_dir,
            settle_sec=args.settle,
            max_boot_sec=args.max_boot,
            test_interactions=not args.no_ui,
            ui_sweep=args.ui_sweep,
        )
        results.append(r)
        (args.out_dir / "summary.json").write_text(json.dumps(results, indent=2))
        print(f"  => iOS {r['os']}: {r['status']} (usb={r['usb_sec']}s, disp1={r['first_present_sec']}s)", flush=True)

    print("\n================ QUALIFICATION SUMMARY ================")
    for r in results:
        print(f"  iOS {r['os']:<5} : {r['status']:<16} usb={r['usb_sec']}s  disp1={r['first_present_sec']}s")


if __name__ == "__main__":
    main()
