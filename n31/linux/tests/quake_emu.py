#!/usr/bin/env python3
"""NanoEmu test of Quake (quake/quake_nano7.c, quake_sound.c and the
quakegeneric engine) with LibreQuake's pak files on the emulated iPod's
storage (read through the read-only flash driver).

Usage: tests/quake_emu.py BUNDLE QEMU LIBREQUAKE_DIR WORKDIR [--speed]
Cases (QUAKE_CASES picks some):
  play:     Bluetooth off (the larger memory level): the Quake tile; the
            data check; the demo; Power opens the menu; FIRE and Play pick
            Single Player, New Game; the touch stick moves, a drag on the
            right looks around, FIRE, JUMP and WPN on the screen and Play,
            Vol+, Vol- and Home as buttons all act (frame sequence in
            WORKDIR/shots/frame-NN.png, and Quake's own count of what was
            used); game sound reaches the wired output while the volume
            stays at the -20 dB ceiling; quit from the menu (Vol+ is "y"),
            back to the home screen. Settings went to /tmp/quake (RAM),
            nothing else was written, the flash file is unchanged.
  bt:       Bluetooth on with headphones connected (the smaller memory
            level): Quake starts, plays the largest LibreQuake map and its
            sound reaches the headphones.
  lowest:   memory taken until just enough is left: every LibreQuake map
            loads and runs without an error.
  lowmem:   less than enough: the "Not enough memory" page, no game.
  missing:  no game data on the iPod: the "No Quake game data" page.
  damaged:  pak1.pak with 16 bytes changed: the "Quake data damaged" page.
  id:       both LibreQuake and a user pak at Apps/Data/Quake/id1/pak0.pak
            (a stand-in made here from LibreQuake's own files, not id's):
            the chooser page; a tap picks the id1 data and it plays.
With --speed it instead boots NanoEmu with -icount shift=0 (one guest
instruction per nanosecond of guest time) and runs "timedemo demo1": the
frames/s it prints give the instructions per frame, for the device estimate.
"""
import hashlib, json, os, shutil, socket, struct, subprocess, sys, time
import numpy as np

B, Q, LQ, W = (os.path.abspath(a) for a in sys.argv[1:5])
SPEED = "--speed" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
fails = []
CASES = os.environ.get("QUAKE_CASES", "play bt lowest lowmem missing damaged id").split()
PEER = "02:4E:50:48:53:01"          # NanoEmu's NanoPhones
NEED_MB = 22                        # 16 MB for the game + 6 MB (quake_nano7.c)
QDIR = "Apps/Data/Quake"


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


class Emu:
    def __init__(self, tag, d, bt=False, icount=False):
        self.tag, self.d, self.n = tag, d, 0
        self.inp, self.log = os.path.join(W, tag + ".in"), os.path.join(W, tag + ".log")
        self.qmp, self.cap = os.path.join(W, tag + ".qmp"), os.path.join(W, tag + ".wav")
        self.sbc = os.path.join(W, tag + ".sbc")
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp, NANO7_BT_A2DP_OUT=self.sbc)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s/store.bin,audio-out=%s" % (d, self.cap)
        if bt:
            m += ",bt-peer=headset"
        extra = ["-icount", "shift=0,sleep=off"] if icount else []
        # NanoEmu keeps its saved state in the current folder: run in W
        self.p = subprocess.Popen(
            [Q, "-M", m, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % B,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d] + extra +
            ["-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        if not self.wait("Run /init", 300 if icount else 90):
            raise SystemExit("%s: Linux did not start" % tag)
        time.sleep(4)
        for _ in range(50):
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

    def lines(self):
        return [l for l in open(self.log, errors="replace").read().splitlines()
                if not l.startswith("[nano7")]

    def has(self, pat):
        return any(pat in l and "echo" not in l for l in self.lines())

    def last(self, pat):
        m = [l.strip() for l in self.lines() if pat in l and "echo" not in l]
        return m[-1] if m else ""

    def wait(self, pat, t):
        end = time.time() + t
        while time.time() < end:
            if self.has(pat):
                return True
            time.sleep(0.5)
        return False

    def sh(self, line):
        with open(self.inp, "a") as f:
            f.write(line + "\n")

    # one shell command; its output lines
    def run(self, line, t=120):
        self.n += 1
        mark = "DONE_%d" % self.n
        start = len(self.lines())
        self.sh("%s; echo %s=$?" % (line, mark))
        if not self.wait(mark + "=", t):
            bad("%s: no end of: %s" % (self.tag, line))
            return []
        return [l for l in self.lines()[start:] if mark not in l]

    def val(self, line):
        out = [l.strip() for l in self.run(line) if l.strip() and not l.strip().startswith("~ #")
               and not l.lstrip().startswith("[")]
        return out[-1] if out else ""

    # buttons: p Power, spc Play/Pause, up/down Volume, h Home (NanoEmu keys)
    def button(self, k, hold=0.25):
        for down in (True, False):
            self.cmd("input-send-event", events=[
                {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}}])
            if down:
                time.sleep(hold)
        time.sleep(0.3)

    # touch at a point of the sideways view (432 x 240, Home on the right)
    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, x, y, hold=0.25):
        self.touch(x, y, True)
        time.sleep(hold)
        self.touch(x, y, False)
        time.sleep(0.4)

    def drag(self, x0, y0, x1, y1, hold, steps=4):
        self.touch(x0, y0, True)
        time.sleep(0.15)
        for i in range(1, steps + 1):
            self.touch(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps, None)
            time.sleep(0.05)
        time.sleep(hold)
        self.touch(x1, y1, False)
        time.sleep(0.3)

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, self.tag + ".ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).rotate(90, expand=True).save(path)
        os.unlink(ppm)
        return path

    def audio(self):
        """the wired capture so far (NanoEmu fills in the WAV header only at exit)"""
        data = open(self.cap, "rb").read()[44:] if os.path.exists(self.cap) else b""
        return np.frombuffer(data[:len(data) // 4 * 4], dtype="<i2").reshape(-1, 2).astype(np.float64)

    def headphones(self):
        """what the headphones received (SBC decoded)"""
        if not os.path.exists(self.sbc) or os.path.getsize(self.sbc) == 0:
            return np.zeros((0, 2))
        raw = self.sbc + ".raw"
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "sbc", "-i", self.sbc, "-f", "s16le",
                        "-ac", "2", "-ar", "44100", raw], check=True)
        return np.fromfile(raw, dtype="<i2").reshape(-1, 2).astype(np.float64)

    def stop(self):
        self.p.kill()
        self.p.wait()


def sound_secs(a, floor=300, rate=44100, n=4410):
    """seconds (in tenths) with sound in them (game sounds, not a tone)"""
    m = np.abs(a).max(axis=1) if len(a) else a
    return sum(1 for i in range(0, len(m) - n, n) if m[i:i + n].max() > floor) * n / rate


def pak_entries(path):
    d = open(path, "rb").read()
    off, ln = struct.unpack("<ii", d[4:12])
    out = []
    for i in range(off, off + ln, 64):
        name = d[i:i + 56].split(b"\0")[0]
        o, l = struct.unpack("<ii", d[i + 56:i + 64])
        out.append((name, d[o:o + l]))
    return out


def standin_id_pak(path):
    """one pak with LibreQuake's files (pak1 over pak0), laid out like a
    user's own id1/pak0.pak; it holds nothing of id Software's"""
    files = dict(pak_entries(os.path.join(LQ, "pak0.pak")))
    files.update(pak_entries(os.path.join(LQ, "pak1.pak")))
    with open(path, "wb") as f:
        f.write(b"PACK" + bytes(8))
        dirs = b""
        for name, data in files.items():
            dirs += name.ljust(56, b"\0") + struct.pack("<ii", f.tell(), len(data))
            f.write(data)
        off = f.tell()
        f.write(dirs)
        f.seek(4)
        f.write(struct.pack("<ii", off, len(dirs)))


def volume(name, files, mb=96):
    d = os.path.join(W, name)
    args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)]
    for src, dst in files:
        args += ["--add", src + "=" + dst]
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    shutil.rmtree(os.path.join(d, "src"), ignore_errors=True)
    os.unlink(os.path.join(d, "volume.img"))
    return d


def sha(d):
    return hashlib.sha256(open(os.path.join(d, "store.bin"), "rb").read()).hexdigest()


def img_diff(a, b):
    from PIL import Image, ImageChops
    return ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB")).getbbox() is not None


def mean_colour(path, box):
    from PIL import Image, ImageStat
    return ImageStat.Stat(Image.open(path).convert("RGB").crop(box)).mean


LQ_FILES = [(os.path.join(LQ, "pak0.pak"), QDIR + "/LibreQuake/pak0.pak"),
            (os.path.join(LQ, "pak1.pak"), QDIR + "/LibreQuake/pak1.pak")]
BALLAST = ("avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); "
           "dd if=/dev/zero of=/tmp/ballast bs=1M count=$((avail-%d)) 2>/dev/null; "
           "echo MEM_LEFT=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)")
MAPS = sorted(n.decode()[5:-4] for n, _ in pak_entries(os.path.join(LQ, "pak0.pak"))
              if n.startswith(b"maps/") and n.endswith(b".bsp") and b"/b_" not in n)
BIGGEST = max(((len(dt), n.decode()[5:-4]) for n, dt in pak_entries(os.path.join(LQ, "pak0.pak"))
               if n.startswith(b"maps/") and n.endswith(b".bsp")))[1]
store_lq = volume("lq", LQ_FILES)
sha_lq = sha(store_lq)


def mem_kb(e):
    v = e.val("awk '/MemAvailable/{print $2}' /proc/meminfo")
    return int(v) if v.isdigit() else 0


def written_check(e, tag):
    """nothing written outside /tmp/quake; the iPod still read-only"""
    ro = e.val("grep ' /mnt/ipod ' /proc/mounts | grep -c ' ro,'")
    refused = [l for l in e.lines() if "refused to write" in l]
    files = e.val("cd /tmp/quake && find . -type f | sort | tr '\\n' ' '; echo")
    if ro == "1" and not refused:
        say("%s: the iPod stayed read-only; Quake's files in RAM: %s" % (tag, files or "(none)"))
    else:
        bad("%s: read-only %r, refused writes %s" % (tag, ro, refused))


def case_play():
    e = Emu("play", store_lq)
    if not e.wait("launcher: ready", 60):
        bad("play: no home screen")
    time.sleep(1)
    kb = mem_kb(e)
    e.run("vol 0")                          # the highest the ceiling allows
    e.tap(75, 188)                           # the Quake tile
    if not e.wait("launcher: Quake", 10):
        bad("play: the Quake tile did not start Quake")
    time.sleep(0.6)
    e.shot("01-starting")
    if e.wait("data checked in", 60):
        say("play: " + e.last("data checked in") + "; " + e.last("memory available") +
            " (MemAvailable %d KB before, Bluetooth off)" % kb)
    else:
        bad("play: the data check did not finish")
    if not e.wait("Quake Initialized", 60):
        bad("play: Quake did not start")
    time.sleep(8)
    e.shot("02-demo")
    e.button("p")                            # Power: the menu
    time.sleep(1)
    e.shot("03-menu")
    e.tap(384, 184)                          # FIRE in a menu: Enter (Single Player)
    time.sleep(0.6)
    e.shot("04-single-player")
    e.button("spc")                          # Play: Enter (New Game)
    if not e.wait("maps/start.bsp", 30):
        bad("play: New Game did not load the start map")
    time.sleep(6)
    e.shot("05-game-start")
    lvl = e.val("cat /sys/bus/platform/devices/3ca00000.audio/codec_level")
    a0 = len(e.audio())
    frames = [e.shot("frame-00")]

    def step(name):
        time.sleep(0.4)
        frames.append(e.shot("frame-%02d" % len(frames)))

    # the stick: forward, then right
    e.touch(110, 170, True)
    time.sleep(0.15)
    e.touch(110, 130, None)
    for i in range(4):
        step("forward")
    e.touch(150, 170, None)
    for i in range(2):
        step("turn")
    e.touch(150, 170, False)
    time.sleep(0.3)
    e.drag(330, 120, 280, 100, 0.2)          # look: left and up
    step("look")
    e.tap(384, 184, 0.4)                     # FIRE
    step("fire")
    e.tap(392, 92, 0.3)                      # JUMP
    step("jump")
    e.tap(304, 210)                          # WPN
    step("weapon")
    e.button("spc", 0.4)                     # Play: fire
    step("play-fire")
    e.button("up")                           # Vol+: jump
    step("vol-jump")
    e.button("down")                         # Vol-: next weapon
    step("vol-weapon")
    e.button("h", 0.8)                       # Home (short): scores
    frames.append(e.shot("frame-%02d" % len(frames)))
    moved = sum(img_diff(a, b) for a, b in zip(frames, frames[1:]))
    if moved >= 0.6 * (len(frames) - 1):
        say("play: %d gameplay frames, %d of %d steps changed the picture"
            % (len(frames), moved, len(frames) - 1))
    else:
        bad("play: the picture did not change while playing (%d of %d)" % (moved, len(frames) - 1))
    time.sleep(1)
    snd = e.audio()[a0:]
    secs = sound_secs(snd)
    peak = float(np.abs(snd).max()) if len(snd) else 0.0
    if secs >= 1.0 and "left 0x6c right 0x6c" in lvl:
        say("sound: %.1f s of game sound on the wired output during play (peak %.0f of 32767); "
            "the volume stayed at the -20 dB ceiling (codec %s)" % (secs, peak, lvl.strip()))
    else:
        bad("sound: %.1f s of sound, codec %r" % (secs, lvl))
    if not e.has("quake: sound on (wired"):
        bad("sound: no 'sound on (wired' line")

    # quit: menu, down 4 (Single Player is first), Enter, Vol+ = "y"
    e.button("p")
    time.sleep(0.5)
    for i in range(4):
        e.drag(100, 120, 100, 160, 0.05, steps=2)
    time.sleep(0.3)
    e.shot("06-menu-quit")
    e.tap(384, 184)
    time.sleep(0.6)
    e.shot("07-quit-question")
    e.button("up")
    if e.wait("launcher: back from Quake", 30):
        say("play: quit from the menu; " + e.last("frames/s"))
        used = e.last("used in the game")
        say("play: " + used)
        try:
            nums = [int(x.split()[-1]) for x in used.split(":", 2)[2].replace(";", ",").split(",")]
        except (ValueError, IndexError):
            nums = []
        if len(nums) != 7 or min(nums) < 1:
            bad("play: not every control acted: %r" % used)
        if not e.has("quake: sound off"):
            bad("play: no 'sound off' line")
        else:
            say("play: " + e.last("quake: sound off"))
    else:
        bad("play: quitting from the menu did not end Quake")
    time.sleep(2)
    e.shot("08-back-home")
    written_check(e, "play")
    e.stop()
    if sha(store_lq) != sha_lq:
        bad("play: the flash file changed")
    else:
        say("play: flash file unchanged")


def case_bt():
    e = Emu("bt", store_lq, bt=True)
    if not e.wait("launcher: ready", 60):
        bad("bt: no home screen")
    kb0 = mem_kb(e)
    e.run("bt on", 120)
    e.run("bt scan 6", 60)
    e.run("bt pair " + PEER, 90)
    st = e.val("bt status")
    kb = mem_kb(e)
    say("bt: %s; MemAvailable %d KB with Bluetooth off, %d KB on (%d KB less)" % (st, kb0, kb, kb0 - kb))
    if st != "bt: on, playing to NanoPhones":
        bad("bt: headphones not connected: %r" % st)
    e.run("vol 0")                          # the highest the ceiling allows
    e.sh("quake +map %s &" % BIGGEST)
    if not e.wait("Quake Initialized", 90):
        bad("bt: Quake did not start")
    time.sleep(15)
    e.shot("09-bt-%s" % BIGGEST)
    e.touch(110, 170, True)                  # walk a little
    time.sleep(0.15)
    e.touch(110, 130, None)
    time.sleep(1.5)
    e.touch(110, 130, False)
    e.tap(384, 184, 0.4)                     # fire (a sound)
    time.sleep(4)
    e.shot("10-bt-playing")
    e.run("killall quake; sleep 3")
    hp = e.headphones()
    secs = sound_secs(hp, 30)
    peak = float(np.abs(hp).max()) if len(hp) else 0.0
    errs = [l for l in e.lines() if "Sys_Error" in l or "Not enough" in l]
    say("bt: " + e.last("memory available"))
    db = 20 * np.log10(max(peak, 1) / 32768)
    if e.has("quake: sound on (Bluetooth") and secs >= 1.0 and not errs and e.has("frames/s") \
            and db <= -19.5:
        say("bt: %s plays with Bluetooth on; %.1f s of game sound reached the headphones, peak "
            "%.1f dBFS (ceiling -20 dB); %s" % (BIGGEST, secs, db, e.last("frames/s")))
    else:
        bad("bt: sound-on line %s, %.1f s at the headphones, peak %.1f dBFS, errors %s"
            % (e.has("quake: sound on (Bluetooth"), secs, db, errs))
    written_check(e, "bt")
    e.run("bt off", 60)
    e.stop()


def case_lowest():
    e = Emu("lowest", store_lq)
    e.wait("launcher: ready", 60)
    e.sh(BALLAST % (NEED_MB + 1))
    e.wait("MEM_LEFT=", 30)
    say("lowest: memory left for Quake: %s MB (needs %d)" % (e.last("MEM_LEFT=")[9:], NEED_MB))
    for k, m in enumerate(MAPS):
        e.sh("quake +map %s & sleep 22; kill $!; sleep 3; echo MAP_DONE_%d" % (m, k))
        if m == BIGGEST:
            time.sleep(18)
            e.shot("11-lowest-memory-" + m)
        if not e.wait("MAP_DONE_%d" % k, 150):
            bad("lowest: %s did not finish" % m)
    time.sleep(1)
    loaded = sum(1 for m in MAPS if e.has("maps/%s.bsp" % m))
    errs = [l for l in e.lines() if "Sys_Error" in l or "Not enough" in l or "failed on allocation" in l]
    e.stop()
    if errs or loaded != len(MAPS):
        bad("lowest: loaded %d of %d; %s" % (loaded, len(MAPS), errs[-1] if errs else ""))
    else:
        say("lowest: all %d maps (%s) load and run with just enough memory" % (len(MAPS), ", ".join(MAPS)))


def screen_case(tag, d, pre, cmd, shot, expect, colour):
    e = Emu(tag, d)
    e.wait("launcher: ready", 60)
    for c in pre:
        e.sh(c)
    time.sleep(3)
    e.sh(cmd + "; echo QUAKE_EXIT=$?")
    ok = e.wait(expect, 120)
    time.sleep(1.5)
    p = e.shot(shot)
    c = mean_colour(p, (0, 0, 432, 6))       # the coloured bar at the top
    e.button("spc")
    done = e.wait("QUAKE_EXIT=1", 20)
    time.sleep(1)
    e.stop()
    shown = all(abs(a - b) < 40 for a, b in zip(c, colour))
    if ok and done and shown:
        say("%s: \"%s\" page, a button goes back" % (tag, expect))
    else:
        bad("%s: log %s, exit %s, page colour %s" % (tag, ok, done, [int(x) for x in c]))


def case_id():
    src = os.path.join(W, "standin-pak0.pak")
    standin_id_pak(src)
    d = volume("both", LQ_FILES + [(src, QDIR + "/id1/pak0.pak")], 128)
    os.unlink(src)
    e = Emu("id", d)
    e.wait("launcher: ready", 60)
    e.sh("quake &")
    time.sleep(4)
    e.shot("15-choose-data")
    e.tap(320, 120)                          # the id1 box
    ok = e.wait("id1 data checked in", 60) and e.has("starting (id1 data")
    e.wait("Quake Initialized", 60)
    time.sleep(10)
    e.shot("16-id1-standin")
    e.run("killall quake; sleep 3")
    e.stop()
    if ok and e.last("id1 data checked in").endswith("good") and not e.has("Sys_Error"):
        say("id: chooser page; a tap picked the id1 data (%s); it plays" % e.last("id1 data checked in"))
    else:
        bad("id: %r" % e.last("data checked in"))
    shutil.rmtree(d, ignore_errors=True)


def damaged_volume():
    p = os.path.join(W, "pak1-damaged.pak")
    b = bytearray(open(os.path.join(LQ, "pak1.pak"), "rb").read())
    b[len(b) // 2: len(b) // 2 + 16] = bytes(16)
    open(p, "wb").write(b)
    d = volume("damaged", [LQ_FILES[0], (p, QDIR + "/LibreQuake/pak1.pak")])
    os.unlink(p)
    return d


def speed():
    e = Emu("speed", store_lq, icount=True)
    e.wait("launcher: ready", 600)
    e.sh("quake +timedemo demo1 &")
    if not e.wait(" fps", 7200):
        bad("speed: timedemo did not finish")
    e.shot("speed-timedemo-end")
    e.run("killall quake; sleep 3", 600)
    e.stop()
    line = [l for l in e.lines() if " frames " in l and " fps" in l]
    if line:
        p = line[-1].split()
        fr, secs = int(p[0]), float(p[2])
        ipf = secs * 1e9 / fr
        say("speed: timedemo demo1: %s (guest time, one instruction per ns)" % line[-1].strip())
        say("speed: %.1f million instructions per frame" % (ipf / 1e6))
        for mhz in (342, 684):
            say("speed: estimate (not measured) at %d MHz: %.1f to %.1f frames/s (0.5 to 1 instructions"
                " per clock)" % (mhz, mhz * 1e6 * 0.5 / ipf, mhz * 1e6 / ipf))


if SPEED:
    speed()
else:
    for c in CASES:
        print("case " + c, flush=True)
        if c == "play":
            case_play()
        elif c == "bt":
            case_bt()
        elif c == "lowest":
            case_lowest()
        elif c == "lowmem":
            screen_case("lowmem", store_lq, [BALLAST % (NEED_MB - 6)], "quake", "12-low-memory",
                        "Not enough memory", (255, 176, 0))
        elif c == "missing":
            screen_case("missing", volume("missing", []), [], "quake", "13-no-data",
                        "No Quake game data", (255, 176, 0))
        elif c == "damaged":
            screen_case("damaged", damaged_volume(), [], "quake", "14-data-damaged",
                        "Quake data damaged", (255, 64, 64))
        elif c == "id":
            case_id()
for d in ("lq", "missing", "damaged", "both"):
    shutil.rmtree(os.path.join(W, d), ignore_errors=True)
print("quake NanoEmu test%s: %s" % (" (speed)" if SPEED else "", "FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
