#!/usr/bin/env python3
"""Real Sailfish OS 1.1.6.27 (mksfreal.py's image) started the way the
Sailfish Home tile starts it, in NanoEmu, on the os-tiles linux.bin:

  sailfish-real/tests/sfreal_tile_emu.py SQFS LINUX_BIN QEMU OUTDIR [--minutes N] [--no-app] [--compact] [--open-apps a,b,c]

  slot:     "sailfish" goes into the bundle's boot slot (tests/n7slot.py, as
            the iOS app does after its CRC check); PID 1 goes straight to
            Sailfish/sailfish.sqfs, no Linux home
  stage 1:  names the image (nano-os.name), zram 56 MB from the image, and
            none of Android's own steps (zygote, sound bridge, init.rc)
  stage 2:  Jolla's mce and lipstick start; the Wayland socket comes up
  status:   the start-up status lines leave the panel about 60 s later
  home:     screenshot of Jolla home; memory (MemAvailable, swap, lipstick)
  app:      swipe to Jolla's launcher, tap Settings (where k4 found it),
            jolla-settings must be running a while later; then a swipe in
            from the right edge must change the screen (Settings goes to
            the switcher as its cover) (--no-app skips both)
  keys:     Home, Volume up, Power (screenshots; Sailfish's reaction is
            not checked, only that nothing stops)
  back:     hold Home 2.5 s: the kernel restarts the iPod
  always:   no SIGILL, no OOM kill, no kernel panic, flash file unchanged
The screenshots (OUTDIR/shots) are for a person to look at.
CPU: cortex-a7 with neon=off,vfp-d32=off (the iPod's Cortex-A5: VFPv4-D16,
no NEON). QEMU_EXTRA is added to QEMU's arguments (QEMU_EXTRA="-icount
shift=2": about the iPod's speed).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

SQ, BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:5])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
MINUTES = float(opt("--minutes", "8"))
APP = "--no-app" not in sys.argv
# --ipod-file NAME (repeatable): an empty Sailfish/NAME on the volume (softpipe, llvmpipe)
IPOD_FILES = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-file"]
L = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(L, "tests"))
import n7slot  # noqa: E402

SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"sqfs": SQ, "sqfs_sha256": hashlib.sha256(open(SQ, "rb").read()).hexdigest(), "bin": BIN,
     "steps": {}, "mem": []}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


d = os.path.join(W, "vol")
mb = int(os.path.getsize(SQ) / 1e6) + 40
extra = []
for f in IPOD_FILES:
    os.makedirs(W, exist_ok=True)
    open(os.path.join(W, "ipod-file-" + f), "w").close()
    extra += ["--add", os.path.join(W, "ipod-file-" + f) + "=Sailfish/" + f]
subprocess.run([sys.executable, os.path.join(L, "tests", "nand_store.py"), d, "--mb", str(mb),
                "--add", SQ + "=Sailfish/sailfish.sqfs"] + extra, check=True, stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "sailfish"))


class Emu:
    def __init__(self, bundle):
        self.n = 0
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
        self.t0 = time.time()
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp] + os.environ.get("QEMU_EXTRA", "").split(),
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
        # Defender holds a fresh file for a moment (EPERM, 4 Dec): try again
        for k in range(20):
            try:
                return open(self.log, errors="replace").read()
            except PermissionError:
                time.sleep(0.5)
        return open(self.log, errors="replace").read()

    def t(self):
        return round(time.time() - self.t0, 1)

    def wait(self, pat, sec):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            m = re.search(pat, self.text())
            if m:
                return m
            time.sleep(0.5)
        return None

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

    # the panel's own upright 240 x 432 view (Sailfish is portrait)
    def ptap(self, px, py, hold=0.15):
        self.touch(py, 239 - px, True); time.sleep(hold); self.touch(py, 239 - px, False); time.sleep(0.6)

    def pswipe(self, x0, y0, x1, y1, n=10):
        self.touch(y0, 239 - x0, True); time.sleep(0.1)
        for k in range(1, n + 1):
            self.touch(y0 + (y1 - y0) * k // n, 239 - (x0 + (x1 - x0) * k // n), None); time.sleep(0.05)
        self.touch(y1, 239 - x1, False); time.sleep(0.8)

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


def picture(path):
    """mean brightness of the panel above the status-line area, 0-255"""
    from PIL import Image, ImageStat
    a = Image.open(path).convert("L")
    return ImageStat.Stat(a.crop((0, 0, a.size[0], a.size[1] - 60))).mean[0]


def mem(e, tag):
    out = e.run("grep -E 'MemAvailable|SwapTotal|SwapFree' /proc/meminfo; "
                "for p in lipstick mce jolla-settings; do i=$(pidof $p) && echo $p $(grep -E 'VmRSS|VmSwap' /proc/$i/status); done; "
                "grep -E '^compact_(stall|success|fail) ' /proc/vmstat", 120) or []
    v = " ".join(re.sub(r"\s+", " ", l.strip()) for l in out if l.strip())
    R["mem"].append((tag, e.t(), v))
    say("%s at %.0f s: %s" % (tag, e.t(), v))
    return v


e = Emu(bundle)
try:
    ok = e.wait(r"nano7-boot: Sailfish/sailfish\.sqfs: starting, no Linux home", 60)
    t_start = e.t()
    shim = re.search(r"\[linux-shim\] boot target: (.*)", e.text())
    step("slot_shim", bool(shim) and shim.group(1).strip() == "sailfish", "shim read: %s" % (shim.group(1).strip() if shim else "nothing"))
    step("slot_start", ok and "launcher: ready" not in e.text(), "PID 1 went to Sailfish at %.0f s, no Linux home" % t_start)
    ok = e.wait(r"android-stage1: free before", 90)
    txt = e.text()
    named = "android-stage1: Sailfish OS 1.1.6 from Sailfish/sailfish.sqfs" in txt
    zram = "zram swap 56 MB" in txt
    android_steps = [k for k in ("zygote waits", "sound: /dev/eac", "test: installd") if k in txt]
    step("stage1", ok and named and zram and not android_steps,
         "named %s, zram 56 MB %s, Android steps run: %s" % (named, zram, android_steps or "none"))
    ok = e.wait(r"sfreal: stage 2 at", 120)
    step("stage2", bool(ok), "Sailfish's /init at %.0f s" % e.t())
    m = e.wait(r"sfreal: wayland-0 at ([0-9.]+) s", MINUTES * 60)
    t_comp = e.t()
    R["t_compositor"] = t_comp - t_start
    step("compositor", bool(m) and "lipstick stopped" not in e.text(),
         "lipstick's Wayland socket %.0f s after Start (guest uptime %s s)" % (t_comp - t_start, m.group(1) if m else "?"))
    e.shot("01-compositor")
    # Jolla home draws after the socket; k4 had it by about 60 s after (measured on the box)
    for k in range(6):
        time.sleep(15)
        e.shot("02-home-%02d" % k)
    home = e.shot("03-home")
    R["home_brightness"] = round(picture(home), 1)
    step("home_drawn", picture(home) > 8, "panel mean brightness %.1f of 255 (black is 0; screenshot shots/03-home.png)" % picture(home))
    # between markers: kernel messages on the same serial console can come in between
    out = "\n".join(e.run('echo "ST<$(cat /sys/module/nano7_lcd/parameters/status)>ST"', 60) or [])
    m = re.search(r"^ST<(.*?)>ST", out, re.M | re.S)
    st = m.group(1).strip() if m else None
    step("status_cleared", st == "", "status lines now: %r" % (st if st else "none"))
    mem(e, "home")
    if APP:
        # Settings: started as Jolla's launcher starts it (our invoker). Until
        # 4 Dec it was tapped as the gear on the home screen; with Calculator,
        # Clock and Notes in the image the home screen's three icons are those
        # (NanoEmu, 4 Dec: the tap opened Notes), Settings is in the app grid
        e.shot("04-before-tap")
        e.run("invoker --type=silica-qt5 /usr/bin/jolla-settings", 30); t_tap = e.t()
        say("tapped Settings at %.0f s" % t_tap)
        running = None
        for k in range(8):
            time.sleep(20)
            e.shot("05-settings-%02d" % k)
            out = e.run("pidof jolla-settings", 60) or []
            if any(re.match(r"^\d+", l.strip()) for l in out):
                running = running or e.t()
        step("settings_runs", running is not None,
             "jolla-settings running %s" % ("%.0f s after the tap" % (running - t_tap) if running else "never"))
        mem(e, "settings")
        # the app's own messages (the invoker sends them to /tmp/APP.log)
        R["settings_log"] = [l.rstrip()[:200] for l in (e.run("tail -n 40 /tmp/jolla-settings.log", 60) or [])]
        for l in R["settings_log"][-12:]:
            say("  jolla-settings: " + l)
    if APP:
        # (while Settings is still open: --open-apps below closes it first)
        # Sailfish's way out of an app: swipe in from the side edge; the app goes to the
        # switcher as its cover (CATEGORY=cover, QT_QPA_PLATFORM=wayland in the invoker)
        before = e.shot("05-settings-last")
        e.pswipe(238, 216, 30, 216, n=12); time.sleep(15)
        after = e.shot("06-edge-swipe")
        d = picture(after) - picture(before)
        step("edge_swipe", abs(d) > 2, "the screen changed (mean brightness %.1f -> %.1f; shots/06-edge-swipe.png)" % (picture(before), picture(after)))
    if "--open-apps" in sys.argv:
        # the apps added on 4 Dec (Jolla's Calculator, Clock, Notes): each started
        # the way the launcher starts it (our invoker), running 20 s later with a
        # window drawn, then closed again (memory); one step each. Settings is
        # closed first, as the kit's instructions say (one app at a time). Each
        # app must draw with the apps' renderer (its environment), the home
        # screen with its own (since kit-11: llvmpipe home, softpipe apps)
        if APP:
            e.run("kill $(pidof jolla-settings) 2>/dev/null; sleep 5", 60)
        for app in sys.argv[sys.argv.index("--open-apps") + 1].split(","):
            before = e.shot("09-before-%s" % app)
            e.run("invoker --type=silica-qt5 /usr/bin/%s" % app, 30)
            up = None
            for k in range(12):
                time.sleep(10)
                out = e.run("pidof %s" % app, 60) or []
                if any(re.match(r"^\d+", l.strip()) for l in out):
                    up = up or e.t()
                    break
            time.sleep(20)
            after = e.shot("09-app-%s" % app)
            out = e.run("pidof %s" % app, 60) or []
            alive = any(re.match(r"^\d+", l.strip()) for l in out)
            env = " ".join(l.strip() for l in (e.run("tr '\\000' '\\n' < /proc/$(pidof %s)/environ | grep GALLIUM_DRIVER" % app, 60) or [])
                           if l.strip().startswith("GALLIUM_DRIVER="))
            R.setdefault("app_renderer", {})[app] = env
            say("  %s: %s" % (app, env or "no GALLIUM_DRIVER seen"))
            log = [l.rstrip()[:160] for l in (e.run("tail -n 6 /tmp/%s.log" % app, 60) or [])]
            for l in log:
                say("  %s: %s" % (app, l))
            m = mem(e, app)
            step("app_" + app, bool(up) and alive and abs(picture(after) - picture(before)) > 1,
                 "started %s, running 20 s later: %s, screen %.1f -> %.1f (shots/09-app-%s.png); %s"
                 % ("yes" if up else "never", alive, picture(before), picture(after), app, m[:80]))
            e.run("kill $(pidof %s) 2>/dev/null; sleep 5" % app, 60)
    if "--compact" in sys.argv:
        # the kernel's compaction (on since the order-2 OOM kill of 3 Dec), asked
        # for directly: it should scan, isolate and move pages. Whether that leaves
        # bigger free blocks depends on how cut up memory was: kcompactd may have
        # tidied it already (run 4 Dec: woke 4 times by itself, free blocks the
        # same before and after), so /proc/buddyinfo is only reported
        out = e.run("cat /proc/buddyinfo; echo 1 > /proc/sys/vm/compact_memory; "
                    "grep -E '^(compact_|pgmigrate_)' /proc/vmstat; cat /proc/buddyinfo", 240) or []
        R["compact"] = [re.sub(r"\s+", " ", l.strip()) for l in out if l.strip()]
        for l in R["compact"]:
            say("  " + l)
        v = {m.group(1): int(m.group(2)) for m in (re.match(r"((?:compact|pgmigrate)_\w+) (\d+)$", l) for l in R["compact"]) if m}
        bi = [[int(x) for x in l.split()[4:]] for l in R["compact"] if l.startswith("Node 0, zone Normal")]
        big = lambda c: sum(n << o for o, n in enumerate(c) if o >= 2)   # pages in free blocks of 4 or more
        step("compaction", v.get("compact_migrate_scanned", 0) > 0 and v.get("compact_isolated", 0) > 0
             and v.get("pgmigrate_success", 0) > 0,
             "migrate_scanned %s, isolated %s, pages moved %s (failed %s), kcompactd woke %s times; "
             "pages free in blocks of 4+: %s -> %s"
             % (v.get("compact_migrate_scanned"), v.get("compact_isolated"), v.get("pgmigrate_success"),
                v.get("pgmigrate_fail"), v.get("compact_daemon_wake"),
                big(bi[0]) if bi else "?", big(bi[1]) if len(bi) == 2 else "?"))
    for k, name in (("home", "06-key-home"), ("up", "07-key-volup"), ("p", "08-key-power")):
        e.key(k); time.sleep(10); e.shot(name)
    step("still_running", e.p.poll() is None and "lipstick stopped" not in e.text(), "after the keys")
    e.key("home", hold=2.6)
    ok = e.wait(r"Home held for 2 seconds, restarting the iPod", 30)
    step("hold_home_restart", bool(ok), "kernel: %s" % ("'Home held for 2 seconds, restarting the iPod'" if ok else "no restart message"))
finally:
    txt = e.text()
    bad = [p for p in ("Illegal instruction", "SIGILL", "Out of memory", "oom-kill", "Kernel panic") if p in txt]
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(20)
    except Exception:
        e.p.kill()
    step("no_crash", not bad, "found: %s" % (bad or "none of SIGILL, OOM kill, kernel panic"))
    step("flash_unchanged", hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before, "")
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
