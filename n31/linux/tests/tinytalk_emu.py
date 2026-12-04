#!/usr/bin/env python3
"""TinyTalk 2 in NanoEmu, in the lean linux.bin (make os-tiles), the model on
a test flash volume at Apps/Data/TinyTalk/TINYTALK2.BIN, the way it goes
on the iPod. The boot slot is left empty, so PID 1 ends on os/no-home with
a serial shell, and Chat's llm is run from it:
  list:     llm -l lists TinyTalk 2 as fitting
  greedy:   llm -T talk -c 0 -p "what sound does a dog make?" gives the
            host's greedy reply ("A dog says woof!", tests/tinytalk_test.py)
  speed:    letters and seconds of that reply (with --speed the emulator
            runs one instruction per nanosecond, so the seconds are guest
            instructions: an estimate for the iPod, not a measurement)
  kernel:   the soft-lockup restart is armed (softlockup_panic 1, 10 s
            threshold), hung-task reports at 120 s, and reading the 20 MB
            model from flash timed out nowhere (no "nanda: FMC" lines)
  corrupt:  --corrupt: a damaged file on the volume is refused (CRC) and
            llm still answers with Tiny 2.1, no crash
  flash:    the flash file is unchanged afterwards

  tests/tinytalk_emu.py BUNDLE QEMU WORKDIR MODEL [--level off|bt] [--corrupt] [--speed]
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BUNDLE, Q, W, MODEL = (os.path.abspath(a) for a in sys.argv[1:5])
LV = sys.argv[sys.argv.index("--level") + 1] if "--level" in sys.argv else "off"
CORRUPT = "--corrupt" in sys.argv
SPEED = "--speed" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
CPU = "cortex-a7,neon=off,vfp-d32=off"
os.makedirs(W, exist_ok=True)
R = {"bundle": BUNDLE, "level": LV, "corrupt": CORRUPT, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


src = MODEL
if CORRUPT:
    b = bytearray(open(MODEL, "rb").read())
    b[len(b) // 2] ^= 0xFF
    src = os.path.join(W, "TINYTALK2-damaged.BIN")
    open(src, "wb").write(b)
d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)
mb = int(os.path.getsize(src) / 1e6) + 48
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb),
                "--add", src + "=Apps/Data/TinyTalk/TINYTALK2.BIN"], check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()


class Emu:
    def __init__(self):
        self.n = 0
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
        extra = ["-icount", "shift=0"] if SPEED else []
        self.t0 = time.time()
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % BUNDLE,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp] + extra,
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
        self.f.write(json.dumps({"execute": "qmp_capabilities"}) + "\n")
        self.f.flush()
        self.f.readline()

    def text(self):
        # Defender holds a fresh file for a moment (EPERM, 4 Dec): try again
        for k in range(20):
            try:
                return open(self.log, errors="replace").read()
            except PermissionError:
                time.sleep(0.5)
        return open(self.log, errors="replace").read()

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
            f.write("%s; echo %s\n" % (line, mark.replace("Q", "\"\"Q")))
        end = time.time() + t
        while time.time() < end:
            out = self.text()[start:]
            if re.search(r"^%s" % mark, out, re.M):
                return [l for l in out.splitlines() if mark not in l and "ZZ%d" % self.n not in l]
            time.sleep(0.5)
        return None


e = Emu()
try:
    step("no_home_shell", e.wait(r"no-home: nothing to start", 120), "serial shell up")
    e.run("mount -t vfat -o ro,iocharset=utf8 /dev/nanda /mnt/ipod", 30)
    out = e.run("llm -l", 240) or []
    listed = [l for l in out if "TinyTalk 2" in l]
    say("llm -l: " + (listed[0].strip() if listed else "no TinyTalk line"))
    if CORRUPT:
        step("corrupt_refused", any("damaged" in l or "not used" in l or "not loaded" in l for l in out + [e.text()]),
             "TinyTalk 2 refused the damaged file")
        out = e.run("llm -T talk -c 0 -p 'what is the capital of france'", 600) or []
        # the answer lines: not llm's own messages, the echoed prompt or the timing line
        said = [l.strip() for l in out if l.strip() and not l.startswith(("llm:", "[", "~ #"))
                and l.strip() != "what is the capital of france"]
        step("still_answers", bool(said) and "Kernel panic" not in e.text(),
             "Tiny 2.1 answered: %r" % " ".join(said)[:80])
    else:
        step("listed_fits", bool(listed) and "fits" in listed[0], listed[0].strip()[:100] if listed else "")
        out = e.run("llm -T talk -c 0 -p 'what sound does a dog make?'", 1200) or []
        txt = "\n".join(out)
        m = re.search(r"\[(\d+) letters in ([0-9.]+) s; first after ([0-9.]+) s", txt)
        k = e.run("cat /proc/sys/kernel/softlockup_panic /proc/sys/kernel/watchdog_thresh "
                  "/proc/sys/kernel/hung_task_timeout_secs; dmesg | grep -c 'nanda: FMC'", 60) or []
        k = [l.strip() for l in k if l.strip() and not l.startswith("~")][-4:]
        step("kernel", k == ["1", "10", "120", "0"], "softlockup_panic, threshold, hung task s, flash timeouts: %s" % k)
        step("greedy_reply", "A dog says woof!" in txt, "reply: %r" % " ".join(l.strip() for l in out if "woof" in l or "dog" in l)[:80])
        # Chat's selftest (4 Dec): the model in RAM against its CRCs, one pass three
        # times, the greedy reply; the sum printed here is the one the iPod must match
        st = e.run("llm -T talk -p selftest", 1200) or []
        for l in st:
            if l.strip() and not l.startswith("~"):
                say("  selftest: " + l.strip()[:120])
        sm = re.search(r"same sum 3 times: identical \(([0-9a-f]{8})\)", "\n".join(st))
        R["selftest_sum"] = sm.group(1) if sm else None
        step("selftest", any("SELFTEST OK" in l for l in st), "sum %s" % (sm.group(1) if sm else "none"))
        # the same with the float maths (Chat's "float maths"; as before 4 Dec)
        st = e.run("TINYTALK_FLOAT=1 llm -T talk -p selftest", 1200) or []
        for l in st:
            if l.strip() and not l.startswith("~"):
                say("  selftest float: " + l.strip()[:120])
        sm = re.search(r"same sum 3 times: identical \(([0-9a-f]{8})\)", "\n".join(st))
        R["selftest_sum_float"] = sm.group(1) if sm else None
        step("selftest_float", any("SELFTEST OK" in l for l in st), "sum %s" % (sm.group(1) if sm else "none"))
        if m:
            n, secs, first = int(m.group(1)), float(m.group(2)), float(m.group(3))
            R["letters"], R["secs"], R["first"] = n, secs, first
            note = "%d letters in %.1f s, first after %.1f s" % (n, secs, first)
            if SPEED:
                note += " (guest instructions: %.0f M in total; at 342 MHz and 1 instruction a cycle, about %.1f s)" % (
                    secs * 1e3, secs * 1e9 / 342e6)
            step("speed", True, note)
        else:
            step("speed", False, "no timing line")
    step("no_panic", "Kernel panic" not in e.text(), "")
finally:
    e.p.terminate()
    try:
        e.p.wait(timeout=8)
    except subprocess.TimeoutExpired:
        e.p.kill()

sha_after = hashlib.sha256(open(store, "rb").read()).hexdigest()
step("flash_unchanged", sha_before == sha_after, "")
open(os.path.join(W, "result.json"), "w").write(json.dumps(R, indent=2) + "\n")
print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
