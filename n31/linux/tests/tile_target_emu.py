#!/usr/bin/env python3
"""What a Home tile starts, in NanoEmu: the target goes into the bundle's boot
slot (tests/n7slot.py, as the iOS app does after its CRC check), and Linux's
PID 1 (android/tile/init) must start exactly that, with no Linux home.

  tests/tile_target_emu.py BIN QEMU OUTDIR --target TARGET [--img FILE]
      [--level off|bt] [--minutes N] [--add FILE=PATH ...]

TARGET: "android Android/android-1.6.sqfs", "android", "sailfish", "chat",
"linux" or "none" (slot left empty). With the lean linux.bin (make
os-tiles) "linux", "none" and a missing image end on os/no-home's "nothing
to start" screen; a missing image must never start another one.
The flash file must be unchanged afterwards. CPU: cortex-a7 with
neon=off,vfp-d32=off, as the other Android tests.
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
TARGET = opt("--target", "none")
WHAT = TARGET.split()[0]
IMG = opt("--img", "")
MINUTES = float(opt("--minutes", "4"))
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
import n7slot  # noqa: E402
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"target": TARGET, "bin": BIN, "steps": {}, "marks": {}}


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))


adds = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--add"]
if IMG and WHAT == "android" and not any("=Android/" in a for a in adds):
    adds.append(IMG + "=Android/" + os.path.basename(IMG))
if IMG and WHAT == "sailfish" and not any("=Sailfish/" in a for a in adds):
    adds.append(IMG + "=Sailfish/sailfish.sqfs")

d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)
mb = 48
for a in adds:
    src = a.split("=", 1)[0]
    if os.path.isfile(src):
        mb = max(mb, int(os.path.getsize(src) / 1e6) + 40)
cmd = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)]
for a in adds:
    cmd += ["--add", a]
subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

# the tile's choice, in the boot slot (nothing on the test volume says it)
b = bytearray(open(BIN, "rb").read())
if TARGET != "none":
    n7slot.write_target(b, TARGET)
BIN = os.path.join(W, "linux-slot.bin")
open(BIN, "wb").write(b)

log = os.path.join(W, "emu.log")
inp = os.path.join(W, "emu.in")
qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
open(inp, "w").close()
if os.path.exists(qmp):
    os.unlink(qmp)
env = dict(os.environ, NANO7_CTL_FILE=inp)
m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
t0 = time.time()
p = subprocess.Popen(
    [Q, "-M", m, "-cpu", CPU,
     "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % BIN,
     "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
     "-display", "none", "-qmp", "unix:%s,server,nowait" % qmp],
    cwd=W, env=env, stdout=open(log, "w"), stderr=subprocess.STDOUT)

def text():
    return open(log, errors="replace").read()

s = None
for _ in range(100):
    try:
        s = socket.socket(socket.AF_UNIX)
        s.connect(qmp)
        break
    except OSError:
        time.sleep(0.2)
if s is None:
    step("qmp", False, "no qmp")
    p.kill()
    sys.exit(1)
f = s.makefile("rw")
f.readline()

def cmd(ex, **a):
    f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
    f.flush()
    while True:
        r = json.loads(f.readline())
        if "return" in r or "error" in r:
            return r

cmd("qmp_capabilities")

def shot(name):
    from PIL import Image
    ppm = os.path.join(W, "s.ppm")
    cmd("screendump", filename=ppm)
    path = os.path.join(SHOTS, name + ".png")
    Image.open(ppm).save(path)
    os.unlink(ppm)
    return path

# What we look for
MARKS = {
    "target": "nano7-boot: target",
    "stage1": "android-stage1:",
    "chat": "nano7-boot: chat: starting",
    "missing": "Linux home instead",
    "no_home": "no-home: nothing to start",
    "linux_home": "Linux on the iPod nano 7G",
    "launcher": "launcher: ready",
    "android_home": "Displayed com.android.launcher",
    "android_home2": "Displayed activity com.android.launcher",
    "sfos": "lipstick",
    "panic": "Kernel panic",
}

deadline = time.time() + MINUTES * 60
seen = {}
try:
    while time.time() < deadline and p.poll() is None:
        txt = text()
        for k, pat in MARKS.items():
            if k not in seen and pat in txt:
                seen[k] = round(time.time() - t0, 1)
                say("%s at %.1f s" % (k, seen[k]))
        if "stage1" in seen and WHAT in ("android", "sailfish"):
            if "android_home" in seen or "android_home2" in seen or "sfos" in seen:
                time.sleep(5)
                break
            if time.time() - t0 >= seen["stage1"] + 40:
                break
        if "chat" in seen and time.time() - t0 >= seen["chat"] + 15:
            break
        if ("no_home" in seen or "linux_home" in seen or "launcher" in seen) and \
                time.time() - t0 >= min(v for k, v in seen.items() if k in ("no_home", "linux_home", "launcher")) + 8:
            break
        if "panic" in seen:
            break
        time.sleep(1)
finally:
    try:
        shot("end")
    except Exception as e:
        say("screenshot failed: %s" % e)
    p.terminate()
    try:
        p.wait(timeout=8)
    except subprocess.TimeoutExpired:
        p.kill()

R["marks"] = seen
txt = text()
sha_after = hashlib.sha256(open(store, "rb").read()).hexdigest()
step("flash_unchanged", sha_before == sha_after, "" if sha_before == sha_after else "store changed")

m = re.search(r"\[linux-shim\] boot target: (.*)", txt)
want = TARGET if TARGET != "none" else None
step("slot", (m.group(1).strip() if m else None) == want, "shim read: %s" % (m.group(1).strip() if m else "nothing"))
# is what the tile asked for on the test volume?
on_vol = {a.split("=", 1)[1] for a in adds}
named = TARGET.split()[1] if len(TARGET.split()) > 1 else None
if WHAT == "android":
    img_ok = (named in on_vol or "Android/" + str(named) in on_vol) if named else any(v.startswith("Android/") for v in on_vol)
elif WHAT == "sailfish":
    img_ok = "Sailfish/sailfish.sqfs" in on_vol
else:
    img_ok = True
if WHAT in ("android", "sailfish") and img_ok:
    step("stage1_no_home", "stage1" in seen and "linux_home" not in seen and "no_home" not in seen,
         "stage1 at %s s" % seen.get("stage1"))
    if named:
        step("the_chosen_image", ("android-stage1:" in txt) and (named in txt.split("android-stage1:", 1)[1][:4000]),
             "stage 1 started %s" % named)
elif WHAT in ("android", "sailfish"):
    step("missing_said", "missing" in seen, "PID 1 said the image is missing")
    step("no_other_image", "stage1" not in seen, "stage 1 did not start (stage1 at %s)" % seen.get("stage1"))
    step("nothing_to_start", "no_home" in seen or "linux_home" in seen, "no-home at %s" % seen.get("no_home"))
elif WHAT == "chat":
    step("chat_started", "chat" in seen, "at %s s" % seen.get("chat"))
    step("no_home_chat", "no_home" not in seen and "linux_home" not in seen and "stage1" not in seen, "")
    step("chat_alive", "chat" in seen and not re.search(r"term: .*(error|failed)|llm: .*(error|cannot)", txt), "")
else:
    step("nothing_to_start", "no_home" in seen or "linux_home" in seen or "launcher" in seen,
         "no_home=%s linux_home=%s" % (seen.get("no_home"), seen.get("linux_home")))
    step("no_android", "stage1" not in seen, "stage1 at %s" % seen.get("stage1"))

step("no_panic", "panic" not in seen, "panic at %s" % seen.get("panic"))
open(os.path.join(W, "result.json"), "w").write(json.dumps(R, indent=2) + "\n")
fail = [k for k, v in R["steps"].items() if not v["ok"]]
print("RESULT %s %s" % (TARGET, "PASS" if not fail else "FAIL " + ",".join(fail)))
sys.exit(1 if fail else 0)
