#!/usr/bin/env python3
"""Host test of the screenshot path over the USB serial port, without an
iPod (NanoEmu has no USB controller): a pseudo terminal stands in for the
iPod's /dev/cu.usbmodem port, and the iPod side is the real
initramfs/nano-shot run by this machine's sh on a made-up framebuffer and
sysfs (its dd and base64 instead of busybox's). Checks that
tools/nano-shot.sh sends "shot", skips the log lines around the picture,
and writes a PNG with exactly the framebuffer's pixels: RGB565 (Android)
and a8r8g8b8 with --sideways (Chat, Linux tile), a panned buffer, a
missing modes file; and that it gives up with a message when nothing
comes. Under dash and bash in POSIX mode where installed (the Mac's sh is
bash).
Usage: tests/nano_shot_test.py WORKDIR
"""
import glob, os, pty, random, shutil, subprocess, sys, threading, time, zlib

W = os.path.abspath(sys.argv[1])
T = os.path.dirname(os.path.abspath(__file__))
L = os.path.dirname(T)
HOST = os.path.join(L, "tools", "nano-shot.sh")
DEV = os.path.join(L, "initramfs", "nano-shot")
fails = 0


def check(ok, what):
    global fails
    print("%s %s" % ("ok  " if ok else "FAIL", what), flush=True)
    fails += 0 if ok else 1


def read_png(path):
    b = open(path, "rb").read()
    assert b[:8] == b"\x89PNG\r\n\x1a\n"
    i, idat, w, h = 8, b"", 0, 0
    while i < len(b):
        n = int.from_bytes(b[i:i + 4], "big"); t = b[i + 4:i + 8]; d = b[i + 8:i + 8 + n]
        if t == b"IHDR":
            w, h = int.from_bytes(d[:4], "big"), int.from_bytes(d[4:8], "big")
            assert d[8:10] == b"\x08\x02"
        elif t == b"IDAT":
            idat += d
        i += 12 + n
    raw = zlib.decompress(idat)
    rows = []
    for y in range(h):
        r = raw[y * (3 * w + 1):(y + 1) * (3 * w + 1)]
        assert r[0] == 0
        rows.append([tuple(r[1 + 3 * x:4 + 3 * x]) for x in range(w)])
    return w, h, rows


def fake_ipod(case, w, h, bpp, stride, vh, pan, modes):
    """a made-up /dev and /sys for initramfs/nano-shot; returns (dir, fb bytes)"""
    d = os.path.join(W, case)
    shutil.rmtree(d, ignore_errors=True)
    s = os.path.join(d, "sys", "class", "graphics", "fb0")
    os.makedirs(s)
    os.makedirs(os.path.join(d, "dev"))
    rnd = random.Random(case)
    fb = bytes(rnd.randrange(256) for _ in range(stride * vh))
    open(os.path.join(d, "dev", "fb0"), "wb").write(fb)
    for k, v in (("bits_per_pixel", bpp), ("stride", stride), ("virtual_size", "%d,%d" % (w, vh)), ("pan", "0,%d" % pan)):
        open(os.path.join(s, k), "w").write("%s\n" % v)
    if modes:
        open(os.path.join(s, "modes"), "w").write("U:%dx%dp-0\n" % (w, h))
    return d, fb


def expected(fb, w, h, bpp, stride, pan, sideways):
    rows = []
    for y in range(pan, pan + h):
        line = fb[y * stride:y * stride + w * bpp // 8]
        if bpp == 16:
            px = []
            for i in range(0, len(line), 2):
                v = line[i] | line[i + 1] << 8
                px.append(((v >> 11 & 31) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31))
        else:
            px = [(line[i + 2], line[i + 1], line[i]) for i in range(0, len(line), 4)]
        rows.append(px)
    if sideways:
        rows = [[rows[y][x] for y in range(h)] for x in range(w - 1, -1, -1)]
    return rows


def run(sh, case, w, h, bpp, stride, vh=None, pan=0, modes=True, sideways=False, answer=True):
    vh = vh or h
    d, fb = fake_ipod(case, w, h, bpp, stride, vh, pan, modes)
    home = os.path.join(W, case + "-home")
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(home)
    m, s = pty.openpty()
    got = []

    def ipod():
        buf = b""
        end = time.time() + 20
        while time.time() < end and b"shot" not in buf:
            try:
                buf += os.read(m, 1024)
            except OSError:
                return
        got.append(buf)
        if not answer:
            return
        os.write(m, b"[   12.000000] a log line before\r\n")
        pic = subprocess.run(["sh", DEV, os.path.join(d, "dev"), os.path.join(d, "sys")], capture_output=True).stdout
        os.write(m, pic.replace(b"\n", b"\r\n"))
        os.write(m, b"[    0.000000] Booting Linux (the log again)\r\n")

    th = threading.Thread(target=ipod, daemon=True)
    th.start()
    args = sh + [HOST, os.ttyname(s)] + (["--sideways"] if sideways else [])
    p = subprocess.run(args, env=dict(os.environ, HOME=home), capture_output=True, timeout=90)
    th.join(5)
    os.close(m); os.close(s)
    out = p.stdout.decode() + p.stderr.decode()
    pngs = glob.glob(os.path.join(home, "nano7-tests", "shots", "ipod-*.png"))
    tag = "%s %s:" % (sh[0], case)
    check(bool(got) and b"shot" in got[0], tag + " sends the word shot")
    if not answer:
        check(p.returncode != 0 and "no screenshot came back" in out and not pngs, tag + " nothing back: says so, no file")
        return
    check(p.returncode == 0 and len(pngs) == 1 and "Saved: " in out, tag + " saves one PNG (%s)" % out.strip().splitlines()[-1][:80])
    if pngs:
        pw, ph, rows = read_png(pngs[0])
        want = expected(fb, w, h, bpp, stride, pan, sideways)
        check((pw, ph) == ((h, w) if sideways else (w, h)) and rows == want, tag + " the PNG has the framebuffer's pixels (%dx%d)" % (pw, ph))


for sh in (["dash"], ["bash", "--posix"]):
    if not shutil.which(sh[0]):
        print("  %s: not installed, skipped" % sh[0])
        continue
    run(sh, "android-rgb565", 24, 43, 16, 48)
    run(sh, "chat-argb-sideways", 24, 43, 32, 96, sideways=True)
    run(sh, "panned", 16, 10, 32, 64, vh=20, pan=10)
    run(sh, "no-modes", 16, 10, 32, 64, modes=False)
    run(sh, "padded-stride", 10, 6, 16, 32)
    run(sh, "no-answer", 8, 8, 16, 16, answer=False)
print("%d failed" % fails)
sys.exit(1 if fails else 0)
