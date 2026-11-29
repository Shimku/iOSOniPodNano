#!/usr/bin/env python3
"""NanoEmu test of Bluetooth headphones (kernel/arch/arm/mach-nano7/nano7-bt.c,
mainline hci_bcm/btbcm, bt/, the Settings tile, sound/nanosnd.h) on the real
build. NanoEmu models the BCM2076B1 behind UART1 and, with bt-peer=headset,
headphones "NanoPhones" in range (A2DP sink; the SBC it receives is saved
with NANO7_BT_A2DP_OUT). Checks:
  boot:      Bluetooth off (nano7_bt.enable N, no hci0, chip not powered)
  settings:  the Settings tile's switch turns it on; Scan lists NanoPhones;
             a tap on its row pairs and connects; "bt status" says playing
  keys:      the pairing is under /var/lib/bluetooth, in RAM; the iPod's
             files are still mounted read-only
  sound:     "play" tones reach the headphones (decoded from the SBC):
             right pitch, the wired volume (-36 dB start), at most -20 dB
             (vol 0), and still -20 dB with the wired driver's own ceiling
             raised to 0 dB (btpcm keeps its own)
  wired:     after "bt disconnect" the sound goes to the wired output again
  off:       "bt off": chip held in reset, no daemons, no hci0
  firmware:  with only an iOS image without the patch file: "no iOS image
             with the chip patch"; with a test image holding a stand-in
             patch (made-up Write_RAM records, not Broadcom's): btbcm sends
             every record and launches it, the image is mounted read-only
             and released afterwards
  flash:     the flash file is unchanged
With ROCKBOX (rockbox-nano7.bin), also:
  rockbox:   iOS/rockbox-bluetooth.txt names NanoPhones: the bundle pairs
             before Rockbox starts and Rockbox's playback (A440.mp3)
             reaches the headphones, not the wired output
The firmware part needs mkfs.hfsplus (hfsprogs) on the computer running the
test; without it that part is reported as not run.
Usage: tests/bt_emu.py BUNDLE QEMU WORKDIR [ROCKBOX]
"""
import hashlib, json, os, shutil, socket, subprocess, sys, time, wave
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
RB = os.path.abspath(sys.argv[4]) if len(sys.argv) > 4 else None
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []
EN = "/sys/module/nano7_bt/parameters/enable"
STATS = "/sys/module/nano7_bt/parameters/stats"
PEER = "02:4E:50:48:53:01"          # NanoEmu's NanoPhones


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


def standin_hcd(path):
    """made-up patch records (Write_RAM 0xfc4c, then Launch_RAM 0xfc4e)"""
    out = b""
    for i in range(20):
        addr = 0x00226000 + i * 128
        data = bytes((i * 7 + k) & 0xff for k in range(128))
        out += b"\x4c\xfc" + bytes([4 + len(data)]) + addr.to_bytes(4, "little") + data
    out += b"\x4e\xfc\x04\xff\xff\xff\xff"
    open(path, "wb").write(out)
    return 20, 20 * 128


def make_volume(d, adds, mb=48):
    subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)] + adds,
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.unlink(os.path.join(d, "volume.img"))
    return os.path.join(d, "store.bin")


def emu_class(store, d, cap, sbc):
    code = open(os.path.join(T, "sound_emu.py")).read()
    code = code[code.index("class Emu:"):code.index("e = Emu()")]
    code = code.replace('audio-out=%s" % (store, CAP)', 'audio-out=%s,bt-peer=headset" % (store, CAP)')
    os.environ["NANO7_BT_A2DP_OUT"] = sbc
    os.environ.pop("NANO7_BT_TRACE", None)
    g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q,
             B=B, W=W, CAP=cap, store=store, d=d, say=say, bad=bad)
    exec(compile(code, "sound_emu.py", "exec"), g)
    return g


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


def val(e, cmd):
    out = [l.strip() for l in e.run(cmd) if l.strip() and not l.lstrip().startswith("[")
           and "echo DONE_" not in l and not l.strip().startswith("~ #")]
    return out[-1] if out else ""


def has(e, s):
    return any(s in l for l in e.all())


def wait_log(e, s, t):
    end = time.time() + t
    while time.time() < end:
        if has(e, s):
            return True
        time.sleep(0.3)
    return False


def sbc_pcm(sbc):
    """the headphones' received audio, decoded (16-bit stereo 44100 Hz)"""
    raw = sbc + ".raw"
    if not os.path.exists(sbc) or os.path.getsize(sbc) == 0:
        return np.zeros((0, 2))
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "sbc", "-i", sbc, "-f", "s16le",
                    "-ac", "2", "-ar", "44100", raw], check=True)
    return np.fromfile(raw, dtype="<i2").reshape(-1, 2).astype(np.float64)


def tone(a, hz, rate=44100, n=4096):
    """seconds of the capture where hz is the main tone, and its median peak"""
    m = a[:, 0] if len(a) else a
    peaks = []
    for i in range(0, len(m) - n, n):
        w = m[i:i + n]
        f = np.argmax(np.abs(np.fft.rfft(w * np.hanning(n)))) * rate / n
        if abs(f - hz) < 30 and np.abs(w).max() > 20:
            peaks.append(np.abs(w).max())
    if not peaks:
        return 0.0, 0.0
    return len(peaks) * n / rate, float(np.median(peaks))


def dbfs(p):
    return 20 * np.log10(max(p, 1) / 32768)


# ---------------- the Linux bundle ----------------
src = os.path.join(W, "src")
os.makedirs(src, exist_ok=True)
fw_ok = shutil.which("mkfs.hfsplus") is not None
adds = []
if fw_ok:
    img = os.path.join(src, "blank.img")
    open(img, "wb").truncate(8 << 20)
    subprocess.run(["mkfs.hfsplus", "-v", "iOS test", img], check=True, stdout=subprocess.DEVNULL)
    n_rec, n_bytes = standin_hcd(os.path.join(src, "standin.hcd"))
    adds += ["--add", img + "=iOS/iOS 0.0 test.img", "--add",
             os.path.join(src, "standin.hcd") + "=Test/standin.hcd"]
d = os.path.join(W, "vol")
store = make_volume(d, adds)
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
SBC = os.path.join(W, "a2dp.sbc")
CAP = os.path.join(W, "audio.wav")
g = emu_class(store, d, CAP, SBC)
captured = g["captured"]

e = g["Emu"]()
try:
    if not e.wait("launcher: ready", 60):
        bad("boot: no home screen")
    en = val(e, "cat " + EN)
    hci = val(e, "ls /sys/class/bluetooth | wc -l")
    st = val(e, "cat " + STATS)
    bst = val(e, "bt status")
    if en == "N" and hci == "0" and st.startswith("powered 0 open 0") and bst == "bt: off":
        say("boot: off (enable N, no hci0, chip not powered, status off)")
    else:
        bad("boot: enable %r hci %r stats %r status %r" % (en, hci, st, bst))

    # Settings: switch, Scan, tap the row
    tap(e, 355, 172)
    if not e.wait("settings: ready", 15):
        bad("settings: did not open")
    else:
        time.sleep(1)
        e.shot("01-settings-off")
        tap(e, 376, 126)                         # Bluetooth switch
        if not wait_log(e, "settings: bt: on", 90):
            bad("settings: Bluetooth did not come on")
        time.sleep(2)
        e.shot("02-bluetooth-on")
        tap(e, 284, 126)                         # Scan
        if not wait_log(e, "settings: bt: scan done (1 found)", 40):
            bad("settings: Scan did not find NanoPhones")
        time.sleep(2)
        e.shot("03-scan-found")
        tap(e, 200, 161)                         # the NanoPhones row: Pair
        if not wait_log(e, "settings: bt: paired and connected: " + PEER, 60):
            bad("settings: pairing from the row did not connect")
        time.sleep(3)
        e.shot("04-connected")
        st = val(e, "bt status")
        if st == "bt: on, playing to NanoPhones":
            say("settings: switch on, Scan found NanoPhones, a tap paired and connected; " + st)
        else:
            bad("settings: status %r" % st)
        e.button("h")
        e.wait("launcher: back from Settings", 15)

    keys = val(e, "ls /var/lib/bluetooth/*/%s/info 2>/dev/null | wc -l" % PEER)
    fs = val(e, "stat -f -c %T /var/lib/bluetooth")
    ro = val(e, "grep ' /mnt/ipod ' /proc/mounts | grep -c ' ro,'")
    if keys == "1" and fs in ("ramfs", "tmpfs") and ro == "1":
        say("keys: pairing in /var/lib/bluetooth on %s (RAM); iPod files still read-only" % fs)
    else:
        bad("keys: info files %r, filesystem %r, /mnt/ipod read-only %r" % (keys, fs, ro))

    # sound: default level, vol 0 (-20 dB), and with the wired ceiling raised
    e.run("play -t 1000 3")
    e.run("vol 0 >/dev/null; play -t 1500 3")
    md = "/sys/module/nano7_audio/parameters/max_db"
    raised = val(e, "(echo 0 > %s) 2>/dev/null && vol 0 >/dev/null && cat %s; true" % (md, md))
    e.run("play -t 2000 3")
    e.run("(echo -20 > %s) 2>/dev/null; vol -36 >/dev/null" % md)
    time.sleep(2)
    a = sbc_pcm(SBC)
    s1, p1 = tone(a, 1000)
    s2, p2 = tone(a, 1500)
    s3, p3 = tone(a, 2000)
    say("sound: 1000 Hz %.1f s %.1f dBFS, 1500 Hz %.1f s %.1f dBFS, 2000 Hz %.1f s %.1f dBFS"
        " (tone -12 dBFS; %s)" % (s1, dbfs(p1), s2, dbfs(p2), s3, dbfs(p3),
                                 "wired ceiling raised to 0 dB" if raised == "0" else
                                 "the wired ceiling cannot be raised while running"))
    if s1 >= 1.5 and abs(dbfs(p1) + 48) < 1.5 and s2 >= 1.5 and abs(dbfs(p2) + 32) < 1.5 and \
            (raised != "0" or (s3 >= 1.5 and abs(dbfs(p3) + 32) < 1.5)):
        say("sound: tones reach the headphones at the wired volume, never above -20 dB")
    else:
        bad("sound: levels or lengths wrong")

    # wired again after disconnecting
    n0 = len(captured())
    e.run("bt disconnect")
    e.run("play -t 700 2")
    a = captured()[n0:]
    w_secs = g["tone_run"](a, 700)[0] if len(a) else 0
    if w_secs >= 1.5 and val(e, "bt status") == "bt: on, no headphones connected":
        say("wired: after 'bt disconnect' the tone plays on the wired output (%.1f s)" % w_secs)
    else:
        bad("wired: %.1f s of 700 Hz on the wired output" % w_secs)

    # off
    e.run("bt off")
    st = val(e, "cat " + STATS)
    procs = val(e, "pidof bluetoothd bluealsa dbus-daemon btpcm | wc -w")
    hci = val(e, "ls /sys/class/bluetooth | wc -l")
    progs = val(e, "ls /tmp/bt/bin 2>/dev/null | wc -l")
    if st.startswith("powered 0 open 0") and procs == "0" and hci == "0" and progs == "0" \
            and has(e, "chip held in reset"):
        say("off: chip held in reset, no daemons, no hci0, unpacked programs deleted")
    else:
        bad("off: stats %r processes %r hci %r programs %r" % (st, procs, hci, progs))

    # firmware
    if not fw_ok:
        say("firmware: not run (no mkfs.hfsplus here)")
    else:
        out = e.run("bt on; bt off")
        none_msg = any("no iOS image with the chip patch" in l for l in out)
        e.run("mkdir -p /tmp/iostest /tmp/hm && cp '/mnt/ipod/iOS/iOS 0.0 test.img' /tmp/iostest/iOS-test.img"
              # a writable loop mount fails while mount itself holds the loop
              # device open for writing (newer kernels), so attach it first
              " && L=$(losetup -f) && losetup $L /tmp/iostest/iOS-test.img"
              " && mount -t hfsplus $L /tmp/hm"
              " && mkdir -p /tmp/hm/usr/share/firmware/bluetooth"
              " && cp /mnt/ipod/Test/standin.hcd /tmp/hm/usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd"
              " && umount /tmp/hm && losetup -d $L")
        mark = len(e.all())
        out = e.run("BT_IOS_DIR=/tmp/iostest bt on")
        launched = wait_log(e, "patchram: %d Write_RAM records, %d bytes, launched" % (n_rec, n_bytes), 10)
        used = any("chip patch: iOS-test.img (read-only)" in l for l in out)
        after = val(e, "grep -c /tmp/btfw/ios /proc/mounts; ls /tmp/btfw/brcm | wc -l")
        loaded = any("BCM: firmware Patch file not found" in l for l in e.all()[mark:])
        on = val(e, "bt status")
        e.run("bt off")
        if none_msg and used and launched and not loaded and after == "0" and on.startswith("bt: on"):
            say("firmware: no patch in a plain image is reported; the stand-in patch in a test image"
                " is sent (%d records) and launched, image released afterwards" % n_rec)
        else:
            bad("firmware: none %s used %s launched %s not-found %s after %r status %r"
                % (none_msg, used, launched, loaded, after, on))
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")

# ---------------- Rockbox ----------------
if RB:
    def wav(path, hz, secs, rate=44100):
        t = np.arange(int(secs * rate)) / rate
        v = (0.25 * 32767 * np.sin(2 * np.pi * hz * t)).astype("<i2")
        with wave.open(path, "wb") as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
            w.writeframes(np.repeat(v[:, None], 2, axis=1).tobytes())

    wav(os.path.join(src, "t.wav"), 440, 6)
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", os.path.join(src, "t.wav"),
                    "-codec:a", "libmp3lame", "-b:a", "128k", os.path.join(src, "A440.mp3")], check=True)
    open(os.path.join(src, "rockbox-bluetooth.txt"), "w").write(PEER + "\n")
    rd = os.path.join(W, "rbvol")
    rstore = make_volume(rd, ["--add", os.path.join(src, "A440.mp3") + "=Music/A440.mp3",
                              "--add", os.path.join(src, "rockbox-bluetooth.txt") + "=iOS/rockbox-bluetooth.txt"],
                         mb=64)
    rsha = hashlib.sha256(open(rstore, "rb").read()).hexdigest()
    RSBC = os.path.join(W, "rb-a2dp.sbc")
    RCAP = os.path.join(W, "rb-audio.wav")
    B = RB
    g = emu_class(rstore, rd, RCAP, RSBC)
    e = g["Emu"]()
    try:
        ok = wait_log(e, "bt: paired and connected: " + PEER, 120)
        time.sleep(8)
        listing = e.run("cd /mnt/ipod && find . -maxdepth 1 -mindepth 1 -type d | sort && cd /")
        dirs = sorted([l.strip()[2:] for l in listing if l.strip().startswith("./")], key=str.lower)
        e.button("spc")                          # Files
        time.sleep(1.5)
        e.button("spc")                          # iPod
        time.sleep(1.5)
        for _ in range(dirs.index("Music") if "Music" in dirs else 0):
            e.button("down", hold=0.1)
        e.button("spc")                          # Music
        time.sleep(1.5)
        e.button("spc")                          # A440.mp3
        time.sleep(10)
        e.shot("05-rockbox-playing")
        e.button("spc")                          # pause
        time.sleep(2)
        a = sbc_pcm(RSBC)
        s, p = tone(a, 440)
        wired = g["captured"]()
        ws = g["tone_run"](wired, 440)[0] if len(wired) else 0
        if ok and s >= 4 and dbfs(p) <= -31 and ws < 0.5:
            say("rockbox: paired before start; A440 reached the headphones (%.1f s, %.1f dBFS),"
                " not the wired output" % (s, dbfs(p)))
        else:
            bad("rockbox: connected %s, headphones %.1f s %.1f dBFS, wired %.1f s" % (ok, s, dbfs(p), ws))
    finally:
        e.stop()
    if hashlib.sha256(open(rstore, "rb").read()).hexdigest() != rsha:
        bad("rockbox flash: the flash file changed")
    else:
        say("rockbox flash: unchanged")

print("bluetooth NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
