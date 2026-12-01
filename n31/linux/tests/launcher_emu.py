#!/usr/bin/env python3
"""NanoEmu test of the home screen (initramfs/launcher.c) and the Music app
(sound/music.c, itdb.c, decode.c).

The test makes its own music library: tones (nothing copyrighted) as MP3,
AAC in M4A (ffmpeg's own AAC encoder) and WAV, in iPod_Control/Music/F00
with an iTunesCDB (compressed, as the nano 7G has it) written here in the
iTunesDB layout libgpod documents. A plain iTunesDB of the same songs is
on the volume too, for "music --list DIR". Then it boots Linux once:
  home:     the home screen comes up with its ten tiles
  library:  "music --list" reads the iTunesCDB (and a copy of the plain
            iTunesDB): titles (one with an accent), artists, albums, paths
  shell:    Shell tile opens term, Home comes back; Vol + scrolls the text
            back, the "back" key comes back
  paint:    Paint tile, Power comes back
  story:    Story tile runs story in term, Home comes back
  doom:     Doom tile with no WAD: the "No Doom WAD" screen, Play comes back
  quake:    Quake tile with no game data: the "No Quake game data" page,
            Play comes back
  gba:      GBA tile with no games: the "No GBA games" page, Play comes
            back
  settings: Settings tile shows the USB serial console off (as at every
            start), Home comes back
  music:    Music tile: the songs list scrolls; a tap on the first song
            plays MP3, M4A (AAC) and WAV one after the other (checked in
            the capture: right tones, lengths, no glitches), skips the
            songs whose files are missing, then stops; Play pauses (codec
            muted) and plays again; Vol+ never goes above -20 dB; Home
            comes back to the home screen
  flash:    the flash file is unchanged
Usage: tests/launcher_emu.py BUNDLE QEMU WORKDIR
WORKDIR/shots has the screenshots, WORKDIR/audio.wav the capture.
"""
import hashlib, os, shutil, struct, subprocess, sys, time, wave, zlib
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


# ---- the test library ----
def tone(hz, secs, rate, ch, amp=0.25):
    t = np.arange(int(secs * rate)) / rate
    v = (amp * 32767 * np.sin(2 * np.pi * hz * t)).astype("<i2")
    return np.repeat(v[:, None], ch, axis=1)


def wav(path, hz, secs, rate, ch):
    with wave.open(path, "wb") as w:
        w.setnchannels(ch); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(tone(hz, secs, rate, ch).tobytes())


src = os.path.join(W, "src")
os.makedirs(src, exist_ok=True)
wav(os.path.join(src, "a.wav"), 440, 3, 44100, 2)
subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", os.path.join(src, "a.wav"),
                "-codec:a", "libmp3lame", "-b:a", "128k", os.path.join(src, "ABCD.mp3")], check=True)
wav(os.path.join(src, "b.wav"), 1000, 3, 44100, 2)
subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", os.path.join(src, "b.wav"),
                "-codec:a", "aac", "-b:a", "128k", os.path.join(src, "EFGH.m4a")], check=True)
wav(os.path.join(src, "IJKL.wav"), 330, 3, 22050, 1)

# (title, artist, album, track nr, file, ms)
SONGS = [("Tone A440", "Test Tones", "Synthetic", 1, "ABCD.mp3", 3000),
         ("Caf\u00e9 1000", "Test Tones", "Synthetic", 2, "EFGH.m4a", 3000),
         ("Low 330", "Test Tones", "Synthetic", 3, "IJKL.wav", 3000),
         ("Missing song", "Test Tones", "Synthetic", 4, "NOPE.mp3", 3000)]
SONGS += [("Filler %02d" % i, "Zed Fillers", "Scroll", i, "FIL%d.mp3" % i, 1000) for i in range(1, 9)]


def mhod(kind, s):
    b = s.encode("utf-16-le")
    return struct.pack("<4sIIIII", b"mhod", 0x18, 0x18 + 16 + len(b), kind, 0, 0) + \
        struct.pack("<IIII", 1, len(b), 1, 0) + b


def mhit(i, title, artist, album, nr, fn, ms):
    mh = [mhod(1, title), mhod(2, ":iPod_Control:Music:F00:" + fn), mhod(3, album),
          mhod(4, artist), mhod(5, "Test")]
    hl = 0x248                              # as on newer iPods
    head = bytearray(hl)
    struct.pack_into("<4sIIIIII", head, 0, b"mhit", hl, hl + sum(map(len, mh)), len(mh), 100 + i, 1,
                     0x4d503320)
    struct.pack_into("<IIII", head, 36, 1000, ms, nr, len(SONGS))
    return bytes(head) + b"".join(mh)


def itunesdb(compressed):
    items = b"".join(mhit(i, *s) for i, s in enumerate(SONGS))
    mhlt = struct.pack("<4sII", b"mhlt", 0x5c, len(SONGS)) + bytes(0x5c - 12)
    sd1 = mhlt + items
    sd1 = struct.pack("<4sIII", b"mhsd", 0x60, 0x60 + len(sd1), 1) + bytes(0x60 - 16) + sd1
    mhlp = struct.pack("<4sII", b"mhlp", 0x5c, 0) + bytes(0x5c - 12)   # no playlists
    sd2 = struct.pack("<4sIII", b"mhsd", 0x60, 0x60 + len(mhlp), 2) + bytes(0x60 - 16) + mhlp
    body = sd1 + sd2
    hl = 0xbc
    head = bytearray(hl)
    struct.pack_into("<4sIIIII", head, 0, b"mhbd", hl, hl + len(body), 1, 0x75, 2)
    if compressed:
        head[0xa8] = 1
        return bytes(head) + zlib.compress(body, 9)
    return bytes(head) + body


open(os.path.join(src, "iTunesCDB"), "wb").write(itunesdb(True))
open(os.path.join(src, "iTunesDB.plain"), "wb").write(itunesdb(False))

d = os.path.join(W, "vol")
adds = []
for f in ("ABCD.mp3", "EFGH.m4a", "IJKL.wav"):
    adds += ["--add", os.path.join(src, f) + "=iPod_Control/Music/F00/" + f]
adds += ["--add", os.path.join(src, "iTunesCDB") + "=iPod_Control/iTunes/iTunesCDB",
         "--add", os.path.join(src, "iTunesDB.plain") + "=Test/iTunesDB.plain"]
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "64"] + adds,
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
shutil.rmtree(os.path.join(d, "src"), ignore_errors=True)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

# the emulator, capture and tone helpers of the sound test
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
    time.sleep(0.2)
    touch(e, x, y, False)
    time.sleep(0.4)


def swipe(e, x0, y0, x1, y1):
    touch(e, x0, y0, True)
    time.sleep(0.2)
    for k in range(1, 6):
        touch(e, x0 + (x1 - x0) * k // 5, y0 + (y1 - y0) * k // 5, None)
        time.sleep(0.1)
    touch(e, x1, y1, False)
    time.sleep(0.5)


def count(e, pat):
    return sum(1 for l in e.lines() if pat in l and "echo" not in l)


def wait_n(e, pat, n, t):
    end = time.time() + t
    while time.time() < end:
        if count(e, pat) >= n:
            return True
        time.sleep(0.3)
    return False


TILES = {"Shell": (75, 50), "Story": (216, 50), "Doom": (357, 50), "Music": (75, 100), "Paint": (216, 100),
         "Chat": (357, 100), "Quake": (75, 150), "ScummVM": (216, 150), "GBA": (357, 150),
         "Settings": (75, 200)}


def mean(path, box):
    from PIL import Image
    return np.asarray(Image.open(path).convert("RGB").crop(box)).reshape(-1, 3).mean(axis=0)


e = Emu()
plays = []
try:
    # home
    if e.wait("launcher: ready", 30):
        time.sleep(1)
        e.shot("01-home")
        say("home: home screen up")
    else:
        bad("home: no 'launcher: ready'")

    # library
    out = e.run("music --list")
    rows = [l for l in out if "|" in l]
    want = [s[0] for s in SONGS]
    got = [l.split("|")[0].split(None, 1)[1].strip() for l in rows if len(l.split("|")[0].split(None, 1)) > 1]
    if any("library iTunesCDB (compressed), 12 songs" in l for l in out) and got == want and \
            "/mnt/ipod/iPod_Control/Music/F00/EFGH.m4a" in rows[1] and "Test Tones | Synthetic | 0:03" in rows[0]:
        say("library: iTunesCDB (compressed), 12 songs in artist/album/track order, accents kept")
    else:
        bad("library: %s" % out)
    out = e.run("mkdir -p /tmp/alt/iPod_Control/iTunes && cp /mnt/ipod/Test/iTunesDB.plain "
                "/tmp/alt/iPod_Control/iTunes/iTunesDB && music --list /tmp/alt")
    if any("library iTunesDB, 12 songs" in l for l in out) and sum("|" in l for l in out) == 12:
        say("library: plain iTunesDB, 12 songs")
    else:
        bad("library (plain): %s" % out)

    def visit(name, shot, back, wait_s=2.5):
        n_back = count(e, "launcher: back from " + name)
        tap(e, *TILES[name])
        ok = e.wait("launcher: " + name, 10)
        time.sleep(wait_s)
        e.shot(shot)
        e.button(back)
        ok = ok and wait_n(e, "launcher: back from " + name, n_back + 1, 30)
        time.sleep(1)
        return ok

    if visit("Shell", "02-shell", "h"):
        say("shell: Shell tile opens term, Home comes back")
    else:
        bad("shell: did not open or come back")
    # Shell: Volume scrolls back; the "back" key returns (term.c)
    n_back = count(e, "launcher: back from Shell")
    tap(e, *TILES["Shell"])
    ok = e.wait("launcher: Shell", 10)
    time.sleep(2.5)
    e.run("for i in $(seq 1 60); do echo scroll-line-$i; done > $(ls /dev/pts/[0-9]* | tail -1)")
    time.sleep(1.5)
    e.shot("02b-shell-end")
    e.button("up")
    e.button("up")
    time.sleep(1)
    e.shot("02c-shell-back10")
    from PIL import Image
    a0 = np.asarray(Image.open(os.path.join(W, "shots", "02b-shell-end.png")).convert("RGB"))
    a1 = np.asarray(Image.open(os.path.join(W, "shots", "02c-shell-back10.png")).convert("RGB"))
    # the marker bar (C_CUR blue) at the top right shows only when scrolled back
    def blue(a):
        h, w = a.shape[:2]
        top = a[: h // 20, w // 2:] if w > h else a[:, : w // 20]
        return int(((top[..., 2] > 200) & (top[..., 0] < 120)).sum())
    moved = (a0 != a1).any(axis=2).sum()
    tap(e, 410, 104 + 3 * 34 + 17)                  # the red "back" key
    ok = ok and wait_n(e, "launcher: back from Shell", n_back + 1, 30)
    time.sleep(1)
    if ok and moved > 2000 and blue(a1) > blue(a0):
        say("shell: Vol + scrolls back (%d pixels changed, marker shown), back key returns" % moved)
    else:
        bad("shell: scrollback/back key (ok=%s moved=%d blue %d->%d)" % (ok, moved, blue(a0), blue(a1)))
    if visit("Paint", "03-paint", "p"):
        say("paint: Paint tile, Power comes back")
    else:
        bad("paint: did not open or come back")
    if visit("Story", "04-story", "h", 20):
        say("story: Story tile runs story in term, Home comes back")
    else:
        bad("story: did not open or come back")
    if visit("Doom", "05-doom-no-wad", "spc", 6) and any("No Doom WAD" in l for l in e.lines()):
        say("doom: Doom tile, \"No Doom WAD\" screen, Play comes back")
    else:
        bad("doom: no 'No Doom WAD' screen or did not come back")
    if visit("Quake", "05a-quake-no-data", "spc", 6) and any("No Quake game data" in l for l in e.lines()):
        say("quake: Quake tile, \"No Quake game data\" page, Play comes back")
    else:
        bad("quake: no 'No Quake game data' page or did not come back")
    if visit("GBA", "05aa-gba-no-games", "spc", 4) and any("gba: No GBA games" in l for l in e.lines()):
        say("gba: GBA tile, \"No GBA games\" page, Play comes back")
    else:
        bad("gba: no 'No GBA games' page or did not come back")
    if visit("Settings", "05b-settings", "h") and any("settings: usbserial: off" in l for l in e.lines()):
        say("settings: Settings tile shows the USB serial console off, Home comes back")
    else:
        bad("settings: did not open, show 'off' or come back")
    e.shot("06-home-again")

    # music
    tap(e, *TILES["Music"])
    if not e.wait("music: ready", 15):
        bad("music: did not start")
    time.sleep(1)
    e.shot("07-music-songs")
    swipe(e, 200, 200, 200, 60)
    e.shot("08-music-scrolled")
    p_scr = os.path.join(W, "shots", "08-music-scrolled.png")
    swipe(e, 200, 60, 200, 230)                 # back to the top
    n0 = len(captured())
    tap(e, 200, 26 + 18)                        # the first song
    if e.wait("music: playing 1/12", 10):
        time.sleep(1.5)
        e.shot("09-music-now-playing-mp3")
    if wait_n(e, "music: playing 2/12", 1, 20):
        time.sleep(1.5)
        e.shot("10-music-now-playing-m4a")
    stopped = e.wait("music: stopped", 40)
    pl = [l.strip() for l in e.lines() if l.startswith("music:")]
    for l in pl:
        if "playing" in l or "cannot" in l or "stopped" in l or "library" in l:
            say(l)
    order = [l for l in pl if l.startswith("music: playing ")]
    if stopped and len(order) == 3 and "1/12 'Tone A440'" in order[0] and "MP3" in order[0] \
            and "2/12 'Caf\u00e9 1000'" in order[1] and "AAC" in order[1] and "3/12 'Low 330'" in order[2] \
            and sum("cannot play" in l for l in pl) == 9:
        say("music: MP3, M4A and WAV played in order, 9 missing files skipped, then stopped")
    else:
        bad("music: playback order: %s" % pl)
    plays = [("mp3", 440, 3, 8191, 0.03), ("m4a", 1000, 3, 8191, 0.03), ("wav", 330, 3, 8191, 0.03)]

    # pause and play again (the MP3), Vol+ to the top
    tap(e, 60, 10)                              # "< Songs"
    time.sleep(0.5)
    tap(e, 200, 26 + 18)                        # the first song again (in the
    wait_n(e, "music: playing 1/12", 2, 10)     # capture it follows the WAV)
    time.sleep(1)
    e.button("spc")
    paused = e.wait("music: paused", 5)
    time.sleep(0.5)
    mute = e.codec()
    e.button("spc")
    again = e.wait("music: playing again", 5)
    if paused and again and "muted 1" in mute:
        say("music: Play pauses (codec muted) and plays again")
    else:
        bad("music: pause %s, muted '%s', again %s" % (paused, mute, again))
    for _ in range(12):
        e.button("up", hold=0.05)
    vols = [int(l.split()[2]) for l in e.lines() if l.startswith("music: volume ")]
    lvl = e.codec()
    e.shot("11-music-volume-top")
    if vols and max(vols) == -20 and "left 0x6c right 0x6c" in lvl and "level -20 dB" in lvl:
        say("music: Vol+ x12 stops at -20 dB (codec %s)" % lvl.strip())
    else:
        bad("music: volume %s, codec %s" % (vols, lvl))
    e.button("h")
    if e.wait("music: back", 10) and e.wait("launcher: back from Music", 10):
        say("music: Home goes back to the home screen")
    else:
        bad("music: Home did not come back")
    e.run("vol -36")
    time.sleep(1)
    e.shot("12-home-after-music")
finally:
    e.stop()

def chain(a, hz, rate=44100, win=441):
    """the songs play back to back, so each tone is found by 10 ms windows
    whose zero crossings give its frequency: its length (to 10 ms), peak,
    and the jumps a clean sine cannot make inside it"""
    m = a[:, 0]
    nw = len(m) // win
    hit = []
    for i in range(nw):
        w = m[i * win:(i + 1) * win]
        z = np.count_nonzero(np.diff(np.signbit(w)))
        if np.abs(w).max() > 1000 and abs(z * rate / win / 2 - hz) < 60:
            hit.append(i)
    if not hit:
        return 0, 0, 0
    run = [hit[0]]                              # its first play only
    for i in hit[1:]:
        if i - run[-1] > 3:
            break
        run.append(i)
    hit = run
    seg = m[hit[0] * win:(hit[-1] + 1) * win]
    inner = m[(hit[0] + 1) * win:hit[-1] * win]
    step = np.abs(np.diff(inner, 2))
    limit = 1.5 * np.abs(seg).max() * (2 * np.pi * hz / rate) ** 2 + 40
    return len(hit) * win / rate, np.abs(seg).max(), int((step > limit).sum())


whole = captured()                              # complete now that NanoEmu stopped
for tag, hz, secs, peak, tol in plays:
    ln, pk, glitches = chain(whole, hz)
    if abs(ln - secs) <= tol and abs(pk - peak) < peak * 0.12 and glitches == 0:
        say("%s: %.2f s of %d Hz, peak %d, no jumps" % (tag, ln, hz, pk))
    else:
        bad("%s: %.2f s, peak %d, %d glitches (want %.1f s of %d Hz, peak %d)"
            % (tag, ln, pk, glitches, secs, hz, peak))

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
shutil.rmtree(src, ignore_errors=True)
print("launcher NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
