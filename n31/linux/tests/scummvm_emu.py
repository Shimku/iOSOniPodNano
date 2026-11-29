#!/usr/bin/env python3
"""NanoEmu test of ScummVM (scummvm/: the tile scummvm_start.c, our backend
nano7_backend.cpp in ScummVM 2026.4.0 with four engines) with the four
freeware games from scummvm.org on the emulated iPod's storage (read through
the read-only flash driver).

Usage: tests/scummvm_emu.py BUNDLE QEMU GAMES_DIR WORKDIR [--speed]
GAMES_DIR is $(OUT)/scummvm-games (sky/ queen/ lure/ drascula/ engine-data/).
Cases (SCUMMVM_CASES picks some):
  play:     Bluetooth off (the larger memory level): the ScummVM tile; the
            chooser page; Beneath a Steel Sky: file check, memory check, the
            intro with music (wired, volume at the -20 dB ceiling), Play skips
            it; in the game a tap walks, a long press is the right click
            (use), a slide moves the pointer, Volume + skips a line, Volume -
            opens the game's own panel; Power opens ScummVM's menu, the game
            is saved (to RAM) and loaded again; Quit from the menu goes back
            to the home screen. Saves in /tmp/scummvm/saves, nothing else
            written, the flash file is unchanged.
  games:    Flight of the Amazon Queen, Lure of the Temptress and Drascula
            each start from the chooser and show their game (a tap and a
            long press act); ScummVM's peak memory for each.
  bt:       Bluetooth on with headphones connected (the smaller memory
            level): a game plays and its sound reaches the headphones at or
            under the ceiling.
  lowest:   memory taken until just enough is left (Bluetooth off level):
            each game still starts and runs.
  lowmem:   less than enough: the "Not enough memory" page, no game.
  missing:  no games on the iPod: the "No ScummVM games" page.
  damaged:  sky.dsk with 16 bytes changed: the "Game file problem" page.
With --speed it boots NanoEmu with -icount shift=0 (one guest instruction
per nanosecond of guest time) and runs each game for a while: ScummVM's
processor time against game time gives the share of a 1-GIPS processor it
needs, for the device estimate.
"""
import hashlib, json, os, shutil, socket, struct, subprocess, sys, time
import numpy as np

B, Q, G, W = (os.path.abspath(a) for a in sys.argv[1:5])
SPEED = "--speed" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
fails = []
CASES = os.environ.get("SCUMMVM_CASES", "play games bt lowest lowmem missing damaged").split()
PEER = "02:4E:50:48:53:01"          # NanoEmu's NanoPhones
SDIR = "Apps/Data/ScummVM"
TILE = (216, 188)                   # the ScummVM tile on the home screen
# the chooser's tiles (scummvm_start.c tile_box): sky, queen / lure, drascula
PICK = {"sky": (112, 108), "queen": (320, 108), "lure": (112, 184), "drascula": (320, 184)}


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
    """seconds (in tenths) with sound in them"""
    m = np.abs(a).max(axis=1) if len(a) else a
    return sum(1 for i in range(0, len(m) - n, n) if m[i:i + n].max() > floor) * n / rate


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


def game_files(only=None, skip=()):
    out = []
    for gdir in ("sky", "queen", "lure", "drascula", "engine-data"):
        if only and gdir not in only and gdir != "engine-data":
            continue
        for f in sorted(os.listdir(os.path.join(G, gdir))):
            if (gdir, f) not in skip:
                out.append((os.path.join(G, gdir, f), "%s/%s/%s" % (SDIR, gdir, f)))
    return out


BALLAST = ("avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); "
           "dd if=/dev/zero of=/tmp/ballast bs=1M count=$((avail-%d)) 2>/dev/null; "
           "echo MEM_LEFT=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)")
store_all = volume("all", game_files(), 128)
sha_all = sha(store_all)


def mem_kb(e):
    v = e.val("awk '/MemAvailable/{print $2}' /proc/meminfo")
    return int(v) if v.isdigit() else 0


def written_check(e, tag):
    """nothing written outside /tmp; the iPod still read-only"""
    ro = e.val("grep ' /mnt/ipod ' /proc/mounts | grep -c ' ro,'")
    files = e.val("cd /tmp/scummvm && find . -type f | sort | tr '\\n' ' '; echo")
    if ro == "1":
        say("%s: the iPod stayed read-only; ScummVM's files in RAM: %s" % (tag, files or "(none)"))
    else:
        bad("%s: read-only %r" % (tag, ro))
    return files


def need_mb(e):
    """what the tile asked for (from its 'needs N KB' line)"""
    l = e.last("needs ")
    try:
        return int(l.split("needs ")[1].split()[0]) // 1024 + 1
    except (IndexError, ValueError):
        return 0


def explore():
    """development aid: drives the emulator from commands in W/explore.cmd"""
    e = Emu("explore", store_all)
    e.wait("launcher: ready", 60)
    say("explore: ready")
    cmdf = os.path.join(W, "explore.cmd")
    open(cmdf, "w").close()
    done = 0
    while True:
        lines = open(cmdf).read().splitlines()
        for l in lines[done:]:
            say("explore: " + l)
            if l == "quit":
                e.stop()
                return
            try:
                exec(l, {"e": e, "time": time, "say": say})
            except Exception as x:
                say("explore error: %r" % x)
        done = len(lines)
        time.sleep(0.3)


if "explore" in CASES:
    explore()
    sys.exit(0)
