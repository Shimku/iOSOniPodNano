#!/usr/bin/env python3
"""Boot a Sailfish (Nemo) image in NanoEmu on the nano's Linux 6.18 with
the Android tile's PID 1 (stage 1 = android/rootfs/init: read-only image,
RAM overlay, zram) and record times, memory and screenshots.

  sfos_emu.py SQFS LINUX_BIN QEMU OUTDIR [--minutes N] [--script FILE]

The image goes on a test flash volume as Sailfish/sailfish.sqfs; the
Linux launcher comes up, then the serial shell writes that path to
/tmp/android.go (what the tile does when Start is tapped). CPU: cortex-a7
with neon=off,vfp-d32=off (the iPod's Cortex-A5 has VFPv4-D16, no NEON).
--script: python run with e (the emulator) after the boot, for tests.
"""
import hashlib, json, os, re, socket, subprocess, sys, time

SQ, BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:5])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
MINUTES = float(opt("--minutes", "8"))
SCRIPT = opt("--script", None)
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"sqfs": SQ, "bin": BIN, "steps": {}, "mem": []}


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))


d = os.path.join(W, "vol")
mb = int(os.path.getsize(SQ) / 1e6) + 40
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb),
                "--add", SQ + "=Sailfish/sailfish.sqfs"], check=True, stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
WAV = os.path.join(W, "audio.wav")


class Emu:
    def __init__(self, bundle):
        self.n = 0
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s,audio-out=%s" % (store, WAV)
        self.t0 = time.time()
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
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

    def t(self):
        return round(time.time() - self.t0, 1)

    def wait(self, pat, sec):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            if re.search(pat, self.text()):
                return True
            time.sleep(0.5)
        return False

    def run(self, line, t=60):
        self.n += 1
        mark = "ZZ%dQ" % self.n
        start = len(self.text())
        with open(self.inp, "a") as f:
            f.write("%s%s echo %s\n" % (line, "" if line.rstrip().endswith("&") else ";", mark.replace("Q", "\"\"Q")))
        end = time.time() + t
        while time.time() < end:
            out = self.text()[start:]
            if re.search(r"^%s" % mark, out, re.M):
                return [l for l in out.splitlines() if mark not in l and "ZZ%d" % self.n not in l]
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).save(path)
        os.unlink(ppm)
        return path

    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, vx, vy):
        self.touch(vx, vy, True); time.sleep(0.2); self.touch(vx, vy, False); time.sleep(0.5)

    # the panel's own upright 240 x 432 view (Sailfish is portrait)
    def ptap(self, px, py, hold=0.15):
        self.touch(py, 239 - px, True); time.sleep(hold); self.touch(py, 239 - px, False); time.sleep(0.6)

    def pswipe(self, x0, y0, x1, y1, n=8):
        self.touch(y0, 239 - x0, True); time.sleep(0.1)
        for k in range(1, n + 1):
            self.touch(y0 + (y1 - y0) * k // n, 239 - (x0 + (x1 - x0) * k // n), None); time.sleep(0.05)
        self.touch(y1, 239 - x1, False); time.sleep(0.8)

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


def mem(e, tag):
    out = e.run("cat /proc/meminfo", 40) or []
    keep = ("MemFree", "MemAvailable", "SwapTotal", "SwapFree")
    v = " ".join(re.sub(r"\s+", " ", l.strip()) for l in out if l.strip().startswith(keep))
    R["mem"].append((tag, e.t(), v))
    say("%s at %.0f s: %s" % (tag, e.t(), v))
    return v


e = Emu(BIN)
try:
    ok = e.wait(r"launcher: ready", 90)
    time.sleep(2)
    step("linux_home", ok, "launcher ready at %.0f s" % e.t())
    e.run("echo Sailfish/sailfish.sqfs > /tmp/android.go.new && mv /tmp/android.go.new /tmp/android.go &", 10)
    t_start = e.t()
    ok = e.wait(r"android-tile: Sailfish/sailfish.sqfs", 20)
    step("start", ok, "PID 1 got the image at %.0f s" % e.t())
    ok = e.wait(r"android-stage1: free before", 60)
    step("stage1", ok, "at %.0f s" % e.t())
    R["t_start"] = t_start
    if SCRIPT:
        exec(open(SCRIPT).read())
    else:
        end = time.time() + MINUTES * 60
        k = 0
        while time.time() < end and e.p.poll() is None:
            time.sleep(30); k += 1
            e.shot("t%03d" % (k * 30))
finally:
    txt = e.text()
    R["log_tail"] = txt[-4000:]
    for pat in ("SIGILL", "Illegal instruction", "Out of memory", "oom-killer", "Kernel panic", "Segmentation fault"):
        if pat in txt:
            R.setdefault("bad", []).append(pat)
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(20)
    except Exception:
        e.p.kill()
    R["flash_unchanged"] = hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before
    say("flash file unchanged: %s; bad: %s" % (R["flash_unchanged"], R.get("bad")))
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
