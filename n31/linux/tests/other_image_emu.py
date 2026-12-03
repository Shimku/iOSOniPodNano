#!/usr/bin/env python3
"""An image on the Sailfish tile that says nothing about itself (no init.rc,
no nano-os.name, never writes /dev/.nano7-booted), like the first Sailfish
tile image (Nemo) on Nikita's iPod, started the way the tile starts it, in
NanoEmu, on the os-tiles linux.bin. The image is made here: busybox and an
/init that says it is up, then waits.

  tests/other_image_emu.py LINUX_BIN QEMU WORKDIR [--noboost]

  start:    PID 1 goes straight to Sailfish/sailfish.sqfs (no Linux home);
            stage 1 names it by its file name and its /init runs
  cpu:      684 MHz by default: stage 1 asks the kernel for it and the CPU
            line says how to stay at 342 (with --noboost the volume has
            Android/noboost and nothing is asked)
  status:   the start-up status lines leave the panel 60 s after the start
            (on the iPod they flickered over Nemo's screen, 2 Dec)
  back:     hold Home 2.5 s: the kernel restarts the iPod
  always:   no panic, flash file unchanged
Screenshots in WORKDIR/shots (status lines on, then after they went off).
"""
import hashlib, json, os, re, shutil, socket, subprocess, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
NOBOOST = "--noboost" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
BB = os.path.join(os.path.dirname(os.path.dirname(T)), "..", "build", "linux", "busybox-1.37.0", "busybox")
sys.path.insert(0, T)
import n7slot  # noqa: E402
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"bin": BIN, "noboost": NOBOOST, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


# the image: /init, busybox; nothing else
root = os.path.join(W, "root")
shutil.rmtree(root, ignore_errors=True)
os.makedirs(os.path.join(root, "bin"))
for x in ("dev", "proc", "sys", "tmp"):
    os.makedirs(os.path.join(root, x))
shutil.copy(os.path.abspath(BB), os.path.join(root, "bin", "busybox"))
os.symlink("busybox", os.path.join(root, "bin", "sh"))
open(os.path.join(root, "init"), "w").write(
    "#!/bin/sh\n/bin/busybox mount -t devtmpfs devtmpfs /dev\n/bin/busybox mount -t proc proc /proc\n"
    "echo 'other-image: up, pid' $$ > /dev/hvc0\n"
    "while :; do /bin/busybox sleep 60; done\n")
os.chmod(os.path.join(root, "init"), 0o755)
img = os.path.join(W, "other.sqfs")
os.path.exists(img) and os.unlink(img)
subprocess.run(["mksquashfs", root, img, "-comp", "lz4", "-all-root", "-noappend", "-quiet"], check=True,
               stdout=subprocess.DEVNULL)

d = os.path.join(W, "vol")
empty = os.path.join(W, "empty")
open(empty, "w").close()
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "40", "--add", img + "=Sailfish/sailfish.sqfs"]
               + (["--add", empty + "=Android/noboost"] if NOBOOST else []), check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "sailfish"))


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
        self.t0 = time.time()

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
        while time.time() < end and self.p.poll() is None:
            m = re.search(pat, self.text())
            if m:
                return m
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        im = Image.open(ppm)
        im.save(os.path.join(SHOTS, name + ".png"))
        os.unlink(ppm)
        return im

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


def band(im):
    """the status band's pixels (the panel's bottom 60 rows; the screendump
    may be the panel turned to landscape, so both long edges)"""
    im = im.convert("L")
    w, h = im.size
    boxes = [(0, h - 60, w, h)] if h > w else [(0, 0, 60, h), (w - 60, 0, w, h)]
    return [bytes(im.crop(x).getdata()) for x in boxes]


def lit(b):
    return max(sum(1 for p in x if p > 128) for x in b)


e = Emu()
try:
    up = e.wait(r"other-image: up", 180)
    txt = e.text()
    step("start", bool(up) and "android-stage1: sailfish.sqfs from Sailfish/sailfish.sqfs" in txt
         and "launcher: ready" not in txt, "image's /init ran" if up else "no 'other-image: up'")
    m = re.search(r"android-stage1: CPU (?:stays at )?(\d+) MHz \(([^)]*)\)", txt)
    asked = "nano7-cpufreq:" in txt.split("android-stage1: storage read-ahead")[-1]
    if NOBOOST:
        ok = bool(m) and m.group(1) == "342" and m.group(2) == "Android/noboost" and not asked
    else:
        ok = bool(m) and "Android/noboost" in m.group(2) and asked
    step("cpu", ok, (m.group(0) if m else "no CPU line") + ("; kernel asked for 684 MHz" if asked else ""))
    # status lines: while on they are redrawn with the time every 3 s (the
    # band changes); after "status lines off" nothing draws there any more
    # (the band stays as it was: this image never draws over it, the real
    # Sailfish and Nemo do)
    time.sleep(15)
    on1 = band(e.shot("01-status-a"))
    time.sleep(7)
    on2 = band(e.shot("02-status-b"))
    off = e.wait(r"nano7 status: sailfish\.sqfs: no home after 60 s, status lines off", 150)
    time.sleep(3)
    off1 = band(e.shot("03-off-a"))
    time.sleep(7)
    off2 = band(e.shot("04-off-b"))
    step("status", bool(off) and lit(on1) > 200 and on1 != on2 and off1 == off2,
         "on: %d pixels lit, %s; off: %s%s" % (lit(on1), "changing" if on1 != on2 else "NOT changing",
                                            "still" if off1 == off2 else "STILL CHANGING", "" if off else "; never said off"))
    e.key("home", hold=2.6)
    ok = e.wait(r"Home held for 2 seconds, restarting the iPod", 20)
    step("hold_home_restart", bool(ok), "")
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
    step("flash_unchanged", hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before, "")
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
