#!/usr/bin/env python3
"""The Chat Home tile in NanoEmu, used the way a person uses it: "chat" in
the bundle's boot slot (tests/n7slot.py), the os-tiles linux.bin, TinyTalk
2's file on the test flash volume at Apps/Data/TinyTalk/TINYTALK2.BIN.

  tests/chat_tile_emu.py LINUX_BIN QEMU WORKDIR MODEL [--level off|bt] [--no-model] [--story FILE]... [--leave back] [--diag]

--no-model: no file on the volume; Chat must use Tiny 2.1 (built in) instead
and the memory step is skipped (Tiny 2.1 answers one question at a time).
--story FILE: also a Tiny LLM story model at Apps/Data/TinyLLM/ (an iPod
that had the Linux kit has tllm42M-4bit.bin there, 2 Dec); adds the
"story" step.
--leave back: leave with Chat's red back key instead of holding Home.
--diag: also the iPod diagnostics: "kernel" prints the kernel's last lines,
"screen test" draws nine coloured stripes and sets five status lines
(checked in a screenshot: stripe colours, the yellow first status line).

  start:    PID 1 starts Chat alone (no Linux home)
  ready:    llm says "TinyTalk 2 ready" (it found and loaded the file)
  ask:      a question typed on term's on-screen keyboard, then enter: a
            reply and its timing line
  memory:   a second question: the chat's token count grows (it keeps the
            first turn)
  story:    with --story: "story model" loads a story model then (not at the
            start) and it writes on from a beginning
  back:     hold Home 2.5 s: back to the iPod (Chat ends on the press and
            the iPod restarts, or the kernel's 2 s check does; --leave back:
            the red back key: Chat ends and the iPod restarts)
  always:   no panic, nothing killed for memory, flash file unchanged
Screenshots in WORKDIR/shots. Replies are sampled (temperature 0.8, as
on the iPod), so their words are not checked, only that they come.
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BIN, Q, W, MODEL = (os.path.abspath(a) for a in sys.argv[1:5])
LV = sys.argv[sys.argv.index("--level") + 1] if "--level" in sys.argv else "off"
NOMODEL = "--no-model" in sys.argv
LEAVE = sys.argv[sys.argv.index("--leave") + 1] if "--leave" in sys.argv else "home"
DIAG = "--diag" in sys.argv
STORIES = [os.path.abspath(sys.argv[i + 1]) for i, a in enumerate(sys.argv) if a == "--story"]
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
import n7slot  # noqa: E402
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"bin": BIN, "level": LV, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


d = os.path.join(W, "vol")
mb = int((os.path.getsize(MODEL) + sum(os.path.getsize(f) for f in STORIES)) / 1e6) + 48
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)]
               + ([] if NOMODEL else ["--add", MODEL + "=Apps/Data/TinyTalk/TINYTALK2.BIN"])
               + sum((["--add", f + "=Apps/Data/TinyLLM/" + os.path.basename(f)] for f in STORIES), []),
               check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "chat"))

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


def ask(e, q, tag):
    start = len(e.text())
    e.type(q)
    e.tap(*KEYS["enter"])
    if NOMODEL:
        m = e.wait(r"\[(\d+) letters, ([0-9.]+) letters/s; first letter after ([0-9.]+) s\]", 900, start)
    else:
        m = e.wait(r"\[(\d+) letters in ([0-9.]+) s; first after ([0-9.]+) s; [0-9.]+ tokens/s; chat (\d+) of (\d+) tokens\]", 900, start)
    e.shot(tag)
    return m


e = Emu()
try:
    ok = e.wait(r"nano7-boot: chat: starting, no Linux home", 60)
    step("start", ok and "launcher: ready" not in e.text(), "PID 1 started Chat alone")
    m = e.wait(r"llm: (?:Tiny 2\.1|TinyTalk 2) ready \(([^)]*)\)", 240)
    if m and ("Tiny 2.1" in m.group(0)) != NOMODEL:
        m = None
    e.wait(r"llm: ready", 30)
    time.sleep(2)
    e.shot("01-ready")
    step("ready", bool(m), "%s (%s)" % ("Tiny 2.1" if NOMODEL else "TinyTalk 2", m.group(1) if m else "never; " + " | ".join(
        l for l in e.text().splitlines() if "llm:" in l)[-300:]))
    at = len(e.text())
    m1 = ask(e, "what sound does a dog make", "02-answer")
    step("ask", bool(m1), "reply line: %s" % (m1.group(0) if m1 else "none"))
    if not NOMODEL:
        # what it said, not only that it said something (4 Dec: on the iPod the
        # replies were muddled while this test passed); TinyTalk 2 says woof here
        # the reply: between the question (as Chat logs it) and its timing line
        m2 = re.search(r"what sound does a dog make\s*\n(.*?)\n\[\d+ letters", e.text()[at:], re.S)
        said = m2.group(1) if m2 else ""
        step("answer_makes_sense", "woof" in said.lower(), "reply: %r" % " ".join(said.split())[-90:])
        R["first_reply"] = said.strip()
    if not NOMODEL:
        m2 = ask(e, "and a cat", "03-second")
        step("memory", bool(m1 and m2) and int(m2.group(4)) > int(m1.group(4)),
             "tokens %s then %s" % (m1.group(4) if m1 else "?", m2.group(4) if m2 else "?"))
    if DIAG:
        start = len(e.text())
        e.type("kernel")
        e.tap(*KEYS["enter"])
        mk = e.wait(r"llm: kernel: (\d+) lines shown", 30, start)
        e.shot("04-kernel")
        step("diag_kernel", bool(mk) and int(mk.group(1)) >= 5, "%s lines on the screen (shots/04-kernel.png)" % (mk.group(1) if mk else "no"))
        start = len(e.text())
        e.type("screen test")
        e.tap(*KEYS["enter"])
        on = e.wait(r"llm: screen test on", 30, start)
        time.sleep(2)
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        e.cmd("screendump", filename=ppm)
        im = Image.open(ppm).convert("RGB")
        im.save(os.path.join(SHOTS, "05-screen-test.png"))
        os.unlink(ppm)
        w, h = im.size
        # the screendump is the panel (240 x 432) or the panel turned (432 x 240)
        at = (lambda row: im.getpixel((120, row))) if h > w else (lambda row: im.getpixel((row, 120)))
        red, blue = at(24), at(264)
        band = [at(r) for r in range(372, 384)] if h > w else []
        yel = 0
        for r in range(372, 384):
            for c in range(0, 240, 2):
                px = im.getpixel((c, r)) if h > w else im.getpixel((r, c))
                if px[0] > 200 and 150 < px[1] < 240 and px[2] < 120:
                    yel += 1
        step("diag_screen", bool(on) and red[0] > 180 and red[2] < 100 and blue[2] > 180 and blue[0] < 100 and yel > 20,
             "row 24 %s, row 264 %s, yellow status pixels %d" % (red, blue, yel))
        e.key("spc")                              # Play ends the screen test
        e.wait(r"screen test done", 20, start)
    if STORIES:
        start = len(e.text())
        e.type("story model")
        e.tap(*KEYS["enter"])
        ms = e.wait(r"llm: Tiny LLM (\S+)[^\n]*\n", 300, start)
        e.shot("04-story-model")
        start2 = len(e.text())
        if ms:
            e.type("the dog")
            e.tap(*KEYS["enter"])
        ma = ms and e.wait(r"\[(\d+) (?:words|tokens|letters)[^\]]*\]", 900, start2)
        e.shot("05-story")
        step("story", bool(ms and ma), "%s; %s" % (ms.group(0).strip() if ms else "no story model loaded",
                                                   ma.group(0) if ma else "no answer line"))
    if LEAVE == "back":
        e.tap(*KEYS["back"])
        ok = e.wait(r"nano7-boot: chat ended, restarting the iPod", 20) and e.wait(r"reboot: Restarting system", 20)
        step("back_key_restart", bool(ok), "")
    else:
        # Chat leaves on Home at once now (term's TERM_HOME_EXITS): the iPod
        # restarts on the press, or after 2 s from the kernel's own check
        e.key("home", hold=2.6)
        ok = e.wait(r"(?s)Home held for 2 seconds, restarting the iPod|chat ended, restarting the iPod.*?reboot: Restarting system", 20)
        step("hold_home_restart", bool(ok), ok.group(0).splitlines()[0] if ok else "")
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
