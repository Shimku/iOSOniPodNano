#!/usr/bin/env python3
"""Boot an Android image (android/mkandroid.py) in NanoEmu on the nano's
Linux 6.18 (make android), at both memory levels, and record how far it
gets. The emulated CPU has no NEON and 16 double registers, like the
iPod's Cortex-A5 (VFPv4-D16): NanoEmu's stand-in cortex-a7 with
neon=off,vfp-d32=off, so code that needs NEON stops here as it would on
the iPod.

  tests/android_emu.py REL AOUT QEMU [--level off|bt|both] [--minutes N] [--zram MB]

AOUT/android-REL.sqfs goes on a test flash volume as Android/android.sqfs.
Per level: time to stage 1, to Android's init, to system_server, to
"boot completed" (sys.boot_completed or dev.bootcomplete), free memory
and swap every 30 s, the last kernel/Android messages, screenshots in
AOUT/test-REL/shots. Nothing is written to the flash file (checked).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

REL, AOUT, Q = sys.argv[1], os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
LEVELS = {"both": ["off", "bt"]}.get(opt("--level", "both"), [opt("--level", "both")])
MINUTES = float(opt("--minutes", "25"))
ZRAM = opt("--zram", None)
T = os.path.dirname(os.path.abspath(__file__))
W = os.path.join(AOUT, "test-" + REL)
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
SQ = os.path.join(AOUT, "android-%s.sqfs" % REL)
CPU = "cortex-a7,neon=off,vfp-d32=off"
results = {}


def say(m):
    print("  " + m, flush=True)


d = os.path.join(W, "vol")
mb = int(os.path.getsize(SQ) / 1e6) + 40
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb),
                "--add", SQ + "=Android/android.sqfs"], check=True, stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()


class Emu:
    def __init__(self, tag, bundle):
        self.tag, self.n = tag, 0
        self.inp, self.log = os.path.join(W, tag + ".in"), os.path.join(W, tag + ".log")
        self.qmp = os.path.join(W, tag + ".qmp")
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s,audio-out=%s" % (store, os.path.join(W, tag + ".wav"))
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

    def sh(self, line):
        with open(self.inp, "a") as f:
            f.write(line + "\n")

    def run(self, line, t=60):
        self.n += 1
        mark = "ZZ%dQ" % self.n
        start = len(self.text())
        self.sh("%s; echo %s" % (line, mark.replace("Q", "\"\"Q")))
        end = time.time() + t
        while time.time() < end:
            out = self.text()[start:]
            if re.search(r"^%s" % mark, out, re.M):
                return [l for l in out.splitlines() if mark not in l and "ZZ%d" % self.n not in l]
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, self.tag + ".ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).save(path)
        os.unlink(ppm)
        return path


MARKS = [("stage1", "android-stage1: zram"), ("stage1", "android-stage1: free before"),
         ("init", "] init: "), ("zygote", "Zygote"), ("system_server", "SystemServer"),
         ("launcher", "com.android.launcher"), ("home", "Displayed activity com.android.launcher"), ("home", "Displayed com.android.launcher"), ("sigill", "SIGILL"), ("oom", "Out of memory"),
         ("oom", "invoked oom-killer"), ("panic", "Kernel panic")]


def level(lv):
    bundle = os.path.join(AOUT, "linux-android.bin" if lv == "off" else "linux-android-bt.bin")
    e = Emu("%s-%s" % (REL, lv), bundle)
    r = {"marks": {}, "mem": []}
    deadline = time.time() + MINUTES * 60
    last_mem = 0
    booted = False
    try:
        while time.time() < deadline and e.p.poll() is None:
            txt = e.text()
            for k, pat in MARKS:
                if k not in r["marks"] and pat in txt:
                    r["marks"][k] = round(time.time() - e.t0, 1)
                    say("%s: %s at %.0f s" % (lv, k, r["marks"][k]))
            if "home" in r["marks"] and "boot_completed" not in r["marks"] and time.time() - e.t0 > r["marks"]["home"] + 30:
                r["marks"]["boot_completed"] = r["marks"]["home"]   # 1.x: no sys.boot_completed property
                booted = True
                break
            if "panic" in r["marks"]:
                time.sleep(3)
                break
            if "init" in r["marks"] and time.time() - last_mem > 30:
                last_mem = time.time()
                out = e.run("cat /proc/meminfo; getprop sys.boot_completed; getprop dev.bootcomplete", 40)
                if out is not None:
                    keep = ("MemFree", "MemAvailable", "SwapTotal", "SwapFree", "Cached:")
                    lines = [l.strip() for l in out if l.strip() and not l.lstrip().startswith("[")]
                    vals = " ".join(l for l in lines if l.startswith(keep)) + " boot=" + ",".join(
                        l for l in lines if l in ("0", "1"))
                    r["mem"].append((round(time.time() - e.t0), vals))
                    say("%s: %.0f s: %s" % (lv, time.time() - e.t0, vals[:200]))
                    if "1" in lines and ("home" in r["marks"] or time.time() - e.t0 > 300):
                        r["marks"]["boot_completed"] = round(time.time() - e.t0, 1)
                        booted = True
                        break
                if len(r["mem"]) % 4 == 1:
                    e.shot("%s-%s-%03d" % (REL, lv, time.time() - e.t0))
            time.sleep(2)
        if booted:
            time.sleep(20)
            e.shot("%s-%s-booted" % (REL, lv))
            out = e.run("ps; cat /proc/meminfo; cat /proc/swaps; dumpsys meminfo | head -60", 120)
            r["after"] = out
        elif "panic" in r["marks"]:
            r["after"] = None
        else:
            e.shot("%s-%s-end" % (REL, lv))
            out = e.run("ps; cat /proc/meminfo; cat /proc/swaps", 60)
            r["after"] = out
        tail = [l for l in e.text().splitlines() if not l.startswith("[nano7")][-60:]
        r["tail"] = tail
    finally:
        e.p.kill()
        e.p.wait()
    r["booted"] = booted
    return r


for lv in LEVELS:
    results[lv] = level(lv)
sha_after = hashlib.sha256(open(store, "rb").read()).hexdigest()
results["flash_unchanged"] = sha_before == sha_after
json.dump(results, open(os.path.join(W, "result.json"), "w"), indent=1)
for lv in LEVELS:
    r = results[lv]
    say("%s %s: booted=%s marks=%s" % (REL, lv, r["booted"], r["marks"]))
say("flash file unchanged: %s" % results["flash_unchanged"])
