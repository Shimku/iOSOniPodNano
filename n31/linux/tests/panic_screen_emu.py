#!/usr/bin/env python3
"""What the iPod shows when the kernel stops, in NanoEmu, on the lean
linux.bin (make os-tiles). The boot slot is left empty, so PID 1 ends on
os/no-home with a serial shell; from it the kernel is made to crash on
purpose (echo c > /proc/sysrq-trigger: a NULL pointer write, then
oops=panic). A soft lockup ends the same way (BOOTPARAM_SOFTLOCKUP_PANIC):

  panic:    the kernel log says it panicked and restarts in 10 s
  screen:   the status lines show STOPPED (lcd.c's panic dump: frames sent
            from panic() itself, the refresh work no longer runs), read back
            from the screen 5 s into the 10 s wait, after the kernel's last
            lines: the first line's yellow is there. (This crash calls
            panic() directly, so there is no fault or PC line to show.)
  restart:  after the 10 s, the kernel writes the iPod's restart register
            (NanoEmu does not restart; its log shows the write)
Screenshot in WORKDIR/shots/01-stopped.png.

  tests/panic_screen_emu.py BUNDLE QEMU WORKDIR
"""
import json, os, re, socket, subprocess, sys, time

BUNDLE, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
CPU = "cortex-a7,neon=off,vfp-d32=off"
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
R = {"bundle": BUNDLE, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "16"], check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")


class Emu:
    def __init__(self):
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % BUNDLE,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp, "-no-reboot"],
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        for _ in range(100):
            try:
                self.s = socket.socket(socket.AF_UNIX)
                self.s.connect(self.qmp)
                break
            except OSError:
                time.sleep(0.2)
        self.f = self.s.makefile("rw")
        self.f.readline()
        self.cmd("qmp_capabilities")

    def cmd(self, ex, **a):
        self.f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r or "error" in r:
                return r

    def text(self):
        return open(self.log, errors="replace").read()

    def wait(self, pat, sec):
        end = time.time() + sec
        while time.time() < end:
            m = re.search(pat, self.text())
            if m:
                return m
            if self.p.poll() is not None:
                return re.search(pat, self.text())
            time.sleep(0.2)
        return None

    def send(self, line):
        with open(self.inp, "a") as f:
            f.write(line + "\n")

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        im = Image.open(ppm).convert("RGB")
        im.save(os.path.join(SHOTS, name + ".png"))
        os.unlink(ppm)
        return im


def band_info(im):
    """yellow (first status line) and white (the others) pixels in the
    status band, the panel's bottom 48 rows (either long edge if the
    screendump is the panel turned to landscape)"""
    w, h = im.size
    boxes = [(0, h - 48, w, h)] if h > w else [(0, 0, 48, h), (w - 48, 0, w, h)]
    best = (0, 0)
    for b in boxes:
        px = list(im.crop(b).getdata())
        yel = sum(1 for r, g, bb in px if r > 200 and 150 < g < 240 and bb < 120)
        wht = sum(1 for r, g, bb in px if r > 200 and g > 200 and bb > 200)
        best = max(best, (yel, wht))
    return best


e = Emu()
try:
    up = e.wait(r"no-home: nothing to start", 120)
    step("shell", bool(up), "serial shell up")
    time.sleep(2)
    e.send("echo c > /proc/sysrq-trigger")
    m = e.wait(r"Kernel panic - not syncing: ([^\n]*)", 60)
    re10 = e.wait(r"Rebooting in 10 seconds", 10)
    step("panic", bool(m) and bool(re10), (m.group(1).strip() if m else "no panic line") + ("; restart in 10 s" if re10 else ""))
    time.sleep(5)
    yel, wht = band_info(e.shot("01-stopped"))
    step("screen", yel > 150, "status band: %d yellow, %d white pixels" % (yel, wht))
    t0 = time.time()
    wd = e.wait(r"(?s)Rebooting in 10 seconds.*W32 addr=0x3c800000 value=0x00100000", 30)
    step("restart", bool(wd), "the restart register written%s" % ("" if wd else ": NOT seen within 30 s"))
finally:
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(10)
    except Exception:
        e.p.kill()
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
