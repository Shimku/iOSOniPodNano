#!/usr/bin/env python3
"""NanoEmu test of the GBA tile (gba/: gpSP with its ARM recompiler and
open-source BIOS, our front end gba_nano7.c) with the two freely licensed
games of the kit on the emulated iPod's storage (read through the read-only
flash driver): our own check program (gba/check: a picture that shows the
buttons, the frame count, the starts kept in its battery save and a tone)
and CASCADE7 (MIT).

Usage: tests/gba_emu.py BUNDLE QEMU GAMES_DIR WORKDIR [--speed]
GAMES_DIR is $(OUT)/gba-games. Cases (GBA_CASES picks some):
  play:     Bluetooth off (the larger memory level): the GBA tile; the
            chooser; the check program: file and memory checks, the
            recompiler on, the picture (colour bars, moving square, frame
            count rising at about 60 a second), the tone on the wired output
            (440 Hz, 880 Hz while A is held, silent while B is held, the
            volume at the -20 dB ceiling); every GBA button through the
            touch screen (slides on the left half for the D-pad, the right
            half for B and A, the side strips for L and R) and the iPod's
            buttons (Volume + A, Volume - B, Play Start, the menu's Select);
            Power opens the menu: Save state, Load state (the frame count
            goes back), Quit: a page with the figures (frames a second,
            pictures drawn, processor busy, sound, memory), a button back to
            the home screen; started again, the
            battery save counted 2 starts. Then CASCADE7 from the chooser:
            its title, a game started, the cursor moved and a disc dropped by
            touch. Saves only in /tmp/gba, the flash file unchanged.
  big:      a 32 MB copy of the check program (padded with a pattern, so a
            user's own game, not in the kit): more than fits in the memory
            left for the game, the rest read from the iPod as needed; the
            program reads every block back right
  bt:       Bluetooth on with headphones connected (the smaller memory
            level): the check program's tone reaches the headphones at or
            under the ceiling; the memory left
  lowest:   memory taken until just enough is left: CASCADE7 runs; with
            2 MB more, the 32 MB game runs with 4 MB of it in memory
  lowmem:   less than enough: the "Not enough memory" page, no game
  missing:  no games on the iPod: the "No GBA games" page
  damaged:  CASCADE7 with 16 bytes changed: the "Game file problem" page;
            a file that is not a GBA game: the same page
With --speed it boots NanoEmu with -icount shift=0 (one guest instruction
per nanosecond of guest time) and runs both games for a while: processor
time against game time gives the share of a 1-GIPS processor they need, for
the device estimate.
"""
import hashlib, json, os, shutil, socket, struct, subprocess, sys, time
import numpy as np

B, Q, G, W = (os.path.abspath(a) for a in sys.argv[1:5])
SPEED = "--speed" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
fails = []
CASES = os.environ.get("GBA_CASES", "play big bt lowest lowmem missing damaged").split()
PEER = "02:4E:50:48:53:01"          # NanoEmu's NanoPhones
GDIR = "Apps/Data/GBA"
TILE = (357, 150)                   # the GBA tile on the home screen
ROWS = {0: (216, 95), 1: (216, 115), 2: (216, 135)}     # the chooser's rows
MENU = {"Resume": (216, 69), "Select": (216, 99), "Save state": (216, 129), "Load state": (216, 159),
        "Quit": (216, 189)}
# the check program's buttons, in the GBA's order (its boxes left to right)
KEYS = ["A", "B", "Select", "Start", "right", "left", "up", "down", "R", "L"]


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


# the emulator helper of the ScummVM test
code = open(os.path.join(T, "scummvm_emu.py")).read()
code = code[code.index("class Emu:"):code.index("def sha(d):")]
g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q, B=B, W=W,
         SHOTS=SHOTS, say=say, bad=bad, sys=sys, T=T, shutil=shutil)
exec(compile(code, "scummvm_emu.py", "exec"), g)
Emu, volume, sound_secs = g["Emu"], g["volume"], g["sound_secs"]


def sha(d):
    return hashlib.sha256(open(os.path.join(d, "store.bin"), "rb").read()).hexdigest()


def big_rom(mb=32):
    """the check program padded to MB megabytes: in block k (from 1) the word
    at each 64 KB is 0x4e000000 | k << 16 | j, the rest k"""
    rom = bytearray(open(os.path.join(G, "nano7-check.gba"), "rb").read())
    rom += b"\xff" * ((1 << 20) - len(rom))
    for k in range(1, mb):
        blk = bytearray([k]) * (1 << 20)
        for j in range(16):
            blk[j << 16:(j << 16) + 4] = struct.pack("<I", 0x4e000000 | k << 16 | j)
        rom += blk
    p = os.path.join(W, "BIGCHECK.gba")
    open(p, "wb").write(rom)
    return p


KIT = [(os.path.join(G, f), GDIR + "/" + f) for f in ("CASCADE7.gba", "nano7-check.gba")]
BIG = big_rom()
store_all = volume("all", KIT + [(BIG, GDIR + "/BIGCHECK.gba")], 128)
sha_all = sha(store_all)
store_kit = volume("kit", KIT)
sha_kit = sha(store_kit)
BASE_MB = int(open(os.path.join(os.path.dirname(T), "gba", "gba.mk")).read().split("GBA_BASE_MB := ")[1].split()[0])
SPARE_MB = 3
# memory taken by a file in a tmpfs of its own (as in the ScummVM test)
BALLAST = ("mkdir -p /root/b; grep -q ' /root/b ' /proc/mounts || mount -t tmpfs -o size=64m ballast /root/b; "
           "avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); "
           "t=%d; dd if=/dev/zero of=/root/b/ballast bs=1M count=$((avail-t)) 2>/dev/null; i=0; "
           "while [ $(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo) -gt $t ] && [ $i -lt 40 ]; do "
           "head -c 1048576 /dev/zero >> /root/b/ballast; i=$((i+1)); done; "
           "echo MEM_LEFT=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)")


def mem_kb(e):
    v = e.val("awk '/MemAvailable/{print $2}' /proc/meminfo")
    return int(v) if v.isdigit() else 0


def img(path):
    from PIL import Image
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.int32)


def gpx(a, gx, gy):
    """the colour of the GBA's pixel (gx, gy) in a screenshot (1.5 x from x 36)"""
    return a[int(gy * 1.5 + 0.75), 36 + int(gx * 1.5 + 0.75)]


def white(c):
    return min(c) > 200


def read_check(path):
    """what the check program shows: buttons held, buttons seen, frame count,
    starts, big-file blocks good and the big-file result"""
    a = img(path)
    held = [KEYS[k] for k in range(10) if white(gpx(a, 15 + k * 23, 72))]
    seen = [KEYS[k] for k in range(10) if gpx(a, 15 + k * 23, 92)[1] > 200 and gpx(a, 15 + k * 23, 92)[0] < 80]
    frame = sum(1 << b for b in range(16) if white(gpx(a, 13 + b * 14, 135)))
    starts = sum(1 << b for b in range(8) if white(gpx(a, 13 + b * 7 * 2, 153)))
    good = sum(1 << b for b in range(8) if white(gpx(a, 134 + b * 12, 153)))
    c = gpx(a, 231, 153)
    res = "all good" if c[1] > 200 and c[0] < 80 else "WRONG" if c[0] > 200 and c[1] < 80 else "none"
    bars = [tuple(int(v > 128) for v in gpx(a, 15 + i * 30, 20)) for i in range(8)]
    return dict(held=held, seen=seen, frame=frame, starts=starts, good=good, res=res, bars=bars)


BARS = [(1, 1, 1), (1, 1, 0), (0, 1, 1), (0, 1, 0), (1, 0, 1), (1, 0, 0), (0, 0, 1), (0, 0, 0)]


def key(e, k, down):
    e.cmd("input-send-event", events=[{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}}])


def freq(a, rate=44100):
    """main frequency of the left channel (zero crossings)"""
    x = a[:, 0] - a[:, 0].mean() if len(a) else a
    if len(x) < rate // 10 or np.abs(x).max() < 300:
        return 0.0
    z = np.nonzero((x[:-1] < 0) & (x[1:] >= 0))[0]
    return (len(z) - 1) * rate / (z[-1] - z[0]) if len(z) > 2 else 0.0


def written_check(e, tag):
    """nothing written outside /tmp; the iPod still read-only"""
    ro = e.val("grep ' /mnt/ipod ' /proc/mounts | grep -c ' ro,'")
    files = e.val("cd /tmp/gba 2>/dev/null && find . -type f | sort | tr '\\n' ' '; echo")
    if ro == "1":
        say("%s: the iPod stayed read-only; the GBA's files in RAM: %s" % (tag, files or "(none)"))
    else:
        bad("%s: read-only %r" % (tag, ro))
    return files


def start_tile(e, row=None):
    n = e.count("launcher: GBA")
    e.tap(*TILE)
    ok = e.wait_count("launcher: GBA", 10, n + 1)
    if row is not None:
        time.sleep(2)
        e.tap(*ROWS[row])
    return ok


def quit_menu(e, shot=None):
    """Quit in the menu; the figures page; a button goes back"""
    n, m = e.count("launcher: back from GBA"), e.count("peak memory")
    e.button("p")
    time.sleep(1)
    e.tap(*MENU["Quit"])
    if not e.wait_count("peak memory", 20, m + 1):
        return False
    time.sleep(1)
    if shot:
        e.shot(shot)
    e.button("spc")
    return e.wait_count("launcher: back from GBA", 10, n + 1)


def case_play():
    e = Emu("play", store_kit)
    if not e.wait("launcher: ready", 60):
        bad("play: no home screen")
    time.sleep(1)
    kb = mem_kb(e)
    e.run("vol 0")                          # the highest the ceiling allows
    e.shot("01-home")
    if not start_tile(e):
        bad("play: the GBA tile did not start gba")
    time.sleep(2)
    e.shot("02-chooser")
    if e.has("No GBA games"):
        bad("play: no games found")
    e.tap(*ROWS[1])                         # nano7-check (CASCADE7 is first)
    if not e.wait("nano7-check started", 30):
        bad("play: the check program did not start")
    say("play: %s; %s (MemAvailable %d KB before, Bluetooth off); %s" % (
        e.last("checked in").split("gba: ")[-1], e.last("memory available").split("gba: ")[-1], kb,
        e.last("game in memory").split("gba: ")[-1]))
    say("play: " + e.last("started in").split("gba: ")[-1])
    if "ARM recompiler" not in e.last("started in"):
        bad("play: the recompiler is not on")
    a0 = len(e.audio())
    time.sleep(3)
    s1 = e.shot("03-check")
    time.sleep(2)
    s2 = e.shot("04-check-2s-later")
    c1, c2 = read_check(s1), read_check(s2)
    rate = (c2["frame"] - c1["frame"]) % 65536 / 2.0
    if c1["bars"] == BARS and not c1["held"] and c1["starts"] == 1 and 40 < rate < 75:
        say("play: the picture: colour bars right, no button held, start 1 (new battery save), frame count "
            "%d then %d two seconds later (about %.0f frames a second)" % (c1["frame"], c2["frame"], rate))
    else:
        bad("play: picture %s / %s, %.0f frames/s" % (c1, c2, rate))
    lvl = e.val("cat /sys/bus/platform/devices/3ca00000.audio/codec_level")
    snd = e.audio()[a0:]
    f440, peak = freq(snd[-44100:]), float(np.abs(snd).max()) if len(snd) else 0.0
    # A (Volume +) held: 880 Hz; B (Volume -) held: silent
    key(e, "up", True)
    time.sleep(0.6)
    a1 = len(e.audio())
    time.sleep(1.2)
    held_a = read_check(e.shot("05-volup-is-A"))["held"]
    f880 = freq(e.audio()[a1:])
    key(e, "up", False)
    time.sleep(0.4)
    key(e, "down", True)
    time.sleep(0.6)
    a2 = len(e.audio())
    time.sleep(1.2)
    held_b = read_check(e.shot("06-voldown-is-B"))["held"]
    quiet = sound_secs(e.audio()[a2:])
    key(e, "down", False)
    time.sleep(0.4)
    lvl2 = e.val("cat /sys/bus/platform/devices/3ca00000.audio/codec_level")
    if 430 < f440 < 450 and 860 < f880 < 900 and quiet == 0 and "left 0x6c right 0x6c" in lvl and \
            "left 0x6c right 0x6c" in lvl2 and e.has("gba: sound on (wired)"):
        say("sound: the tone on the wired output: %.0f Hz (peak %.0f of 32767), %.0f Hz while Volume + (A) is "
            "held, silent while Volume - (B) is held; the volume stayed at the -20 dB ceiling (codec %s)"
            % (f440, peak, f880, lvl2.strip()))
    else:
        bad("sound: %.0f / %.0f Hz, %.1f s while B, codec %r / %r" % (f440, f880, quiet, lvl, lvl2))
    if held_a == ["A"] and held_b == ["B"]:
        say("buttons: Volume + is A, Volume - is B (the picture's boxes)")
    else:
        bad("buttons: Volume + shows %s, Volume - %s" % (held_a, held_b))
    # Play is Start
    key(e, "spc", True)
    time.sleep(0.8)
    held_st = read_check(e.shot("07-play-is-start"))["held"]
    key(e, "spc", False)
    # the touch screen: D-pad slides (left half), B and A (right half), L and R (strips)
    got = {}
    for name, (x0, y0, x1, y1) in (("right", (120, 120, 170, 120)), ("left", (120, 120, 70, 120)),
                                   ("up", (120, 140, 120, 90)), ("down", (120, 100, 120, 150))):
        e.touch(x0, y0, True)
        time.sleep(0.2)
        for i in range(1, 5):
            e.touch(x0 + (x1 - x0) * i // 4, y0 + (y1 - y0) * i // 4, None)
            time.sleep(0.05)
        time.sleep(0.6)
        got[name] = read_check(e.shot("08-touch-" + name))["held"]
        e.touch(x1, y1, False)
        time.sleep(0.4)
    for name, (x, y) in (("B", (330, 60)), ("A", (330, 180)), ("L", (16, 120)), ("R", (414, 120))):
        e.touch(x, y, True)
        time.sleep(0.8)
        got[name] = read_check(e.shot("09-touch-" + name))["held"]
        e.touch(x, y, False)
        time.sleep(0.4)
    wrong = {k: v for k, v in got.items() if v != [k]}
    if held_st == ["Start"] and not wrong:
        say("buttons: Play is Start; slides on the left half are the D-pad (right, left, up, down), the right "
            "half B (upper) and A (lower), the side strips L and R")
    else:
        bad("buttons: Play shows %s; touch wrong: %s" % (held_st, wrong))
    # Power: the menu; Select from it
    e.button("p")
    time.sleep(1)
    e.shot("10-menu")
    e.tap(*MENU["Select"])
    time.sleep(1)
    seen = read_check(e.shot("11-after-select"))["seen"]
    if sorted(seen) == sorted(KEYS):
        say("buttons: Select from the Power menu; the picture has seen all ten GBA buttons")
    else:
        bad("buttons: seen only %s" % seen)
    # save state, run on, load state: the frame count goes back
    e.button("p")
    time.sleep(1)
    e.tap(*MENU["Save state"])
    time.sleep(1.5)
    e.shot("12-state-saved")
    e.tap(*MENU["Resume"])
    time.sleep(0.5)
    f_saved = read_check(e.shot("13-resumed"))["frame"]
    time.sleep(6)
    f_later = read_check(e.shot("14-6s-later"))["frame"]
    e.button("p")
    time.sleep(1)
    e.tap(*MENU["Load state"])
    time.sleep(1.5)
    e.tap(*MENU["Resume"])
    time.sleep(0.5)
    f_loaded = read_check(e.shot("15-state-loaded"))["frame"]
    if e.has("save state written") and e.has("save state loaded") and \
            abs(f_loaded - f_saved) < 120 and f_later - f_loaded > 240:
        say("state: %s; frame count %d after saving, %d six seconds on, %d after loading (back)"
            % (e.last("save state written").split("gba: ")[-1], f_saved, f_later, f_loaded))
    else:
        bad("state: frames %d / %d / %d" % (f_saved, f_later, f_loaded))
    if quit_menu(e, "15a-figures"):
        say("play: Quit in the menu; its figures page; Play back to the home screen")
        for p in ("drawn, processor", "buttons used", "sound off", "peak memory", "battery save written"):
            say("play: " + e.last(p).split("gba: ")[-1])
    else:
        bad("play: Quit did not end gba")
    time.sleep(1.5)
    e.shot("16-back-home")
    # again: the battery save counts 2 starts
    start_tile(e, 1)
    e.wait_count("nano7-check started", 30, 2)
    time.sleep(2)
    c = read_check(e.shot("17-check-again"))
    if c["starts"] == 2 and e.has("battery save loaded"):
        say("save: started again, the battery save (in RAM) counted 2 starts")
    else:
        bad("save: starts %d" % c["starts"])
    quit_menu(e)
    time.sleep(1.5)
    # CASCADE7: title, a game, the cursor moved and a disc dropped by touch
    start_tile(e, 0)
    if not e.wait("CASCADE7 started", 30):
        bad("cascade7: did not start")
    time.sleep(6)
    f = [e.shot("20-cascade7-title")]
    e.button("spc")                         # Start
    time.sleep(3)
    f.append(e.shot("21-cascade7-start"))
    e.tap(330, 180)                         # A
    time.sleep(3)
    f.append(e.shot("22-cascade7-game"))
    frames = [f[-1]]
    for i in range(3):
        e.drag(120, 120, 170, 120, 0.2)     # D-pad right: the cursor
        time.sleep(1)
        e.tap(330, 180)                     # A: drop the disc
        time.sleep(2)
        frames.append(e.shot("2%d-cascade7-drop-%d" % (3 + i, i + 1)))
    changed = sum(pixdiff(a, b) > 0.3 for a, b in zip(f + frames[1:], (f + frames[1:])[1:]))
    if changed >= 4:
        say("cascade7: title, Start, a game; three times the cursor moved right by a slide and a disc dropped "
            "by a tap (%d of %d steps changed the picture)" % (changed, len(f) + len(frames) - 2))
    else:
        bad("cascade7: only %d steps changed the picture" % changed)
    if quit_menu(e, "26-cascade7-figures"):
        say("cascade7: " + e.last("drawn, processor").split("gba: ")[-1] + "; " + e.last("peak memory").split("gba: ")[-1])
    else:
        bad("cascade7: Quit did not end gba")
    errs = [l for l in e.lines() if "gba: core:" in l or "bad jump" in l]
    if errs:
        bad("play: core messages: %s" % errs[:3])
    files = written_check(e, "play")
    if "nano7-check.sav" not in files or "nano7-check.state" not in files:
        bad("play: saves missing in /tmp/gba: %r" % files)
    e.stop()
    if sha(store_kit) != sha_kit:
        bad("play: the flash file changed")
    else:
        say("play: flash file unchanged")


def pixdiff(a, b):
    """the share of pixels (%) that clearly differ"""
    x, y = img(a).mean(axis=2), img(b).mean(axis=2)
    return float((np.abs(x - y) > 40).mean() * 100)


def run_big(e, tag, shot):
    e.sh("gba BIGCHECK.gba & sleep 12; echo %s_SHOT" % tag)
    e.wait("%s_SHOT" % tag, 120)
    c = read_check(e.shot(shot))
    e.run("killall gba; sleep 3")
    return c


def case_big():
    e = Emu("big", store_all)
    e.wait("launcher: ready", 60)
    c = run_big(e, "BIG", "30-big")
    gm = e.last("game in memory")
    if c["good"] == 31 and c["res"] == "all good" and "BIGCHECK.gba checked" in e.last("checked in") and \
            "from the kit" not in e.last("checked in") and "the rest is read from the iPod" in gm:
        say("big: a 32 MB game (not from the kit): %s; all 31 padded blocks read back right; %s"
            % (gm.split("gba: ")[-1], e.last("peak memory").split("gba: ")[-1]))
    else:
        bad("big: %s, %r" % (c, gm))
    e.stop()
    if sha(store_all) != sha_all:
        bad("big: the flash file changed")


def case_bt():
    e = Emu("bt", store_kit, bt=True)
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
    e.sh("gba nano7-check.gba &")
    if not e.wait("nano7-check started", 60):
        bad("bt: the check program did not start")
    time.sleep(8)
    e.shot("40-bt-check")
    e.run("killall gba; sleep 4")
    hp = e.headphones()
    secs = sound_secs(hp, 30)
    peak = float(np.abs(hp).max()) if len(hp) else 0.0
    db = 20 * np.log10(max(peak, 1) / 32768)
    f = freq(hp[len(hp) // 2:])
    say("bt: " + e.last("memory available").split("gba: ")[-1] + "; " + e.last("game in memory").split("gba: ")[-1])
    if e.has("gba: sound on (Bluetooth") and secs >= 3.0 and db <= -19.5 and 430 < f < 450 and \
            e.has("drawn, processor"):
        say("bt: the check program with Bluetooth on: %.1f s of its %.0f Hz tone reached the headphones, peak "
            "%.1f dBFS (ceiling -20 dB); stopped cleanly by SIGTERM; %s" % (secs, f, db,
                                                                           e.last("drawn, processor").split("gba: ")[-1]))
    else:
        bad("bt: sound-on %s, %.1f s at the headphones, %.0f Hz, peak %.1f dBFS" % (
            e.has("gba: sound on (Bluetooth"), secs, f, db))
    written_check(e, "bt")
    e.run("bt off", 60)
    e.stop()


def case_lowest():
    e = Emu("lowest", store_all)
    e.wait("launcher: ready", 60)
    need = BASE_MB + SPARE_MB + 1
    e.sh(BALLAST % (need + 1))
    e.wait_count("MEM_LEFT=", 30, 1)
    left = e.last("MEM_LEFT=")[9:]
    e.sh("gba CASCADE7.gba -frames 600; echo LOW1_DONE")
    time.sleep(8)
    p = e.shot("50-lowest-cascade7")
    ok1 = e.wait("LOW1_DONE", 120) and e.has("CASCADE7 started") and img(p).mean() > 5
    say("lowest: CASCADE7 with %s MB left (needs %d MB): %s; %s" % (
        left, need, "runs" if ok1 else "DID NOT RUN", e.last("drawn, processor").split("gba: ")[-1]))
    if not ok1:
        bad("lowest: CASCADE7 did not run with just enough memory")
    # the 32 MB game with a few MB of it in memory
    e.run("rm -f /root/b/ballast")
    e.sh(BALLAST % (need + 3))
    e.wait_count("MEM_LEFT=", 30, 2)
    left = e.last("MEM_LEFT=")[9:]
    c = run_big(e, "LOWBIG", "51-lowest-big")
    gm = e.last("game in memory")
    if c["good"] == 31 and c["res"] == "all good":
        say("lowest: the 32 MB game with %s MB left: %s; all blocks read back right" % (left, gm.split("gba: ")[-1]))
    else:
        bad("lowest: big game %s, %r" % (c, gm))
    errs = [l for l in e.lines() if "out of memory" in l.lower() or "Not enough" in l]
    if errs:
        bad("lowest: %s" % errs[-1])
    e.run("rm -f /root/b/ballast")
    e.stop()


def screen_case(tag, d, pre, cmd, shot, expect, colour):
    e = Emu(tag, d)
    e.wait("launcher: ready", 60)
    for c in pre:
        e.sh(c)
    time.sleep(3)
    e.sh(cmd + "; echo GBA_EXIT=$?")
    ok = e.wait(expect, 120)
    time.sleep(1.5)
    p = e.shot(shot)
    c = img(p)[0:6, :, :].reshape(-1, 3).mean(axis=0)      # the coloured bar at the top
    e.button("spc")
    done = e.wait("GBA_EXIT=1", 20)
    time.sleep(1)
    started = any(l.startswith("gba: ") and " started in " in l for l in e.lines())
    e.stop()
    shown = all(abs(a - b) < 40 for a, b in zip(c, colour))
    if ok and done and shown and not started:
        say("%s: \"%s\" page, a button goes back" % (tag, expect))
    else:
        bad("%s: log %s, exit %s, page colour %s, started %s" % (tag, ok, done, [int(x) for x in c], started))


def damaged_volume():
    p = os.path.join(W, "CASCADE7-damaged.gba")
    b = bytearray(open(os.path.join(G, "CASCADE7.gba"), "rb").read())
    b[len(b) // 2: len(b) // 2 + 16] = bytes(16)
    open(p, "wb").write(b)
    q = os.path.join(W, "NOTAGAME.gba")
    open(q, "wb").write(os.urandom(4096))
    d = volume("damaged", [(p, GDIR + "/CASCADE7.gba"), (q, GDIR + "/NOTAGAME.gba")])
    os.unlink(p)
    os.unlink(q)
    return d


def speed():
    e = Emu("speed", store_kit, icount=True)
    e.wait("launcher: ready", 600)
    for k, game in enumerate(("nano7-check", "CASCADE7")):
        # 20 s of game time: the title, Start, a few drops
        e.sh("gba %s.gba -frames 1200 & sleep 6; echo SPEED_%d" % (game, k))
        if not e.wait("SPEED_%d" % k, 3600):
            bad("speed: %s did not run" % game)
            continue
        for _ in range(3):
            e.button("spc", 0.3)
            e.tap(330, 180)
            time.sleep(1)
        if not e.wait_count("drawn, processor", 3600, k + 1):
            bad("speed: %s did not finish" % game)
            continue
        e.shot("speed-%s" % game)
        line = e.last("drawn, processor").split("gba: ")[-1]
        # "N frames in T s (F frames/s), D drawn, processor time C s (P%)"
        p = line.replace("(", " ").replace(")", " ").split()
        t, c = float(p[3]), float(p[p.index("time") + 1])
        ips = c / t * 1e9
        say("speed: %s: %s (guest time, one instruction per ns)" % (game, line))
        say("speed: %s: about %.0f million instructions per second of play" % (game, ips / 1e6))
        for mhz in (342, 684):
            say("speed: %s: estimate (not measured) at %d MHz: %.0f%% to %.0f%% of the processor (1 to 0.5 "
                "instructions per clock)" % (game, mhz, 100 * ips / (mhz * 1e6), 100 * ips / (mhz * 0.5e6)))
    e.stop()


if SPEED:
    speed()
else:
    if "play" in CASES:
        case_play()
    if "big" in CASES:
        case_big()
    if "bt" in CASES:
        case_bt()
    if "lowest" in CASES:
        case_lowest()
    if "lowmem" in CASES:
        screen_case("lowmem", store_kit, [BALLAST % (BASE_MB + SPARE_MB - 1)], "gba CASCADE7.gba",
                    "60-lowmem", "Not enough memory", (255, 176, 0))
    if "missing" in CASES:
        screen_case("missing", volume("empty", []), [], "gba", "61-missing", "No GBA games", (255, 176, 0))
    if "damaged" in CASES:
        dmg = damaged_volume()
        screen_case("damaged", dmg, [], "gba CASCADE7.gba", "62-damaged", "Game file problem", (255, 64, 64))
        screen_case("damaged", dmg, [], "gba NOTAGAME.gba", "63-not-a-game", "Game file problem", (255, 64, 64))
print("gba NanoEmu test: %s" % ("FAIL (%d)" % len(fails) if fails else "PASS"))
sys.exit(1 if fails else 0)
