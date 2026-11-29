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
TILE = (216, 150)                   # the ScummVM tile on the home screen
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

    def count(self, pat):
        return sum(1 for l in self.lines() if pat in l and "echo" not in l)

    def wait_count(self, pat, t, n=1):
        end = time.time() + t
        while time.time() < end:
            if self.count(pat) >= n:
                return True
            time.sleep(0.5)
        return False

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


# memory taken by a file in a tmpfs of its own (the root and /tmp file
# systems are capped at half the memory; /tmp also needs room for ScummVM)
BALLAST = ("mkdir -p /root/b; grep -q ' /root/b ' /proc/mounts || mount -t tmpfs -o size=64m ballast /root/b; "
           "avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); "
           "t=%d; dd if=/dev/zero of=/root/b/ballast bs=1M count=$((avail-t)) 2>/dev/null; i=0; "
           "while [ $(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo) -gt $t ] && [ $i -lt 40 ]; do "
           "head -c 1048576 /dev/zero >> /root/b/ballast; i=$((i+1)); done; "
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



# what the tile asks for: the unpacked program plus BASE_MB plus the game's
# own (scummvm/scummvm.mk SVM_MEM, scummvm_start.c BASE_MB)
def needs():
    root = os.path.dirname(T)
    mk = open(os.path.join(root, "scummvm", "scummvm.mk")).read()
    base = int(open(os.path.join(root, "scummvm", "scummvm_start.c")).read()
               .split("#define BASE_MB")[1].split()[0])
    prog = (os.path.getsize(os.path.join(os.path.dirname(B), "scummvm-bin")) + 1023) // 1024
    out = {}
    for g in ("sky", "queen", "lure", "drascula"):
        mb = int(mk.split("-D%s_MB=" % g.upper())[1].split()[0])
        out[g] = (prog + (base + mb) * 1024 + 1023) // 1024
    return out


NEED = needs()


def report_lines(e):
    return [e.last("pictures in"), e.last("peak memory"), e.last("used: taps")]


def brightness(path):
    from PIL import Image, ImageStat
    return sum(ImageStat.Stat(Image.open(path).convert("RGB")).mean) / 3


def gmm_quit(e):
    n = e.count("launcher: back from ScummVM")
    e.button("p")                            # Power: ScummVM's menu
    time.sleep(2)
    e.tap(215, 206)                          # Quit
    return e.wait_count("launcher: back from ScummVM", 30, n + 1)


def start_from_tile(e, g):
    n = e.count("launcher: ScummVM")
    e.tap(*TILE)
    ok = e.wait_count("launcher: ScummVM", 10, n + 1)
    time.sleep(2.5)
    e.tap(*PICK[g])
    return ok


def case_play():
    e = Emu("play", store_all)
    if not e.wait("launcher: ready", 60):
        bad("play: no home screen")
    time.sleep(1)
    kb = mem_kb(e)
    e.run("vol 0")                          # the highest the ceiling allows
    e.shot("01-home")
    if not start_from_tile(e, "sky"):
        bad("play: the ScummVM tile did not start scummvm")
    e.shot("02-chooser-later")
    if e.wait("files checked in", 60):
        say("play: " + e.last("files checked in") + "; " + e.last("memory available") +
            " (MemAvailable %d KB before, Bluetooth off)" % kb)
    else:
        bad("play: the file check did not finish")
    if not e.wait("Found BASS version", 60):
        bad("play: Beneath a Steel Sky did not start")
    a0 = len(e.audio())
    time.sleep(14)
    e.shot("03-sky-intro")
    lvl = e.val("cat /sys/bus/platform/devices/3ca00000.audio/codec_level")
    snd = e.audio()[a0:]
    secs = sound_secs(snd)
    peak = float(np.abs(snd).max()) if len(snd) else 0.0
    if secs >= 1.0 and "left 0x6c right 0x6c" in lvl and e.has("scummvm: sound on (wired"):
        say("sound: %.1f s of the intro music on the wired output (peak %.0f of 32767); the volume stayed "
            "at the -20 dB ceiling (codec %s)" % (secs, peak, lvl.strip()))
    else:
        bad("sound: %.1f s of sound, codec %r" % (secs, lvl))
    e.button("spc")                          # Play: Escape, skips the intro
    time.sleep(12)
    f = [e.shot("04-sky-game")]
    e.tap(110, 110)                          # tap: walk to the left
    time.sleep(4)
    f.append(e.shot("05-tap-walk"))
    e.tap(300, 60, 0.9)                      # long press: right click
    time.sleep(3)
    f.append(e.shot("06-long-press"))
    e.drag(200, 150, 260, 170, 0.2)          # slide: the pointer moves
    time.sleep(1)
    f.append(e.shot("07-slide"))
    e.button("up")                           # Volume +: skip a line
    time.sleep(1)
    e.button("down")                         # Volume -: the game's own panel
    time.sleep(3)
    f.append(e.shot("08-game-panel"))
    e.button("spc")                          # Play (Escape) closes it
    time.sleep(2)
    f.append(e.shot("09-panel-closed"))
    moved = sum(img_diff(a, b) for a, b in zip(f, f[1:]))
    if moved == len(f) - 1:
        say("play: tap, long press, slide, Volume - (panel) and Play each changed the picture")
    else:
        bad("play: only %d of %d steps changed the picture" % (moved, len(f) - 1))

    # save to RAM, walk away, load again
    e.button("p")
    time.sleep(2)
    e.shot("10-scummvm-menu")
    e.tap(215, 76)                           # Save
    time.sleep(3)
    e.tap(100, 59)                           # slot 1
    time.sleep(1.5)
    e.shot("11-save-slot")
    e.tap(379, 207)                          # Save
    time.sleep(4)
    saved = e.shot("12-saved")
    saves = e.val("ls /tmp/scummvm/saves | tr '\\n' ' '; echo")
    e.tap(330, 100)                          # walk to the right end of the walkway
    time.sleep(7)
    away = e.shot("13-walked-away")
    e.button("p")
    time.sleep(2)
    e.tap(215, 58)                           # Load
    time.sleep(3)
    e.tap(100, 42)                           # slot 1
    time.sleep(1.5)
    e.shot("14-load-slot")
    e.tap(379, 207)                          # Restore
    time.sleep(6)
    back = e.shot("15-loaded")
    d_saved, d_away = pixdiff(back, saved), pixdiff(back, away)   # % of pixels that differ
    if "SKY-VM.001" in saves and d_saved < d_away:
        say("play: saved to RAM (/tmp/scummvm/saves: %s) and loaded back (picture difference to the saved "
            "moment %.2f%%, to the moment before loading %.2f%%)" % (saves.strip(), d_saved, d_away))
    else:
        bad("play: save %r, load differences %.1f / %.1f" % (saves, d_saved, d_away))
    if gmm_quit(e):
        say("play: Quit in ScummVM's menu; back on the home screen")
        for l in report_lines(e):
            say("play: " + l)
        used = e.last("used: taps")
        try:
            nums = [int(x.split()[-1]) for x in used.split("used:")[1].split(",")]
        except (ValueError, IndexError):
            nums = []
        if len(nums) != 4 or min(nums) < 1:
            bad("play: not every control acted: %r" % used)
        if not e.has("scummvm: sound off"):
            bad("play: no 'sound off' line")
        else:
            say("play: " + e.last("scummvm: sound off"))
    else:
        bad("play: Quit did not end ScummVM")
    time.sleep(2)
    e.shot("16-back-home")
    files = written_check(e, "play")
    if "scummvm-bin" in files:
        bad("play: the unpacked program was left in RAM")
    e.stop()
    if sha(store_all) != sha_all:
        bad("play: the flash file changed")
    else:
        say("play: flash file unchanged")


def pixdiff(a, b):
    """the share of pixels (%) that clearly differ"""
    from PIL import Image
    x = np.asarray(Image.open(a).convert("L"), dtype=np.float64)
    y = np.asarray(Image.open(b).convert("L"), dtype=np.float64)
    return float((np.abs(x - y) > 40).mean() * 100)


def case_games():
    e = Emu("games", store_all)
    if not e.wait("launcher: ready", 60):
        bad("games: no home screen")
    e.run("vol 0")
    for i, (g, title, mark) in enumerate((("queen", "Flight of the Amazon Queen", "Running Flight"),
                                          ("lure", "Lure of the Temptress", "Running Lure"),
                                          ("drascula", "Drascula", "Running Drascula"))):
        n0 = e.count("launcher: back from ScummVM")
        if i == 0:
            e.tap(*TILE)
            time.sleep(2.5)
            e.shot("20-chooser")
            e.tap(*PICK[g])
        else:
            start_from_tile(e, g)
        if not e.wait(mark, 60):
            bad("games: %s did not start" % g)
            continue
        time.sleep(25)
        s1 = e.shot("2%d-%s-start" % (2 * i + 1, g))
        e.button("spc")                      # skip
        time.sleep(10)
        e.tap(216, 150)                      # tap
        time.sleep(3)
        e.tap(216, 100, 0.9)                 # long press
        time.sleep(4)
        s2 = e.shot("2%d-%s-later" % (2 * i + 2, g))
        if brightness(s2) <= 8:              # caught in a fade between rooms: once more
            say("games: %s: the picture was black (a fade between rooms?), again in 3 s" % g)
            time.sleep(3)
            s2 = e.shot("2%d-%s-later" % (2 * i + 2, g))
        quit_ok = gmm_quit(e) and e.count("launcher: back from ScummVM") == n0 + 1
        rep = report_lines(e)
        errs = [l for l in e.lines() if "ScummVM stopped" in l or "Not enough" in l]
        if quit_ok and brightness(s1) > 8 and brightness(s2) > 8 and img_diff(s1, s2) and not errs:
            say("games: %s: starts, shows the game, a tap and a long press act (%s), quit from the menu;"
                " %s; %s" % (title, rep[2].split("used: ")[-1], rep[0].split("scummvm: ")[-1],
                              rep[1].split("scummvm: ")[-1]))
        else:
            bad("games: %s: quit %s, brightness %.0f/%.0f, errors %s" % (g, quit_ok, brightness(s1),
                                                                        brightness(s2), errs))
        time.sleep(2)
    written_check(e, "games")
    e.stop()
    if sha(store_all) != sha_all:
        bad("games: the flash file changed")


def case_bt():
    e = Emu("bt", store_all, bt=True)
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
    e.run("vol 0")
    e.sh("scummvm sky &")
    if not e.wait("Found BASS version", 90):
        bad("bt: Beneath a Steel Sky did not start")
    time.sleep(20)
    e.shot("30-bt-sky-intro")
    e.button("spc")
    time.sleep(10)
    e.tap(110, 110)
    time.sleep(4)
    e.shot("31-bt-sky-game")
    e.run("killall scummvm-bin; sleep 4")
    hp = e.headphones()
    secs = sound_secs(hp, 30)
    peak = float(np.abs(hp).max()) if len(hp) else 0.0
    db = 20 * np.log10(max(peak, 1) / 32768)
    say("bt: " + e.last("memory available"))
    errs = [l for l in e.lines() if "ScummVM stopped" in l or "Not enough" in l]
    if e.has("scummvm: sound on (Bluetooth") and secs >= 1.0 and not errs and e.has("pictures in") \
            and db <= -19.5 and e.has("scummvm: finished"):
        say("bt: Beneath a Steel Sky plays with Bluetooth on; %.1f s of music reached the headphones, peak "
            "%.1f dBFS (ceiling -20 dB); stopped cleanly by SIGTERM; %s" % (secs, db,
                                                                           e.last("pictures in")))
    else:
        bad("bt: sound-on line %s, %.1f s at the headphones, peak %.1f dBFS, errors %s, finished %s"
            % (e.has("scummvm: sound on (Bluetooth"), secs, db, errs, e.has("scummvm: finished")))
    written_check(e, "bt")
    e.run("bt off", 60)
    e.stop()


def case_lowest():
    e = Emu("lowest", store_all)
    e.wait("launcher: ready", 60)
    marks = {"sky": "Found BASS version", "queen": "Running Flight", "lure": "Running Lure",
             "drascula": "Running Drascula"}
    for k, g in enumerate(("sky", "queen", "lure", "drascula")):
        e.sh(BALLAST % (NEED[g] + 1))
        e.wait_count("MEM_LEFT=", 30, k + 1)
        left = e.last("MEM_LEFT=")[9:]
        e.sh("scummvm %s & sleep 45; kill $!; sleep 4; rm -f /root/b/ballast; echo LOW_DONE_%d" % (g, k))
        time.sleep(35)
        p = e.shot("4%d-lowest-%s" % (k, g))
        if not e.wait("LOW_DONE_%d" % k, 120):
            bad("lowest: %s did not finish" % g)
        ok = e.has(marks[g]) and brightness(p) > 3
        say("lowest: %s: memory left %s MB (needs %d MB); %s" % (g, left, NEED[g],
                                                               "runs" if ok else "DID NOT RUN"))
        if not ok:
            bad("lowest: %s did not run with just enough memory" % g)
    errs = [l for l in e.lines() if "ScummVM stopped" in l or "Not enough" in l or "out of memory" in l.lower()]
    if errs:
        bad("lowest: %s" % errs[-1])
    e.stop()


def screen_case(tag, d, pre, cmd, shot, expect, colour):
    e = Emu(tag, d)
    e.wait("launcher: ready", 60)
    for c in pre:
        e.sh(c)
    time.sleep(3)
    e.sh(cmd + "; echo SVM_EXIT=$?")
    ok = e.wait(expect, 120)
    time.sleep(1.5)
    p = e.shot(shot)
    c = mean_colour(p, (0, 0, 432, 6))       # the coloured bar at the top
    e.button("spc")
    done = e.wait("SVM_EXIT=1", 20)
    time.sleep(1)
    left = e.val("ls /tmp/scummvm 2>/dev/null | tr '\\n' ' '; echo")
    e.stop()
    shown = all(abs(a - b) < 40 for a, b in zip(c, colour))
    if ok and done and shown and "scummvm-bin" not in left:
        say("%s: \"%s\" page, a button goes back" % (tag, expect))
    else:
        bad("%s: log %s, exit %s, page colour %s, left %r" % (tag, ok, done, [int(x) for x in c], left))


def damaged_volume():
    p = os.path.join(W, "sky-damaged.dsk")
    b = bytearray(open(os.path.join(G, "sky", "sky.dsk"), "rb").read())
    b[len(b) // 2: len(b) // 2 + 16] = bytes(16)
    open(p, "wb").write(b)
    files = game_files(["sky"], skip=[("sky", "sky.dsk")]) + [(p, SDIR + "/sky/sky.dsk")]
    d = volume("damaged", files)
    os.unlink(p)
    return d


def speed():
    e = Emu("speed", store_all, icount=True)
    e.wait("launcher: ready", 600)
    for k, (g, mark) in enumerate((("sky", "Found BASS version"), ("queen", "Running Flight"),
                                   ("lure", "Running Lure"), ("drascula", "Running Drascula"))):
        # the intro and the start of the game, 60 s of game time, then stop
        e.sh("scummvm %s & sleep 30; echo SKIP_%d" % (g, k))
        if not e.wait("SKIP_%d" % k, 3600):
            bad("speed: %s did not run" % g)
            continue
        e.button("spc")
        e.sh("sleep 30; killall scummvm-bin; sleep 5; echo SPEED_DONE_%d" % k)
        if not e.wait("SPEED_DONE_%d" % k, 3600):
            bad("speed: %s did not finish" % g)
            continue
        e.shot("speed-%s" % g)
        line = [l for l in e.lines() if "pictures in" in l][-1]
        # "N pictures in T s, processor time C s (P%)"
        p = line.split("scummvm: ")[-1].split()
        t, c = float(p[3]), float(p[7])
        ips = c / t * 1e9
        say("speed: %s: %s (guest time, one instruction per ns)" % (g, line.split("scummvm: ")[-1]))
        say("speed: %s: about %.0f million instructions per second of play" % (g, ips / 1e6))
        for mhz in (342, 684):
            say("speed: %s: estimate (not measured) at %d MHz: %.0f%% to %.0f%% of the processor (1 to 0.5 "
                "instructions per clock)" % (g, mhz, 100 * ips / (mhz * 1e6), 100 * ips / (mhz * 0.5e6)))
    e.stop()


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
if SPEED:
    speed()
else:
    for c in CASES:
        print("case " + c, flush=True)
        if c == "play":
            case_play()
        elif c == "games":
            case_games()
        elif c == "bt":
            case_bt()
        elif c == "lowest":
            case_lowest()
        elif c == "lowmem":
            screen_case("lowmem", store_all, [BALLAST % (NEED["sky"] - 4)], "scummvm sky", "50-low-memory",
                        "Not enough memory", (255, 176, 0))
        elif c == "missing":
            screen_case("missing", volume("missing", []), [], "scummvm", "51-no-games",
                        "No ScummVM games", (255, 176, 0))
        elif c == "damaged":
            screen_case("damaged", damaged_volume(), [], "scummvm sky", "52-file-damaged",
                        "Game file problem", (255, 64, 64))
for d in ("all", "missing", "damaged"):
    shutil.rmtree(os.path.join(W, d), ignore_errors=True)
print("scummvm NanoEmu test%s: %s" % (" (speed)" if SPEED else "", "FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
