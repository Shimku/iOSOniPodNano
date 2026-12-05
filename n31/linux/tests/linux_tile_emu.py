#!/usr/bin/env python3
"""The Linux Home tile in NanoEmu, used the way a person uses it: "linux" in
the bundle's boot slot (tests/n7slot.py), the os-tiles linux.bin, a test
flash volume.

  tests/linux_tile_emu.py LINUX_BIN QEMU WORKDIR

  start:    PID 1 starts the shell on the screen (no Linux home, no Chat)
  hello:    the hello (os/nano-shrc) is drawn: the screen is not blank
  command:  "ls /mnt/ipod" typed on term's keyboard, then enter: the screen
            changes (the iPod's folders listed; shots/02-ls.png)
  exit:     "exit", enter: the shell ends and the iPod restarts
  always:   no panic, nothing killed for memory, flash file unchanged
Screenshots in WORKDIR/shots (01-hello.png is the one for people).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
import n7slot  # noqa: E402
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"bin": BIN, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


d = os.path.join(W, "vol")
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"], check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "linux"))

# term's letter keyboard in Linux's 432 x 240 view (initramfs/term.c, as tests/tiny21_emu.py)
ROWS = [[(c, 2) for c in "qwertyuiop"], [(c, 2) for c in "asdfghjkl-"],
        [("shift", 3)] + [(c, 2) for c in "zxcvbnm"] + [("del", 3)],
        [("123", 3), ("ctrl", 3), (" ", 4), (".", 2), ("/", 2), ("enter", 4), ("back", 2)]]
KEYS = {}
for r, row in enumerate(ROWS):
    u = 0
    for k, w in row:
        KEYS[k] = ((u * 432 // 20 + (u + w) * 432 // 20) // 2, 104 + r * 34 + 17)
        u += w


class Emu:
    def __init__(self):
        self.log = os.path.join(W, "log.txt")
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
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
        # Defender holds a fresh file for a moment (EPERM, 4 Dec): try again
        for k in range(20):
            try:
                return open(self.log, errors="replace").read()
            except PermissionError:
                time.sleep(0.5)
        return open(self.log, errors="replace").read()

    def wait(self, pat, sec, start=0):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            m = re.search(pat, self.text()[start:])
            if m:
                return m
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        Image.open(ppm).save(os.path.join(SHOTS, name + ".png"))
        os.unlink(ppm)

    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, vx, vy):
        self.touch(vx, vy, True); time.sleep(0.15); self.touch(vx, vy, False); time.sleep(0.25)

    def type(self, s):
        for ch in s:
            self.tap(*KEYS[ch])

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)




def lit(name):
    """share of pixels that are not black in a screenshot"""
    from PIL import Image
    im = Image.open(os.path.join(SHOTS, name + ".png")).convert("L")
    px = im.getdata()
    return sum(1 for p in px if p > 40) / len(px)


def diff(a, b):
    from PIL import Image, ImageChops, ImageStat
    A = Image.open(os.path.join(SHOTS, a + ".png")).convert("L")
    B = Image.open(os.path.join(SHOTS, b + ".png")).convert("L")
    return ImageStat.Stat(ImageChops.difference(A, B)).mean[0]


e = Emu()
try:
    ok = e.wait(r"nano7-boot: linux: a shell on the screen", 60)
    step("start", ok and "launcher: ready" not in e.text() and "llm:" not in e.text(), "PID 1 started the shell")
    time.sleep(8)
    e.shot("01-hello")
    step("hello", lit("01-hello") > 0.02, "%.1f%% of the screen lit (shots/01-hello.png)" % (100 * lit("01-hello")))
    e.type("ls /mnt/ipod")
    e.tap(*KEYS["enter"])
    time.sleep(4)
    e.shot("02-ls")
    step("command", diff("01-hello", "02-ls") > 1.0, "screen changed by %.1f (shots/02-ls.png)" % diff("01-hello", "02-ls"))
    at = len(e.text())
    e.type("exit")
    e.tap(*KEYS["enter"])
    ok = e.wait(r"(?s)the Linux shell ended, restarting the iPod.*?reboot: Restarting system", 30, at)
    step("exit", bool(ok), "")
finally:
    txt = e.text()
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(20)
    except Exception:
        e.p.kill()
    step("no_panic", "Kernel panic" not in txt, "")
    oom = [l for l in txt.splitlines() if re.search(r"Out of memory|oom-kill|signal 9", l)]
    step("no_oom", not oom, " | ".join(oom)[:300])
    step("flash_unchanged", hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before, "")
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
