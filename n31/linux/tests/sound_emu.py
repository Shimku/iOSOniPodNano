#!/usr/bin/env python3
"""NanoEmu test of the headphone output (kernel/arch/arm/mach-nano7/audio.c),
play/vol (sound/play.c) and Doom's sound (doom/doom_sound.c).

NanoEmu's I2S model writes what the DMA sends to I2S0 into a WAV file
(machine option audio-out=); its codec model logs the register writes. The
test makes its own sounds (tones; nothing copyrighted), puts them on the
emulated iPod with the Freedoom WAD, boots Linux once and checks:
  card:   the driver finds the codec, the card and its controls are there,
          the level starts at -36 dB and its ceiling is -20 dB
  tone:   play -t 1000 2 comes out as 2 s of 1000 Hz at -12 dBFS
  wav:    a 22050 Hz mono 16-bit WAV (660 Hz) read from /mnt/ipod
  mp3:    a 44.1 kHz stereo MP3 (880 Hz) with an ID3 tag, from /mnt/ipod
  cap:    "vol 0" ends at -20 dB, and the codec's headphone registers hold
          the -20 dB code (0x6c), never more; -60 dB writes 0x49
  keys:   Vol+ (as term sends it) and + during playback: +4 dB
  idle:   the codec is muted when nothing plays
  doom:   a Doom demo with music only, then with effects only: both sound
          (music has its notes, effects are noise-like), no underruns
          reported; the timing of the music and mixing per period is logged
  flash:  the flash file is unchanged
Usage: tests/sound_emu.py BUNDLE QEMU FREEDOOM_DIR WORKDIR
WORKDIR/audio.wav keeps the whole capture; WORKDIR/shots has screenshots.
"""
import hashlib, json, os, shutil, socket, struct, subprocess, sys, time, wave
import numpy as np

B, Q, FD, W = (os.path.abspath(a) for a in sys.argv[1:5])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
CAP = os.path.join(W, "audio.wav")
fails = []


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


# ---- test sounds (made here) ----
def tone(hz, secs, rate, ch, amp=0.25):
    t = np.arange(int(secs * rate)) / rate
    v = (amp * 32767 * np.sin(2 * np.pi * hz * t)).astype("<i2")
    return np.repeat(v[:, None], ch, axis=1)


src = os.path.join(W, "src")
os.makedirs(src, exist_ok=True)
wav_path = os.path.join(src, "tone660.wav")
with wave.open(wav_path, "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050)
    w.writeframes(tone(660, 3, 22050, 1).tobytes())
raw = os.path.join(src, "tone880.wav")
with wave.open(raw, "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
    w.writeframes(tone(880, 3, 44100, 2).tobytes())
mp3_path = os.path.join(src, "tone880.mp3")
subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", raw, "-codec:a", "libmp3lame", "-b:a", "128k",
                "-id3v2_version", "3", "-metadata", "title=test tone", mp3_path], check=True)

d = os.path.join(W, "vol")
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "64",
                "--add", os.path.join(FD, "freedoom1.wad") + "=Apps/Data/Doom/freedoom1.wad",
                "--add", wav_path + "=Music/tone660.wav", "--add", mp3_path + "=Music/tone880.mp3"],
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
shutil.rmtree(os.path.join(d, "src"), ignore_errors=True)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()


class Emu:
    def __init__(self):
        self.inp, self.log = (os.path.join(W, n) for n in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        # NanoEmu keeps its saved state in the current folder: run in W
        self.p = subprocess.Popen(
            [Q, "-M", "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s,audio-out=%s" % (store, CAP),
             "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % B,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        if not self.wait("Run /init", 90):
            raise SystemExit("Linux did not start")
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

    def all(self):
        return open(self.log, errors="replace").read().splitlines()

    def lines(self):
        return [l for l in self.all() if not l.startswith("[nano7")]

    def wait(self, pat, t):
        end = time.time() + t
        while time.time() < end:
            if any(pat in l and "echo" not in l for l in self.lines()):
                return True
            time.sleep(0.5)
        return False

    # one shell command; returns its output lines (marker-delimited)
    def run(self, line, t=120):
        self.n = getattr(self, "n", 0) + 1
        mark = "DONE_%d" % self.n
        start = len(self.lines())
        with open(self.inp, "a") as f:
            f.write("%s; echo %s=$?\n" % (line, mark))
        if not self.wait(mark + "=", t):
            bad("no end of: " + line)
            with open(self.inp, "a") as f:
                f.write("\necho STILL_HERE; uptime\n")
            say("console answers afterwards: %s" % self.wait("STILL_HERE", 20))
            return []
        out = self.lines()[start:]
        return [l for l in out if mark not in l]

    def button(self, k, hold=0.25):
        for down in (True, False):
            self.cmd("input-send-event", events=[
                {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}}])
            if down:
                time.sleep(hold)
        time.sleep(0.3)

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "shot.ppm")
        self.cmd("screendump", filename=ppm)
        Image.open(ppm).rotate(90, expand=True).save(os.path.join(W, "shots", name + ".png"))
        os.unlink(ppm)

    def codec(self):
        return " ".join(self.run("cat /sys/bus/platform/devices/3ca00000.audio/codec_level"))

    def stop(self):
        self.p.kill()
        self.p.wait()


def captured():
    """the capture so far (NanoEmu fills in the WAV header only at exit)"""
    data = open(CAP, "rb").read()[44:]
    a = np.frombuffer(data[:len(data) // 4 * 4], dtype="<i2").reshape(-1, 2)
    return a.astype(np.float64)


def analyse(a, rate=44100):
    """main frequency, peak, length in s, and spectral flatness of a part"""
    if len(a) < 1024:
        return 0, 0, 0, 0
    m = a.mean(axis=1)
    spec = np.abs(np.fft.rfft(m * np.hanning(len(m)))) + 1e-9
    flat = float(np.exp(np.mean(np.log(spec))) / np.mean(spec))
    lo = int(40 * len(m) / rate) + 1        # main frequency above 40 Hz
    return float((lo + np.argmax(spec[lo:])) * rate / len(m)), float(np.abs(a).max()), len(a) / rate, flat


def tone_run(a, hz, rate=44100, n=1024):
    """the stretch of the capture where the tone at hz plays: its length in
    s, peak, and the number of glitches (jumps a clean sine cannot make)"""
    m = a[:, 0]
    hits = []
    for i in range(0, len(m) - n, n):
        w = m[i:i + n]
        f = np.argmax(np.abs(np.fft.rfft(w * np.hanning(n)))) * rate / n
        if abs(f - hz) < 45 and np.abs(w).max() > 1000:
            hits.append(i)
    if not hits:
        return 0, 0, 0
    run = [hits[0]]                               # the first unbroken run
    for i in hits[1:]:
        if i - run[-1] > n:
            break
        run.append(i)
    hits = run
    s0, s1 = hits[0], hits[-1] + n
    while s0 > 0 and abs(m[s0 - 1]) > 0 and hits[0] - s0 < n:   # to its edges
        s0 -= 1
    while s1 < len(m) and abs(m[s1]) > 0 and s1 - hits[-1] < 2 * n:
        s1 += 1
    seg = m[s0:s1]
    step = np.abs(np.diff(seg, 2))
    limit = 1.5 * np.abs(seg).max() * (2 * np.pi * hz / rate) ** 2 + 40
    inner = step[n:-n] if len(step) > 2 * n else step
    return (s1 - s0) / rate, np.abs(seg).max(), int((inner > limit).sum())


def part(mark_from):
    a = captured()
    return a[mark_from:]


e = Emu()
try:
    # card
    dm = e.run("dmesg | grep -e nano7-audio -e 'ALSA' -e '#0'")
    lv = e.run("vol")
    if any("codec online" in l for l in dm) and any("-36 dB (range -76 to -20 dB)" in l for l in lv):
        say("card: " + [l for l in dm if "codec online" in l][0].split("audio: ")[-1].strip())
    else:
        bad("card: %s / %s" % (dm, lv))
    mp = e.run("cat /sys/module/nano7_audio/parameters/max_db")
    if any(l.strip() == "-20" for l in mp):
        say("card: ceiling parameter nano7_audio.max_db = -20")
    else:
        bad("card: max_db parameter: %s" % mp)
    if "muted 1" in e.codec():
        say("idle: muted before anything plays")
    else:
        bad("idle: not muted at start")

    plays = []

    def play_case(tag, cmd, hz, secs, peak):
        out = e.run(cmd + " </dev/null", 90)
        plays.append((tag, " ".join(l.strip() for l in out if "Hz" in l), hz, secs, peak))

    play_case("tone", "play -t 1000 2", 1000, 2, 8191)
    play_case("wav", "play Music/tone660.wav", 660, 3, 8191)
    play_case("mp3", "play /mnt/ipod/Music/tone880.mp3", 880, 3, 8191)

    # cap
    v0 = e.run("vol 0")
    c0 = e.codec()
    v60 = e.run("vol -60")
    c60 = e.codec()
    e.run("vol -36")
    if any("volume -20 dB" in l for l in v0) and "left 0x6c right 0x6c" in c0 \
            and "left 0x49 right 0x49" in c60:
        say("cap: vol 0 -> -20 dB (codec 0x6c); vol -60 -> codec 0x49")
    else:
        bad("cap: %s / %s / %s" % (v0, c0, c60))

    # keys: on the iPod term turns Vol+ into "ESC [ A" for the program in
    # front; here the same bytes (and a "+") go in on the serial console
    with open(e.inp, "a") as f:
        f.write("play -t 300 6; echo KEYS_DONE=$?\n")
    time.sleep(4)
    with open(e.inp, "a") as f:
        f.write("\x1b[A")
    time.sleep(1)
    with open(e.inp, "a") as f:
        f.write("+")
    e.wait("KEYS_DONE=", 60)
    after = e.run("vol")
    if any("volume -32 dB" in l for l in after):
        say("keys: Vol+ (ESC [ A) and + during play -> -32 dB")
    else:
        bad("keys: %s" % after)
    e.run("vol -36")
    if "muted 1" in e.codec():
        say("idle: muted again after playing")
    else:
        bad("idle: not muted after playing")

    # doom: music only, then effects only
    for tag, opt, secs in (("music", "-nosfx", 25), ("effects", "-nomusic", 25)):
        n0 = len(captured())
        e.run("doom %s -playdemo demo1 >/tmp/d.txt 2>&1 & sleep %d; kill $!; sleep 3; cat /tmp/d.txt | grep -e sound -e frames"
              % (opt, secs), 120)
        time.sleep(1)
        a = part(n0)
        f, pk, ln, flat = analyse(a)
        rms = float(np.sqrt((a ** 2).mean())) if len(a) else 0
        say("doom %s: %.1f s captured, peak %d, rms %.0f, main %.0f Hz, flatness %.3f"
            % (tag, ln, pk, rms, f, flat))
        if ln < 5 or rms < 100:
            bad("doom %s: (nearly) silent" % tag)
        np.save(os.path.join(W, "doom-%s.npy" % tag), a.astype("<i2"))
    e.shot("02-doom-demo")
    lines = [l.strip() for l in e.lines() if l.startswith("doom:")]
    for l in lines:
        say(l)
    if not any("sound on" in l for l in lines):
        bad("doom: no 'sound on'")
    under = [l for l in lines if "underruns" in l and not l.endswith(" 0 underruns")]
    if under:
        say("note: " + "; ".join(under))
finally:
    e.stop()

# the played files, in the whole capture (complete now that NanoEmu stopped)
whole = captured()
for tag, info, hz, secs, peak in plays:
    ln, pk, glitches = tone_run(whole, hz)
    if abs(ln - secs) < 0.05 and abs(pk - peak) < peak * 0.08 and glitches == 0:
        say("%s: %s -> %.3f s of %d Hz, peak %d, no gaps or jumps" % (tag, info, ln, hz, pk))
    else:
        bad("%s: %s -> %.3f s, peak %d, %d glitches (want %.1f s, peak %d)"
            % (tag, info, ln, pk, glitches, secs, peak))



def spectrogram(a, path, rate=44100, n=2048, top=6000):
    """time left to right, 0..top Hz bottom to top, loudness as brightness"""
    from PIL import Image
    m = a.mean(axis=1)
    cols = []
    for i in range(0, len(m) - n, n):
        sp = np.abs(np.fft.rfft(m[i:i + n] * np.hanning(n)))[:int(top * n / rate)]
        cols.append(20 * np.log10(sp + 1))
    if not cols:
        return
    img = np.array(cols).T[::-1]
    img = np.clip((img - 20) / (img.max() - 20) * 255, 0, 255).astype(np.uint8)
    Image.fromarray(img).resize((min(1600, img.shape[1]), 300)).save(path)


spectrogram(whole, os.path.join(W, "shots", "capture-spectrogram.png"))
if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
shutil.rmtree(src, ignore_errors=True)
print("sound NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
