#!/usr/bin/env python3
"""Drive Android in NanoEmu by hand, one command at a time (for making
screenshots and looking into things): it starts the tile linux.bin with
android-REL.sqfs (and any files put on the volume, as android_tile_emu.py),
waits for the home screen, then reads commands appended to WORKDIR/cmds.txt
and writes what each did to WORKDIR/out.txt ("DONE n ..." after each).

  tests/android_drive.py REL IMGDIR LINUX_BIN QEMU WORKDIR [--ipod-add SRC=DEST]...

Commands (Android's 240 x 432 view, upright):
  tap X Y            a short touch          long X Y [MS]   press and hold
  drag X0 Y0 X1 Y1 [HOLDMS]   hold, then move and let go
  swipe X0 Y0 X1 Y1  a quick swipe          key NAME        home, esc, spc, up, down, p...
  shot NAME          screenshot to WORKDIR/shots/NAME.png
  sh COMMAND         run in Android's serial console, its output in out.txt
  sleep S            wait                   quit            stop the emulator
Nothing is written to the flash file (checked at quit).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

REL, IMGS, BIN, Q, W = sys.argv[1], *(os.path.abspath(a) for a in sys.argv[2:6])
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
import n7slot  # noqa: E402
ADDS = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-add"]
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CMDS, OUT = os.path.join(W, "cmds.txt"), os.path.join(W, "out.txt")
open(CMDS, "w").close()
open(OUT, "w").close()


def out(m):
    with open(OUT, "a") as f:
        f.write(m.rstrip("\n") + "\n")


d = os.path.join(W, "vol")
img = os.path.join(IMGS, "android-%s.sqfs" % REL)
adds = ["--add", img + "=Android/android-%s.sqfs" % REL]
mb = os.path.getsize(img) // 1000000 + 40
for a in ADDS:
    src, dest = a.split("=", 1)
    adds += ["--add", os.path.abspath(src) + "=" + dest]
    mb += os.path.getsize(src) // 1000000 + 1
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)] + adds,
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "android Android/android-%s.sqfs" % REL))
inp, log = os.path.join(W, "in.txt"), os.path.join(W, "log.txt")
open(inp, "w").close()
qmp = "/tmp/n7drive-%d.sock" % os.getpid()
m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
p = subprocess.Popen([Q, "-M", m, "-cpu", "cortex-a7,neon=off,vfp-d32=off",
                      "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
                      "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
                      "-display", "none", "-qmp", "unix:%s,server,nowait" % qmp] + os.environ.get("QEMU_EXTRA", "").split(),
                     cwd=W, env=dict(os.environ, NANO7_CTL_FILE=inp), stdout=open(log, "w"), stderr=subprocess.STDOUT)
for _ in range(100):
    try:
        s = socket.socket(socket.AF_UNIX)
        s.connect(qmp)
        break
    except OSError:
        time.sleep(0.2)
f = s.makefile("rw")
f.readline()


def cmd(ex, **a):
    f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
    f.flush()
    while True:
        r = json.loads(f.readline())
        if "return" in r or "error" in r:
            return r


def text():
    for k in range(20):
        try:
            return open(log, errors="replace").read()
        except PermissionError:
            time.sleep(0.5)
    return ""


cmd("qmp_capabilities")
n_run = 0


def run(line, t=120):
    global n_run
    n_run += 1
    mark = "ZZ%dQ" % n_run
    start = len(text())
    with open(inp, "a") as g:
        g.write("%s%s echo %s\n" % (line, "" if line.rstrip().endswith("&") else ";", mark.replace("Q", "\"\"Q")))
    end = time.time() + t
    while time.time() < end:
        o = text()[start:]
        if re.search(r"^%s" % mark, o, re.M):
            return [l for l in o.splitlines() if mark not in l and "ZZ%d" % n_run not in l]
        time.sleep(0.5)
    return ["(no answer in %d s)" % t]


def touch(px, py, down):
    vx, vy = py, 239 - px          # Linux's 432 x 240 sideways view
    ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
          {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
    if down is not None:
        ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
    cmd("input-send-event", events=ev)


def move(x0, y0, x1, y1, steps, dt):
    for k in range(1, steps + 1):
        touch(x0 + (x1 - x0) * k // steps, y0 + (y1 - y0) * k // steps, None)
        time.sleep(dt)


def shot(name):
    from PIL import Image
    ppm = os.path.join(W, "s.ppm")
    cmd("screendump", filename=ppm)
    Image.open(ppm).save(os.path.join(SHOTS, name + ".png"))
    os.unlink(ppm)


ok = False
end = time.time() + float(os.environ.get("DRIVE_MINUTES", "10")) * 60
while time.time() < end and p.poll() is None:
    if re.search(r"Displayed (activity )?com\.android\.launcher", text()):
        ok = True
        break
    time.sleep(1)
out("HOME %s at %.0f s" % ("up" if ok else "never", time.time() - (end - float(os.environ.get("DRIVE_MINUTES", "10")) * 60)))
done = 0
while p.poll() is None:
    lines = open(CMDS).read().splitlines()
    if len(lines) <= done:
        time.sleep(0.5)
        continue
    line = lines[done].strip()
    done += 1
    a = line.split()
    if not a:
        out("DONE %d" % done)
        continue
    try:
        if a[0] == "tap":
            touch(int(a[1]), int(a[2]), True); time.sleep(0.15); touch(int(a[1]), int(a[2]), False); time.sleep(0.5)
        elif a[0] == "long":
            touch(int(a[1]), int(a[2]), True); time.sleep(int(a[3]) / 1000 if len(a) > 3 else 1.5)
            touch(int(a[1]), int(a[2]), False); time.sleep(0.5)
        elif a[0] == "drag":
            x0, y0, x1, y1 = map(int, a[1:5])
            touch(x0, y0, True); time.sleep(int(a[5]) / 1000 if len(a) > 5 else 1.5)
            move(x0, y0, x1, y1, 20, 0.08); time.sleep(0.6)
            touch(x1, y1, False); time.sleep(0.8)
        elif a[0] == "swipe":
            x0, y0, x1, y1 = map(int, a[1:5])
            touch(x0, y0, True); time.sleep(0.1); move(x0, y0, x1, y1, 8, 0.04); touch(x1, y1, False); time.sleep(0.8)
        elif a[0] == "key":
            for down in (True, False):
                cmd("input-send-event", events=[{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": a[1]}}}])
                time.sleep(0.3)
        elif a[0] == "shot":
            shot(a[1])
        elif a[0] == "sh":
            for l in run(line[3:]):
                out("  " + l.rstrip()[:300])
        elif a[0] == "sleep":
            time.sleep(float(a[1]))
        elif a[0] == "quit":
            break
        else:
            out("  unknown: " + line)
    except Exception as ex:
        out("  error: %r" % ex)
    out("DONE %d %s" % (done, line[:60]))
try:
    cmd("quit")
except Exception:
    pass
try:
    p.wait(20)
except Exception:
    p.kill()
out("QUIT flash %s" % ("unchanged" if hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before else "CHANGED"))
