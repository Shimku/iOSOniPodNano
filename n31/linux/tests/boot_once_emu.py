#!/usr/bin/env python3
"""Direct Home-tile boot in NanoEmu: /iOS/.boot-once on a test volume,
the sailfish-tile linux.bin, and an Android or Sailfish image.

  tests/boot_once_emu.py BIN QEMU OUTDIR --once android|linux|sailfish
      [--img FILE] [--level off|bt] [--minutes N] [--add FILE=PATH ...]

The flash file must be unchanged afterwards. CPU: cortex-a7 with
neon=off,vfp-d32=off, as the other Android tests.
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
ONCE = opt("--once", "android")
IMG = opt("--img", "")
MINUTES = float(opt("--minutes", "4"))
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"once": ONCE, "bin": BIN, "steps": {}, "marks": {}}


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))


adds = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--add"]
if IMG and ONCE == "android" and not any("=Android/" in a for a in adds):
    adds.append(IMG + "=Android/" + os.path.basename(IMG))
if IMG and ONCE == "sailfish" and not any("=Sailfish/" in a for a in adds):
    adds.append(IMG + "=Sailfish/sailfish.sqfs")

d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)
boot = os.path.join(d, "boot-once.txt")
open(boot, "w").write(ONCE + "\n")
adds = [boot + "=iOS/.boot-once"] + adds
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

log = os.path.join(W, "emu.log")
inp = os.path.join(W, "emu.in")
qmp = os.path.join(W, "emu.qmp")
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
    "boot_once": "boot-once:",
    "stage1": "android-stage1:",
    "linux_home": "Linux on the iPod nano 7G",
    "launcher": "launcher:",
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
        if ONCE in ("android", "sailfish"):
            if "stage1" in seen and "linux_home" not in seen:
                # enough to prove we skipped the Linux home; wait a little for a shot
                if time.time() - t0 >= seen["stage1"] + 8:
                    break
            if "android_home" in seen or "android_home2" in seen or "sfos" in seen:
                time.sleep(5)
                break
        else:
            if "linux_home" in seen or "launcher" in seen:
                if time.time() - t0 >= list(seen.values())[0] + 6:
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

if ONCE == "android":
    step("skipped_linux_home", "stage1" in seen and "linux_home" not in seen and "launcher" not in txt.split("android-stage1:")[0] if "android-stage1:" in txt else False,
         "stage1=%s linux_home=%s" % (seen.get("stage1"), seen.get("linux_home")))
    step("android_stage1", "stage1" in seen, "at %s s" % seen.get("stage1"))
    # home is nice but not required for this test (1.6 is ~25 s; short runs may stop at stage1)
    if "android_home" in seen or "android_home2" in seen:
        step("android_home", True, "at %s s" % (seen.get("android_home") or seen.get("android_home2")))
elif ONCE == "sailfish":
    step("skipped_linux_home", "stage1" in seen and "linux_home" not in seen,
         "stage1=%s linux_home=%s" % (seen.get("stage1"), seen.get("linux_home")))
    step("sailfish_stage1", "stage1" in seen, "at %s s" % seen.get("stage1"))
else:
    step("linux_home", "linux_home" in seen or "launcher" in seen,
         "home=%s launcher=%s" % (seen.get("linux_home"), seen.get("launcher")))
    step("no_android", "stage1" not in seen, "stage1 at %s" % seen.get("stage1"))

step("no_panic", "panic" not in seen, "panic at %s" % seen.get("panic"))
open(os.path.join(W, "result.json"), "w").write(json.dumps(R, indent=2) + "\n")
fail = [k for k, v in R["steps"].items() if not v["ok"]]
print("RESULT %s %s" % (ONCE, "PASS" if not fail else "FAIL " + ",".join(fail)))
sys.exit(1 if fail else 0)
