#!/usr/bin/env python3
"""NanoEmu test of Rockbox (rockbox-nano7.bin, n31/linux/rockbox).

The test makes a small iPod volume with tones (nothing copyrighted):
Music/A440.mp3 (MP3, 440 Hz, 4 s), Music/B1000.m4a (AAC in M4A, 1000 Hz,
4 s) and Music/Long330.mp3 (330 Hz, 30 s), then boots the bundle once:
  menu:     Rockbox comes up on its main menu
  buttons:  Play opens Files, then the iPod's files, Vol - moves down to
            Music, Play opens it
  play:     Play on A440 plays the folder: MP3 at 440 Hz, AAC at 1000 Hz,
            then Long330 (checked in the capture: tones, lengths, and no
            glitches away from the track changes)
  volume:   Vol + many times while playing: the codec goes up but never
            above -20 dB (the driver's ceiling)
  pause:    Play pauses (no sound in the capture) and plays again
  touch:    a tap on "Files" in the main menu and on "iPod" in Files opens
            the same screens as the buttons did; a tap on A440 plays it
  ro:       "Delete" on A440.mp3 is refused by the read-only guard
            ("Delete Failed"); the iPod's files are all still there
  ram:      Rockbox's settings/resume files are only in the RAM folder
  power:    holding Power ends Rockbox and the iPod restarts
  flash:    the flash file is unchanged
Usage: tests/rockbox_emu.py BUNDLE QEMU WORKDIR
WORKDIR/shots has the screenshots, WORKDIR/audio.wav the capture.
"""
import hashlib, os, re, subprocess, sys, time, wave
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
CAP = os.path.join(W, "audio.wav")
fails = []


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


def wav(path, hz, secs, rate=44100):
    t = np.arange(int(secs * rate)) / rate
    v = (0.25 * 32767 * np.sin(2 * np.pi * hz * t)).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(np.repeat(v[:, None], 2, axis=1).tobytes())


src = os.path.join(W, "src")
os.makedirs(src, exist_ok=True)
for name, hz, secs, codec in (("A440.mp3", 440, 4, "libmp3lame"), ("B1000.m4a", 1000, 4, "aac"),
                              ("Long330.mp3", 330, 30, "libmp3lame")):
    wav(os.path.join(src, "t.wav"), hz, secs)
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", os.path.join(src, "t.wav"),
                    "-codec:a", codec, "-b:a", "128k", os.path.join(src, name)], check=True)
os.unlink(os.path.join(src, "t.wav"))

d = os.path.join(W, "vol")
adds = []
for f in ("A440.mp3", "B1000.m4a", "Long330.mp3"):
    adds += ["--add", os.path.join(src, f) + "=Music/" + f]
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "64"] + adds,
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

code = open(os.path.join(T, "sound_emu.py")).read()
code = code[:code.index("e = Emu()")]          # its definitions only
code = code[code.index("class Emu:"):]
g = dict(os=os, json=__import__("json"), socket=__import__("socket"), subprocess=subprocess,
         time=time, np=np, Q=Q, B=B, W=W, CAP=CAP, store=store, d=d, say=say, bad=bad)
exec(compile(code, "sound_emu.py", "exec"), g)
Emu, captured, tone_run = g["Emu"], g["captured"], g["tone_run"]


def touch(e, vx, vy, down):
    ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
          {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
    if down is not None:
        ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
    e.cmd("input-send-event", events=ev)


def tap(e, x, y):
    touch(e, x, y, True)
    time.sleep(0.15)
    touch(e, x, y, False)
    time.sleep(1.5)


def img(name):
    from PIL import Image
    return np.asarray(Image.open(os.path.join(W, "shots", name + ".png")).convert("RGB")).astype(int)


def shot(e, name):
    time.sleep(1.5)
    e.shot(name)
    return img(name)


def track(a, hz, rate=44100, n=1024, edge=2048):
    """length and peak as tone_run(); glitches counted only more than
    'edge' samples away from the track's ends (the next track follows
    without a gap, so the wave jumps there, and AAC starts with one frame
    of decoder delay)"""
    secs, peak, _ = tone_run(a, hz)
    m = a[:, 0]
    hits = [i for i in range(0, len(m) - n, n)
            if abs(np.argmax(np.abs(np.fft.rfft(m[i:i + n] * np.hanning(n)))) * rate / n - hz) < 45
            and np.abs(m[i:i + n]).max() > 1000]
    if not hits:
        return 0, 0, 0
    run = [hits[0]]
    for i in hits[1:]:
        if i - run[-1] > n:
            break
        run.append(i)
    seg = m[run[0] + edge:run[-1] + n - edge]
    if len(seg) < 3:
        return secs, peak, 0
    limit = 1.5 * np.abs(seg).max() * (2 * np.pi * hz / rate) ** 2 + 40
    return secs, peak, int((np.abs(np.diff(seg, 2)) > limit).sum())


def same(a, b, y1=None):
    """the same screen below the status bar (which shows play state): fewer
    than 100 pixels differ (a changed list line alone is several hundred)"""
    return int((np.abs(a[20:y1] - b[20:y1]).max(axis=2) > 60).sum()) < 100


SEL = (8, 80, 424, 134)          # the selected (second) row of a list


def selected_bar(a):
    x0, y0, x1, y1 = SEL
    r, gg, b = a[y0:y1, x0:x1].reshape(-1, 3).mean(axis=0)
    return r > 150 and gg > 110 and b < 110          # Rockbox's gold bar


def level(e):
    s = e.codec()
    try:
        return int(s.split("level")[1].split("dB")[0])
    except (IndexError, ValueError):
        return None


def refusals(e):
    return [l for l in e.lines() if l.startswith("ro-guard: refused")]


e = Emu()
try:
    listing0 = e.run("cd /mnt/ipod && find . | sort && cd /")
    if not e.wait("rockbox-init: iPod files (read-only)", 20):
        bad("init: the iPod's files are not mounted")
    out = e.run("pidof rockbox; mount | grep -c 'rbroot/iPod.*ro,'")
    if len(out) < 2 or not out[0].strip().isdigit() or out[1].strip() != "1":
        bad("init: rockbox not running or iPod folder not read-only: %s" % out)
    time.sleep(6)
    menu = shot(e, "01-main-menu")
    if selected_bar(menu) and menu[20:].std() > 20:
        say("menu: Rockbox main menu up")
    else:
        bad("menu: no Rockbox menu on the screen")

    e.button("spc")
    files = shot(e, "02-files")
    e.button("spc")
    ipod = shot(e, "03-ipod-files")
    root = sorted([l[2:] for l in listing0 if l.count("/") == 1 and l.startswith("./")], key=str.lower)
    dirs = [x for x in root if e.run("[ -d /mnt/ipod/%s ] && echo DIR" % x)[-1:] == ["DIR"]]
    steps = dirs.index("Music")
    for _ in range(steps):
        e.button("down", hold=0.1)
    music_sel = shot(e, "04-music-selected")
    e.button("spc")
    music = shot(e, "05-music-folder")
    if not (same(menu, files) or same(files, ipod) or same(ipod, music)) and selected_bar(music):
        say("buttons: Files, the iPod's files (%s), Music" % ", ".join(dirs))
    else:
        bad("buttons: screens did not change as expected")

    n0 = len(captured())
    l0 = level(e)
    e.button("spc")
    time.sleep(10)
    e.shot("06-now-playing")
    vols = []
    for _ in range(25):
        e.button("up", hold=0.05)
    vols.append(level(e))
    e.shot("07-volume-up")
    for _ in range(3):
        e.button("up", hold=0.05)
    vols.append(level(e))
    a = captured()[n0:]
    r440 = track(a, 440)
    r1000 = track(a, 1000)
    say("MP3 440 Hz: %.2f s, peak %d, glitches %d" % r440)
    say("AAC 1000 Hz: %.2f s, peak %d, glitches %d" % r1000)
    if 3.8 < r440[0] < 4.3 and r440[2] == 0 and 3.8 < r1000[0] < 4.3 and r1000[2] == 0:
        say("play: MP3 then AAC, right tones and lengths")
    else:
        bad("play: MP3/AAC not as expected")
    say("codec level: start %s dB, after Vol + x25 %s dB, x28 %s dB" % (l0, vols[0], vols[1]))
    if l0 == -36 and vols[0] == -20 and vols[1] == -20:
        say("volume: goes up, stops at the -20 dB ceiling")
    else:
        bad("volume: %s %s" % (l0, vols))

    e.button("spc")                          # pause
    time.sleep(1)
    n1 = len(captured())
    time.sleep(2)
    paused = captured()[n1:]
    e.shot("08-paused")
    e.button("spc")                          # play again
    time.sleep(3)
    n2 = len(captured())
    time.sleep(1.5)
    r330 = tone_run(captured()[n2:], 330)
    quiet = len(paused) == 0 or np.abs(paused).max() < 50
    if quiet and r330[0] > 1.0:
        say("pause: silent while paused, 330 Hz again after Play")
    else:
        bad("pause: paused peak %s, after Play %s" % (np.abs(paused).max() if len(paused) else 0, r330))
    e.button("spc")                          # pause for the rest

    for _ in range(4):                       # back to the main menu
        e.button("h")
        time.sleep(0.8)
    menu2 = shot(e, "09-main-menu-again")
    tap(e, 120, 107)                         # "Files" (second row)
    t_files = shot(e, "10-touch-files")
    tap(e, 120, 107)                         # "iPod"
    t_ipod = shot(e, "11-touch-ipod")
    ok_touch = same(menu2, menu, 140) and same(t_files, files) and same(t_ipod, ipod)
    for _ in range(steps):
        e.button("down", hold=0.1)
    e.button("spc")                          # Music, A440 at the top
    time.sleep(1.5)
    n3 = len(captured())
    tap(e, 120, 107)                         # tap A440
    time.sleep(3)
    e.shot("12-touch-play")
    r = tone_run(captured()[n3:], 440)
    if ok_touch and r[0] > 1.5:
        say("touch: taps open Files and the iPod's files (same screens), a tap plays A440")
    else:
        bad("touch: screens same %s, A440 by tap %s" % (ok_touch, r))
    e.button("spc")                          # pause
    time.sleep(6)

    e.button("h")                            # back to the Music folder, A440 selected
    time.sleep(1)
    n_ref = len(refusals(e))
    e.button("spc", hold=1.5)                # context menu
    e.shot("13-context-menu")
    for _ in range(5):
        e.button("down", hold=0.1)
    e.shot("14-delete-directory")
    e.button("spc")
    e.shot("15-delete-confirm")
    e.button("spc")
    time.sleep(2)
    e.shot("16-delete-failed")
    refs = refusals(e)[n_ref:]
    listing1 = e.run("cd /mnt/ipod && find . | sort && cd /")
    for l in refs:
        say(l)
    if refs and all("/tmp/rbroot/iPod/" in l for l in refs) and listing1 == listing0:
        say("ro: deleting A440.mp3 was refused by the guard, every file still there")
    else:
        bad("ro: refusals %s, files unchanged %s" % (refs, listing1 == listing0))

    out = e.run("ls -A /tmp/rbroot/.rockbox | grep -v -x -e backdrops -e bookmark.ignore -e codecs "
                "-e codepages -e database.ignore -e eqs -e fonts -e icons -e langs -e tagnavi.config "
                "-e talkclips.ignore -e themes -e viewers.config -e wps")
    out = [l.strip() for l in out if re.match(r"^[\w.+-]+$", l.strip())]   # file names only
    other = [l for l in refusals(e) if "/tmp/rbroot/iPod/" not in l]
    say("RAM .rockbox files: %s" % ", ".join(out))
    if out and not other:
        say("ram: settings and resume files only in the RAM folder; no other refusals")
    else:
        bad("ram: files %s, other refusals %s" % (out, other))

    e.button("p", hold=4)
    if e.wait("rockbox: exit 0", 15) and e.wait("reboot: Restarting system", 15):
        say("power: holding Power ends Rockbox, the iPod restarts")
    else:
        e.shot("17-power-hold")
        say("power: last lines: %s" % " | ".join(e.lines()[-8:]))
        bad("power: no exit / restart after holding Power")
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before:
    say("flash: the flash file is unchanged")
else:
    bad("flash: the flash file changed")

print("rockbox-test: %s" % ("PASS" if not fails else "FAIL (%d)" % len(fails)))
sys.exit(1 if fails else 0)
