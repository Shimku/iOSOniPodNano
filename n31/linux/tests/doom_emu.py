#!/usr/bin/env python3
"""NanoEmu test of doom (doom/doom_nano7.c) with the Freedoom WAD on the
emulated iPod's storage (read through the read-only flash driver).

Usage: tests/doom_emu.py BUNDLE QEMU FREEDOOM_DIR WORKDIR
Cases:
  play:     full memory: the WAD is checked, the demo runs, the menu, a new
            game, moving with the touch stick, firing, using, the map, a
            short frame sequence (WORKDIR/shots/frame-NN.png), quitting
            from the menu, back to the shell. The flash file is unchanged.
  lowest:   memory taken until just enough is left: Doom still starts and
            plays the largest maps of the WAD without an error.
  lowmem:   less than enough: "Not enough memory" screen, no game.
  missing:  no WAD on the iPod: "No Doom WAD" screen.
  crc, cut, dir: a damaged WAD (16 bytes changed in the middle; cut short;
            lump directory damaged): "WAD file damaged" screen.
Screenshots of every case go to WORKDIR/shots.
"""
import hashlib, json, os, shutil, socket, struct, subprocess, sys, time

B, Q, FD, W = (os.path.abspath(a) for a in sys.argv[1:5])
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
WAD = os.path.join(FD, "freedoom1.wad")
fails = []
CASES = os.environ.get("DOOM_CASES", "play lowest lowmem missing crc cut dir").split()


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


class Emu:
    def __init__(self, tag, d):
        self.tag, self.d = tag, d
        self.inp, self.log = os.path.join(W, tag + ".in"), os.path.join(W, tag + ".log")
        self.qmp = os.path.join(W, tag + ".qmp")
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        # NanoEmu keeps its saved state in the current folder: run in W
        self.p = subprocess.Popen(
            [Q, "-M", "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s/store.bin" % d,
             "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % B,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        if not self.wait("Run /init", 90):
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

    def out(self):
        return open(self.log, errors="replace").read()

    def lines(self):
        return [l for l in self.out().splitlines() if not l.startswith("[nano7")]

    def wait(self, pat, t):
        end = time.time() + t
        while time.time() < end:
            if any(pat in l and "echo" not in l for l in self.lines()):
                return True
            time.sleep(0.5)
        return False

    def sh(self, line):
        with open(self.inp, "a") as f:
            f.write(line + "\n")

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

    def swipe(self, x0, y0, x1, y1, hold):
        self.touch(x0, y0, True)
        time.sleep(0.35)
        self.touch(x1, y1, None)
        time.sleep(hold)
        self.touch(x1, y1, False)
        time.sleep(0.3)

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "shot.ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).rotate(90, expand=True).save(path)
        return path

    def stop(self):
        self.p.kill()
        self.p.wait()


def volume(name, wad_bytes=None, extra=()):
    d = os.path.join(W, name)
    args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "64"]
    if wad_bytes is not None:
        src = os.path.join(W, name + ".wad")
        open(src, "wb").write(wad_bytes)
        args += ["--add", src + "=Apps/Data/Doom/freedoom1.wad"]
    subprocess.run(args + list(extra), check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if wad_bytes is not None:
        os.unlink(src)
    shutil.rmtree(os.path.join(d, "src"), ignore_errors=True)
    os.unlink(os.path.join(d, "volume.img"))
    return d


def img_diff(a, b):
    from PIL import Image, ImageChops
    return ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB")).getbbox() is not None


def mean_colour(path, box):
    from PIL import Image, ImageStat
    return ImageStat.Stat(Image.open(path).convert("RGB").crop(box)).mean


wad = open(WAD, "rb").read()
store_ok = volume("ok", wad)
sha_before = hashlib.sha256(open(os.path.join(store_ok, "store.bin"), "rb").read()).hexdigest()


def case_play():
    e = Emu("play", store_ok)
    e.sh("doom; echo DOOM_EXIT=$?")
    time.sleep(1.5)
    e.shot("01-title")
    if e.wait("checked in", 120):
        say("play: " + [l for l in e.lines() if "checked in" in l][-1].strip())
    else:
        bad("play: WAD check did not finish")
    time.sleep(12)
    e.shot("02-demo")
    e.button("p")                       # Power: menu
    time.sleep(1)
    e.shot("03-menu")
    e.button("spc")                     # New Game
    e.button("spc")                     # episode 1
    e.button("spc")                     # skill (Hurt me plenty)
    time.sleep(4)
    e.shot("04-game-start")
    frames = []
    # frame sequence: forward with the touch stick, turn, fire, use
    e.touch(110, 160, True)
    time.sleep(0.35)
    e.touch(110, 100, None)             # pushed up far: run forward
    for i in range(6):
        time.sleep(0.35)
        frames.append(e.shot("frame-%02d" % len(frames)))
    e.touch(170, 160, None)             # pushed right: turn right
    for i in range(3):
        time.sleep(0.35)
        frames.append(e.shot("frame-%02d" % len(frames)))
    e.touch(170, 160, False)
    for i in range(3):
        e.button("spc", hold=0.3)       # Play: fire
        frames.append(e.shot("frame-%02d" % len(frames)))
    e.touch(380, 120, True)             # right third: fire
    time.sleep(0.4)
    frames.append(e.shot("frame-%02d" % len(frames)))
    e.touch(380, 120, False)
    e.button("up")                      # Volume +: use
    frames.append(e.shot("frame-%02d" % len(frames)))
    moved = sum(img_diff(a, b) for a, b in zip(frames, frames[1:]))
    if moved >= len(frames) - 3:
        say("play: %d gameplay frames, %d of %d steps changed the picture"
            % (len(frames), moved, len(frames) - 1))
    else:
        bad("play: the picture did not change while playing (%d of %d)" % (moved, len(frames) - 1))
    e.button("h")                       # Home (short): map
    time.sleep(0.8)
    e.shot("05-map")
    e.button("h")
    time.sleep(0.5)
    # quit: menu, down to "Quit Game" (6th; the menu starts on New Game),
    # select, yes
    e.button("p")
    for i in range(5):
        e.swipe(100, 120, 100, 160, 0.3)
    e.shot("06-menu-quit")
    e.button("spc")
    time.sleep(0.5)
    e.shot("07-quit-question")
    e.button("up")                      # Volume +: "y"
    if e.wait("DOOM_EXIT=", 30):
        rc = [l for l in e.lines() if "DOOM_EXIT=" in l][-1].strip()
        fps = [l for l in e.lines() if "frames/s" in l]
        say("play: quit from the menu (%s); %s" % (rc, fps[-1].strip() if fps else "no frame count"))
        if rc != "DOOM_EXIT=0":
            bad("play: doom ended with " + rc)
    else:
        bad("play: quitting from the menu did not end doom")
    time.sleep(2)
    e.shot("08-back-to-shell")
    e.stop()
    if hashlib.sha256(open(os.path.join(store_ok, "store.bin"), "rb").read()).hexdigest() != sha_before:
        bad("play: the flash file changed")
    else:
        say("play: flash file unchanged")


def screen_case(tag, d, pre, cmd, title_shot, expect_log, colour):
    e = Emu(tag, d)
    for c in pre:
        e.sh(c)
    time.sleep(3)
    e.sh(cmd + "; echo DOOM_EXIT=$?")
    ok = e.wait(expect_log, 120)
    time.sleep(1.5)
    p = e.shot(title_shot)
    c = mean_colour(p, (0, 0, 432, 6))      # the coloured bar at the top
    e.button("spc")
    done = e.wait("DOOM_EXIT=1", 20)
    time.sleep(1)
    e.stop()
    shown = all(abs(a - b) < 40 for a, b in zip(c, colour))
    if ok and done and shown:
        say("%s: \"%s\" screen, a button goes back to the shell" % (tag, expect_log))
    else:
        bad("%s: log %s, exit %s, screen colour %s" % (tag, ok, done, [int(x) for x in c]))


NEED_MB = 22
BALLAST = ("avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); "
           "dd if=/dev/zero of=/tmp/ballast bs=1M count=$((avail-%d)) 2>/dev/null; "
           "echo MEM_LEFT=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)")


def case_lowest():
    # the largest maps of the WAD (by the size of their lumps)
    n, off = struct.unpack("<II", wad[4:12])
    dirs = [struct.unpack("<II8s", wad[off + 16 * i: off + 16 * i + 16]) for i in range(n)]
    maps = []
    for i, (o, l, nm) in enumerate(dirs):
        nm = nm.rstrip(b"\0").decode()
        if len(nm) == 4 and nm[0] == "E" and nm[2] == "M":
            maps.append((sum(dirs[j][1] for j in range(i + 1, min(i + 11, n))), nm))
    big = [m for _, m in sorted(maps, reverse=True)[:3]]
    e = Emu("lowest", store_ok)
    e.sh(BALLAST % (NEED_MB + 1))
    time.sleep(5)
    left = [l for l in e.lines() if l.startswith("MEM_LEFT=")]
    say("lowest: memory left for doom: %s MB (needs %d)" % (left[-1][9:] if left else "?", NEED_MB))
    for k, m in enumerate(big):
        e.sh("doom -warp %s %s -skill 3 & sleep 25; kill $!; sleep 2; echo MAP_DONE_%d" % (m[1], m[3], k))
        if k == 0:
            time.sleep(20)
            e.shot("14-lowest-memory-" + m)
        if not e.wait("MAP_DONE_%d" % k, 120):
            bad("lowest: %s did not finish" % m)
    time.sleep(1)
    e.shot("15-lowest-memory-back-to-shell")
    e.sh("cat /tmp/doom/error.txt; echo ERR_DONE")
    e.wait("ERR_DONE", 20)
    started = sum(1 for l in e.lines() if "checked in" in l and l.strip().endswith("good"))
    errs = [l for l in e.lines() if "Error" in l or "failed on allocation" in l or "Not enough" in l]
    e.stop()
    if errs or started != len(big):
        bad("lowest: started %d of %d; %s" % (started, len(big), errs[-1] if errs else ""))
    else:
        say("lowest: the 3 largest maps (%s) load and run with just enough memory" % ", ".join(big))


def damaged(kind):
    w = bytearray(wad)
    if kind == "crc":
        w[len(w) // 2: len(w) // 2 + 16] = bytes(16)
    elif kind == "cut":
        w = w[:20 << 20]
    else:
        w[8:12] = struct.pack("<I", len(w) + 4096)
    return bytes(w)


for c in CASES:
    if c == "play":
        case_play()
    elif c == "lowest":
        case_lowest()
    elif c == "lowmem":
        screen_case("lowmem", store_ok, [BALLAST % (NEED_MB - 6)], "doom", "09-low-memory",
                    "Not enough memory", (255, 176, 0))
    elif c == "missing":
        screen_case("missing", volume("missing"), [], "doom", "10-no-wad", "No Doom WAD", (255, 176, 0))
    else:
        shot = {"crc": "11-wad-damaged-crc", "cut": "12-wad-cut", "dir": "13-wad-directory"}[c]
        screen_case(c, volume(c, damaged(c)), [], "doom", shot, "WAD file damaged", (255, 64, 64))

for d in ("ok", "missing", "crc", "cut", "dir"):
    shutil.rmtree(os.path.join(W, d), ignore_errors=True)
print("doom NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
