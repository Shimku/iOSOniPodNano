#!/usr/bin/env python3
"""Programmatic Emulator-First + Real Hardware Regression Harness for iOS 1-10 on N31.

Uses the unified kernel control channel (`kern.n31_ctl`) — UART3 RX via
NANO7_CTL_FILE in headless NanoEmu, or USB EP0 VREQ 0xE3 on real iPods —
so app launching, app discovery, crash detection, Settings navigation,
and status verification are 100% deterministic (NOT brittle touch tapping).
Targeted touch/button injection (`TCH`/`BTN`) is also supported for gesture
and sleep/wake verification.

Usage:
  n31_test_harness.py --mode emu --os 6
  n31_test_harness.py --mode emu --os 4.3.5 --image /path/to/img --apps com.apple.Preferences,com.apple.mobileipod
  n31_test_harness.py --mode hw --os 6 --out /tmp/hw_ios6
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any

REPO = Path(__file__).resolve().parent.parent.parent
N31 = REPO / "n31"
BUILD = REPO / "build"
QEMU_BIN = REPO / "third_party/NanoEmu/emulator/build/qemu-system-arm"
KERNEL_BIN = BUILD / "xnu-obj/DEVELOPMENT_ARM_S5L8740_N31/mach_kernel"
PACK_BUNDLE = N31 / "xboot/pack_bundle.py"

sys.path.insert(0, str(N31 / "tools"))
import ipod_vol  # noqa: E402

try:
    from PIL import Image
except ImportError:
    Image = None


# Default candidate image locations (checked in order; emulator runs with NANO7_BLK_RW=0 COW!)
IMG_CANDIDATES: dict[str, list[str]] = {
    "1":     ["build/test_imgs/iOS 1.img", "build/ios114_clean.img", "build/ios1.img"],
    "2":     ["build/test_imgs/iOS 2.img", "build/ios221_clean.img", "build/ios2.img"],
    "3":     ["build/test_imgs/iOS 3.img", "build/ios313_clean.img", "build/ios3.img"],
    "4":     ["build/ios4.img", "build/test_imgs/iOS 4.img"],
    "4.3.5": ["build/test_imgs/iOS 4.3.5.img", "build/ios435_clean.img", "build/ios_4_3_5.img"],
    "5":     ["build/test_imgs/iOS 5.img", "build/ios511_clean.img", "build/ios5.img"],
    "6":     ["build/ios616_clean.img", "build/test_imgs/iOS 6.img"],
    "7":     ["build/test_imgs/iOS 7.img", "build/ios712_clean.img", "build/ios7.img"],
    "8":     ["build/ios841_clean.img", "build/test_imgs/iOS 8.img"],
    "9":     ["build/ios935_clean.img", "build/test_imgs/iOS 9.img"],
    "10":    ["build/ios1034_clean.img", "build/test_imgs/iOS 10.img"],
}

# Internal helper / non-launchable bundle IDs to exclude from stock app sweep
SKIP_BIDS = {
    "com.apple.springboard",
    "com.apple.purplebuddy",
    "com.apple.AdSheetPhone",
    "com.apple.DataActivation",
    "com.apple.DemoApp",
    "com.apple.FieldTest",
    "com.apple.fieldtest",
    "com.apple.TrustMe",
    "com.apple.WebSheet",
    "com.apple.WebViewService",
    "com.apple.ShoeboxUIService",
    "com.apple.iosdiagnostics",
    "com.apple.gamecenter.GameCenterUIService",
    "com.apple.social.remoteui.SocialUIService",
    "com.apple.TextInput.kbd",
    "com.apple.iphoneos.iPodOut",
    "com.apple.mobilephone",
    "com.apple.camera",
    "com.apple.MailCompositionService",
    "com.apple.MessageCompositionService",
    "com.apple.ShareSheet",
    "com.apple.AccountAuthenticationDialog",
    "com.apple.AskPermissionUI",
    "com.apple.CoreAuthUI",
    "com.apple.DDActionsService",
    "com.apple.FacebookAccountMigrationDialog",
    "com.apple.Family",
    "com.apple.GameController",
    "com.apple.HealthPrivacyService",
    "com.apple.Home.HomeUIService",
    "com.apple.InCallService",
    "com.apple.Magnifier",
    "com.apple.MobileReplayer",
    "com.apple.MusicUIService",
    "com.apple.PassbookUIService",
    "com.apple.PhotosViewService",
    "com.apple.PrintKit.Print-Center",
    "com.apple.SafariViewService",
    "com.apple.ServerDocuments",
    "com.apple.SharedWebCredentialViewService",
    "com.apple.SiriViewService",
    "com.apple.SocialUIService",
    "com.apple.StoreDemoViewService",
    "com.apple.StoreKitUIService",
    "com.apple.TencentWeiboAccountMigrationDialog",
    "com.apple.WebContentFilter.remoteUI.WebContentAnalysisUI",
    "com.apple.aacredentialrecoveryui",
    "com.apple.appleaccount.AACredentialRecoveryDialog",
    "com.apple.cloudkit.CloudKitUI",
    "com.apple.datadetectors.DDActionsService",
    "com.apple.diagnostics",
    "com.apple.ios.StoreKitUIService",
    "com.apple.mobilesms.compose",
    "com.apple.mobilesms.notification",
    "com.apple.nike",
    "com.apple.purplebuddy",
    "com.apple.quicklook.quicklookd",
    "com.apple.uikit.PrintStatus",
    "com.apple.webapp",
    "com.apple.webapp1",
    "com.apple.iad.iAdOptOut",
    "com.apple.PreBoard",
    "com.apple.FeedbackAssistant",
    "com.apple.CTCarrierSpaceAuth",
    "com.apple.SIMSetupUIService",
    "com.apple.CompassCalibrationViewService",
    "com.apple.SLYahooAuth",
    "com.apple.SLGoogleAuth",
    "com.apple.carkit.DNDBuddy",
}

CRASH_RE = re.compile(
    r"(\[N31-EXC\]|EXC_BAD_ACCESS|EXC_CRASH|EXC_ARITHMETIC|EXC_BREAKPOINT|"
    r"SIGSEGV|SIGABRT|SIGBUS|SIGILL|SIGTRAP|terminated abnormally|has died|"
    r"exited abnormally|ReportCrash|dyld: Library not loaded|dyld: Symbol not found)",
    re.IGNORECASE,
)


def emu_bootargs(ver: str, screenshot_mode: bool = False, extra: str = "") -> str:
    v = ipod_vol.normalize_os_ver(ver)
    xv = ipod_vol.xnu_ios_ver_int(v)
    ios4_flag = 1 if v in ("1", "2", "3", "4", "4.3.5") else 0
    parts = [
        "rd=disk0",
        "serial=3",
        "debug=0x144",
        f"ios4={ios4_flag}",
        f"ios_ver={xv}",
    ]
    if v in ("6", "7", "8", "9", "10"):
        parts.append("fips_mode=0")
    parts.append("n31_native=1")
    if v not in ("1", "8", "9", "10"):
        parts.append("n31_primary_565=1")
    if screenshot_mode:
        parts.append("n31_screenshot=1")
    if extra.strip():
        parts.append(extra.strip())
    return " ".join(parts)


def resolve_image(ver: str, explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit)
        if not p.exists():
            raise SystemExit(f"Image not found: {p}")
        return p
    v = ipod_vol.normalize_os_ver(ver)
    for rel in IMG_CANDIDATES.get(v, []):
        p = REPO / rel
        if p.exists():
            return p
    raise SystemExit(
        f"No local rootfs image found for iOS {v}. Checked: {IMG_CANDIDATES.get(v, [])}"
    )


def ppm_to_png_and_stats(ppm_path: Path, png_path: Path) -> dict[str, Any]:
    if not ppm_path.exists():
        return {"ok": False, "reason": "no_ppm"}
    raw = ppm_path.read_bytes()
    # Parse P6 header: "P6\n240 432\n255\n"
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", raw)
    if not m:
        return {"ok": False, "reason": "bad_ppm_header"}
    w, h = int(m.group(1)), int(m.group(2))
    pixels = raw[m.end():]
    if len(pixels) < w * h * 3:
        return {"ok": False, "reason": "truncated_ppm"}
    pixels = pixels[: w * h * 3]
    sha = hashlib.sha256(pixels).hexdigest()[:16]
    # Compute brightness & distinct-color stats on content region (skip top 20px status bar)
    start = 20 * w * 3
    body = pixels[start:]
    step = 12  # sample every 4th pixel for speed
    non_black = 0
    total = 0
    colors = set()
    for i in range(0, len(body) - 2, step):
        r, g, b = body[i], body[i + 1], body[i + 2]
        total += 1
        if r > 12 or g > 12 or b > 12:
            non_black += 1
        colors.add((r >> 4, g >> 4, b >> 4))
    non_black_pct = (100.0 * non_black / max(total, 1))
    if Image is not None:
        img = Image.frombytes("RGB", (w, h), pixels)
        img.save(png_path)
    else:
        shutil.copyfile(ppm_path, png_path.with_suffix(".ppm"))
    return {
        "ok": True,
        "width": w,
        "height": h,
        "sha": sha,
        "non_black_pct": round(non_black_pct, 1),
        "distinct_bins": len(colors),
        "png": str(png_path),
    }


def png_stats(png_path: Path) -> dict[str, Any]:
    if not png_path.exists() or Image is None:
        return {"ok": False, "reason": "no_png"}
    img = Image.open(png_path).convert("RGB")
    w, h = img.size
    pixels = img.tobytes()
    sha = hashlib.sha256(pixels).hexdigest()[:16]
    body = pixels[20 * w * 3:]
    non_black = 0
    total = 0
    colors = set()
    for i in range(0, len(body) - 2, 12):
        r, g, b = body[i], body[i + 1], body[i + 2]
        total += 1
        if r > 12 or g > 12 or b > 12:
            non_black += 1
        colors.add((r >> 4, g >> 4, b >> 4))
    return {
        "ok": True,
        "width": w,
        "height": h,
        "sha": sha,
        "non_black_pct": round(100.0 * non_black / max(total, 1), 1),
        "distinct_bins": len(colors),
        "png": str(png_path),
    }


class EmuSession:
    def __init__(self, ver: str, image: Path, out_dir: Path,
                 screenshot_mode: bool = False, extra_bootargs: str = ""):
        self.ver = ipod_vol.normalize_os_ver(ver)
        self.image = image
        self.out_dir = out_dir
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.disp_dir = out_dir / "_disp"
        self.disp_dir.mkdir(parents=True, exist_ok=True)
        self.ctl_file = out_dir / "_ctl.txt"
        self.ctl_file.write_text("")
        self.log_path = out_dir / "console.log"
        self.screenshot_mode = screenshot_mode
        self.extra_bootargs = extra_bootargs
        self.proc: subprocess.Popen[bytes] | None = None
        self.lines: list[str] = []
        self.lock = threading.Lock()
        self._reader: threading.Thread | None = None
        self._log_fp = None
        self.boot_t0 = 0.0

    def start(self) -> None:
        tag = self.ver.replace(".", "_")
        bundle = self.out_dir / f"xnu_ios_{tag}_harness.bin"
        bargs = emu_bootargs(self.ver, self.screenshot_mode, self.extra_bootargs)
        subprocess.run(
            [
                sys.executable,
                str(PACK_BUNDLE),
                "--kernel", str(KERNEL_BIN),
                "--bootargs", bargs,
                "--out", str(bundle),
            ],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        env = os.environ.copy()
        env["NANO7_BLK_IMAGE"] = str(self.image)
        env["NANO7_BLK_RW"] = "0"  # Volatile COW — base image untouched!
        env["NANO7_CTL_FILE"] = str(self.ctl_file)
        env["NANO7_DISP_LATEST"] = "1"
        cmd = [
            str(QEMU_BIN),
            "-M", f"nano7,entry=0x09e00000,cpsr=0xd3,disp-dump={self.disp_dir}",
            "-device", f"loader,file={bundle},addr=0x09e00000,force-raw=on",
            "-display", "none",
        ]
        self._log_fp = open(self.log_path, "wb")
        self.boot_t0 = time.monotonic()
        self.proc = subprocess.Popen(
            cmd,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
        )
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()

    def _read_loop(self) -> None:
        assert self.proc is not None and self.proc.stdout is not None
        for raw in self.proc.stdout:
            if self._log_fp:
                self._log_fp.write(raw)
                self._log_fp.flush()
            text = raw.decode("utf-8", errors="replace").rstrip("\r\n")
            with self.lock:
                self.lines.append(text)

    def mark(self) -> int:
        with self.lock:
            return len(self.lines)

    def lines_since(self, idx: int) -> list[str]:
        with self.lock:
            return list(self.lines[idx:])

    def wait_for(self, pattern: str, since: int = 0, timeout: float = 30.0) -> str | None:
        rx = re.compile(pattern)
        deadline = time.monotonic() + timeout
        pos = since
        while time.monotonic() < deadline:
            if self.proc and self.proc.poll() is not None:
                # Process exited; check remaining lines once
                for ln in self.lines_since(pos):
                    if rx.search(ln):
                        return ln
                return None
            chunk = self.lines_since(pos)
            pos += len(chunk)
            for ln in chunk:
                if rx.search(ln):
                    return ln
            time.sleep(0.1)
        return None

    def send_cmd(self, cmd: str) -> None:
        with open(self.ctl_file, "a", encoding="utf-8") as f:
            f.write(cmd.strip() + "\n")
            f.flush()

    def capture(self, png_path: Path) -> dict[str, Any]:
        return ppm_to_png_and_stats(self.disp_dir / "latest.ppm", png_path)

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=4.0)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        if self._log_fp:
            self._log_fp.close()
            self._log_fp = None


class HwSession:
    VREQ_CTL_BYTES = 0xE3

    def __init__(self, ver: str, out_dir: Path):
        import usb.core
        import n31_usb_blk_server as srv
        self.ver = ipod_vol.normalize_os_ver(ver)
        self.out_dir = out_dir
        self.out_dir.mkdir(parents=True, exist_ok=True)
        self.srv = srv
        self.dev = None
        for pid in (0x1293, 0x1337):
            d = usb.core.find(idVendor=0x05AC, idProduct=pid)
            if d is not None:
                self.dev = d
                break
        if self.dev is None:
            raise SystemExit("No live iOS iPod nano (05ac:1293 / 05ac:1337) found on USB")
        self.log_path = out_dir / "console.log"
        self.lines: list[str] = []
        self._raw_off = 0
        self.boot_t0 = time.monotonic()

    def _pull_log(self) -> None:
        # Read kernel NLOG ring via EP0 0xEF chunks
        data = self.srv.read_kernel_log_bytes(self.dev, max_bytes=131072, start_off=self._raw_off) \
            if hasattr(self.srv, "read_kernel_log_bytes") else b""
        if not data:
            # Fallback using VREQ_LOG_CHUNK (0xEF) directly
            chunks = []
            off = self._raw_off // 64
            for _ in range(256):
                try:
                    c = bytes(self.dev.ctrl_transfer(0xC0, 0xEF, off & 0xFFFF, 0, 64, timeout=500))
                except Exception:
                    break
                if not c or all(b == 0 for b in c):
                    break
                chunks.append(c)
                off += 1
                if 0 in c:
                    break
            raw = b"".join(chunks).split(b"\x00", 1)[0]
            self._raw_off += len(raw)
            data = raw
        if data:
            with open(self.log_path, "ab") as fp:
                fp.write(data)
            for ln in data.decode("utf-8", errors="replace").splitlines():
                self.lines.append(ln)

    def start(self) -> None:
        self._pull_log()

    def mark(self) -> int:
        self._pull_log()
        return len(self.lines)

    def lines_since(self, idx: int) -> list[str]:
        self._pull_log()
        return list(self.lines[idx:])

    def wait_for(self, pattern: str, since: int = 0, timeout: float = 20.0) -> str | None:
        rx = re.compile(pattern)
        deadline = time.monotonic() + timeout
        pos = since
        while time.monotonic() < deadline:
            chunk = self.lines_since(pos)
            pos += len(chunk)
            for ln in chunk:
                if rx.search(ln):
                    return ln
            time.sleep(0.25)
        return None

    def send_cmd(self, cmd: str) -> None:
        payload = (cmd.strip() + "\n").encode("ascii", errors="ignore")
        for i in range(0, len(payload), 4):
            chunk = payload[i:i + 4]
            b0 = chunk[0] if len(chunk) > 0 else 0
            b1 = chunk[1] if len(chunk) > 1 else 0
            b2 = chunk[2] if len(chunk) > 2 else 0
            b3 = chunk[3] if len(chunk) > 3 else 0
            wval = b0 | (b1 << 8)
            widx = b2 | (b3 << 8)
            self.dev.ctrl_transfer(0x40, self.VREQ_CTL_BYTES, wval, widx, None, timeout=1000)

    def capture(self, png_path: Path) -> dict[str, Any]:
        self.srv.dump_framebuffer(self.dev, png_path)
        return png_stats(png_path)

    def stop(self) -> None:
        self._pull_log()


def query_apps(sess: EmuSession | HwSession) -> list[str]:
    m = sess.mark()
    sess.send_cmd("LISTAPPS")
    end_ln = sess.wait_for(r"\[N31-APPS-END\]", since=m, timeout=10.0)
    if not end_ln:
        return []
    found: list[str] = []
    for ln in sess.lines_since(m):
        mm = re.search(r"\[N31-APPS\]\s+seq=\d+\s+(.*)$", ln)
        if mm:
            for item in mm.group(1).split(","):
                bid = item.strip()
                if bid and bid not in SKIP_BIDS and bid not in found:
                    found.append(bid)
    return found


def query_status(sess: EmuSession | HwSession, timeout: float = 6.0) -> dict[str, Any]:
    m = sess.mark()
    sess.send_cmd("STATUS")
    ln = sess.wait_for(r"\[N31-STATUS\]", since=m, timeout=timeout)
    if not ln:
        return {"ok": False}
    res: dict[str, Any] = {"ok": True, "raw": ln}
    for k, v in re.findall(r"(\w+)=([^\s]+)", ln):
        res[k] = v
    return res


def run_suite(args: argparse.Namespace) -> int:
    ver = ipod_vol.normalize_os_ver(args.os)
    tag = ver.replace(".", "_")
    out_dir = Path(args.out) if args.out else Path(f"/tmp/n31_harness_{args.mode}_ios{tag}")
    if out_dir.exists() and not args.keep_out:
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.mode == "emu":
        img = resolve_image(ver, args.image)
        print(f"=== N31 Programmatic Harness [EMU] iOS {ver} ===", flush=True)
        print(f"  Image:  {img} (COW read-only)", flush=True)
        print(f"  Output: {out_dir}", flush=True)
        sess: EmuSession | HwSession = EmuSession(
            ver, img, out_dir,
            screenshot_mode=args.screenshot_mode,
            extra_bootargs=args.extra_bootargs,
        )
    else:
        print(f"=== N31 Programmatic Harness [HW] iOS {ver} ===", flush=True)
        print(f"  Output: {out_dir}", flush=True)
        sess = HwSession(ver, out_dir)

    report: dict[str, Any] = {
        "os": ver,
        "mode": args.mode,
        "out_dir": str(out_dir),
        "boot_ok": False,
        "boot_seconds": None,
        "homescreen": {},
        "apps": {},
        "extra_checks": {},
    }

    try:
        sess.start()
        if args.mode == "emu":
            print(f"  Waiting for SpringBoard ([N31-SB-READY], timeout={args.boot_timeout}s)...", flush=True)
            sb_ln = sess.wait_for(r"\[N31-SB-READY\]", since=0, timeout=args.boot_timeout)
            if not sb_ln:
                print("  FAIL: SpringBoard never reported [N31-SB-READY]!", flush=True)
                report["boot_error"] = "timeout_sb_ready"
                (out_dir / "report.json").write_text(json.dumps(report, indent=2))
                return 2
            boot_s = round(time.monotonic() - sess.boot_t0, 1)
            report["boot_ok"] = True
            report["sb_ready_line"] = sb_ln
            print(f"  SpringBoard process started in {boot_s}s: {sb_ln}", flush=True)
            print("  Waiting for SpringBoard main runloop ([N31-STATUS])...", flush=True)
            rl_deadline = time.monotonic() + max(90.0, args.boot_timeout - boot_s)
            st0 = {"ok": False}
            while time.monotonic() < rl_deadline:
                st0 = query_status(sess, timeout=12.0)
                if st0.get("ok"):
                    break
                time.sleep(2.0)
            if not st0.get("ok"):
                print("  FAIL: SpringBoard main runloop never replied to STATUS!", flush=True)
                report["boot_ok"] = False
                report["boot_error"] = "timeout_sb_runloop"
                (out_dir / "report.json").write_text(json.dumps(report, indent=2))
                return 2
            rl_s = round(time.monotonic() - sess.boot_t0, 1)
            report["boot_seconds"] = rl_s
            print(f"  SpringBoard runloop live in {rl_s}s: {st0.get('raw', '')}", flush=True)
            # Allow icons/wallpaper to paint cleanly
            time.sleep(args.settle_boot)
        else:
            st0 = query_status(sess, timeout=8.0)
            report["boot_ok"] = st0.get("ok", False)
            if not report["boot_ok"]:
                print("  FAIL: SpringBoard did not respond to STATUS on real hardware!", flush=True)
                (out_dir / "report.json").write_text(json.dumps(report, indent=2))
                return 2

        # Ensure unlocked before testing apps
        if st0.get("locked") == "1":
            print("  Device locked -> sending UNLOCK", flush=True)
            sess.send_cmd("UNLOCK")
            time.sleep(2.0)

        hs_stats = sess.capture(out_dir / "00_homescreen.png")
        report["homescreen"] = hs_stats
        print(f"  HomeScreen: non_black={hs_stats.get('non_black_pct')}% bins={hs_stats.get('distinct_bins')} sha={hs_stats.get('sha')}", flush=True)

        # Determine apps to test
        if args.apps:
            apps = [a.strip() for a in args.apps.split(",") if a.strip()]
        else:
            apps = query_apps(sess)
            print(f"  Discovered {len(apps)} installed apps via LISTAPPS", flush=True)
        if args.max_apps and len(apps) > args.max_apps:
            apps = apps[: args.max_apps]

        passed = 0
        failed = 0
        for idx, bid in enumerate(apps, 1):
            print(f"  [{idx:2d}/{len(apps)}] LAUNCH {bid} ...", end="", flush=True)
            m = sess.mark()
            t_start = time.monotonic()
            sess.send_cmd(f"LAUNCH {bid}")
            ack = sess.wait_for(r"\[N31-CTL-ACK\].*LAUNCH", since=m, timeout=8.0)
            if ack and "ok=0" in ack:
                time.sleep(1.5)
                m_retry = sess.mark()
                sess.send_cmd(f"LAUNCH {bid}")
                ack = sess.wait_for(r"\[N31-CTL-ACK\].*LAUNCH", since=m_retry, timeout=8.0) or ack
            base_bid = bid.split("-", 1)[0]
            bid_pat = rf"(?:{re.escape(bid)}|{re.escape(base_bid)})" if base_bid != bid else re.escape(bid)
            ready = sess.wait_for(rf"\[N31-APP-READY\]\s+bid={bid_pat}\b", since=m, timeout=args.app_timeout)
            launch_s = round(time.monotonic() - t_start, 2)
            # Let app finish painting past Default.png
            time.sleep(args.settle_app)
            st = query_status(sess, timeout=6.0)
            shot = sess.capture(out_dir / f"{idx:02d}_{bid}.png")
            new_lines = sess.lines_since(m)
            crashes = [ln for ln in new_lines if CRASH_RE.search(ln) and "N31-CTL-ACK" not in ln]

            still_front = (st.get("front") == bid)
            non_black = shot.get("non_black_pct", 0.0)
            same_as_hs = (shot.get("sha") and shot.get("sha") == hs_stats.get("sha"))
            ok = bool(ready) and (non_black >= 2.0) and (not same_as_hs) and (not crashes)
            if not still_front and st.get("front") not in (None, "none"):
                # Another app or SpringBoard took foreground (crashed back to HS)
                ok = False

            status_lbl = "PASS" if ok else "FAIL"
            if ok:
                passed += 1
            else:
                failed += 1
            reason_parts = []
            if not ack:
                reason_parts.append("no_ack")
            if not ready:
                reason_parts.append("no_app_ready")
            if non_black < 2.0:
                reason_parts.append(f"black({non_black}%)")
            if same_as_hs:
                reason_parts.append("unchanged_homescreen")
            if not still_front:
                reason_parts.append(f"front={st.get('front')}")
            if crashes:
                reason_parts.append(f"crash({len(crashes)})")
            reason = ",".join(reason_parts) if reason_parts else "ok"
            print(f" {status_lbl} ({launch_s}s, {non_black}% lit, bins={shot.get('distinct_bins')}, {reason})", flush=True)
            if crashes:
                for cl in crashes[:3]:
                    print(f"       CRASH: {cl[:140]}", flush=True)

            report["apps"][bid] = {
                "pass": ok,
                "reason": reason,
                "launch_seconds": launch_s,
                "ready_line": ready,
                "status_front": st.get("front"),
                "screenshot": shot,
                "crashes": crashes[:5],
            }

            # Return to Home Screen and kill app to keep 64 MiB DRAM clean
            sess.send_cmd("HOME")
            time.sleep(1.0)
            sess.send_cmd(f"KILL {bid}")
            time.sleep(0.8)

        # Optional extra UI checks
        if args.test_prefs:
            for pane in ("zoom", "advanced"):
                print(f"  [EXTRA] PREFS {pane} ...", end="", flush=True)
                m = sess.mark()
                sess.send_cmd(f"PREFS {pane}")
                sess.wait_for(r"\[N31-PREFS-NAV\]", since=m, timeout=12.0)
                time.sleep(2.0)
                shot = sess.capture(out_dir / f"extra_prefs_{pane}.png")
                report["extra_checks"][f"prefs_{pane}"] = shot
                print(f" non_black={shot.get('non_black_pct')}% bins={shot.get('distinct_bins')}", flush=True)
                sess.send_cmd("HOME")
                time.sleep(0.8)
                sess.send_cmd("KILL com.apple.Preferences")
                time.sleep(0.8)

        if args.test_powerdown:
            print("  [EXTRA] POWERDOWN overlay ...", end="", flush=True)
            sess.send_cmd("POWERDOWN")
            time.sleep(2.0)
            shot = sess.capture(out_dir / "extra_powerdown.png")
            report["extra_checks"]["powerdown"] = shot
            print(f" non_black={shot.get('non_black_pct')}% bins={shot.get('distinct_bins')}", flush=True)

        report["summary"] = {"total": len(apps), "passed": passed, "failed": failed}
        (out_dir / "report.json").write_text(json.dumps(report, indent=2))
        print(f"\n=== Summary [iOS {ver}]: {passed}/{len(apps)} PASSED, {failed} FAILED ===", flush=True)
        print(f"  Report: {out_dir / 'report.json'}", flush=True)
        return 0 if failed == 0 else 1
    finally:
        sess.stop()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", choices=["emu", "hw"], default="emu")
    ap.add_argument("--os", required=True, help="iOS version: 1, 2, 3, 4, 4.3.5, 5, 6, 7, 8, 9, 10")
    ap.add_argument("--image", default=None, help="Explicit rootfs image path (emu mode)")
    ap.add_argument("--out", default=None, help="Output directory for PNGs, logs, report.json")
    ap.add_argument("--keep-out", action="store_true", help="Do not wipe existing output dir")
    ap.add_argument("--apps", default=None, help="Comma-separated bundle IDs (default: LISTAPPS)")
    ap.add_argument("--max-apps", type=int, default=0, help="Limit number of apps tested")
    ap.add_argument("--boot-timeout", type=float, default=120.0, help="Seconds to wait for SpringBoard")
    ap.add_argument("--app-timeout", type=float, default=18.0, help="Seconds to wait for each app")
    ap.add_argument("--settle-boot", type=float, default=4.0, help="Seconds after SB ready before capture")
    ap.add_argument("--settle-app", type=float, default=2.0, help="Seconds after APP-READY before capture")
    ap.add_argument("--screenshot-mode", action="store_true", help="Pass n31_screenshot=1 bootarg")
    ap.add_argument("--extra-bootargs", default="", help="Extra kernel bootargs")
    ap.add_argument("--test-prefs", action="store_true", help="Also capture Settings -> Zoom & Advanced")
    ap.add_argument("--test-powerdown", action="store_true", help="Also capture Slide to Power Off overlay")
    args = ap.parse_args()
    return run_suite(args)


if __name__ == "__main__":
    raise SystemExit(main())
