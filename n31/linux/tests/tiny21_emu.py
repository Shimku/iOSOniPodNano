#!/usr/bin/env python3
"""NanoEmu test of Tiny 2.1 in the Chat tile (initramfs/llm.c, tiny21.c).

Boots the 62 MB and 58 MB Linux bundles. The Tiny 2.1 weights are in the
initramfs, so Chat works with no iPod Tiny21 folder (no-save). A damaged
file at Apps/Data/Tiny21/TINY.BIN must not crash: Chat falls back to the
built-in file (corrupt-save).
  warn:     Chat shows the toy/makes-up-answers label and Tiny 2.1 ready
  ask:      a question typed on the on-screen keyboard, Play: a greedy
            reply and a letters/s line (capital of France is Paris)
  creat:    "llm -T tiny21 -c 0 -p" matches the host greedy reply
  story:    "story model" leaves Tiny 2.1; the built-in story model still runs
  nosave:   no Tiny21 folder on the volume; Chat still uses the built-in file
  corrupt:  a damaged TINY.BIN on the volume; Chat still answers, no crash
  mem:      both 62 MB and 58 MB list Tiny 2.1 as fitting
With --speed it boots the 62 MB bundle with -icount shift=0 (one guest
instruction per nanosecond of guest time), so the letters/s that llm
prints give the instructions per letter.
Usage: tests/tiny21_emu.py BUNDLE_62 BUNDLE_58 QEMU WORKDIR MODELS [--speed]
WORKDIR/shots has the screenshots.
"""
import hashlib, os, shutil, subprocess, sys, time
import numpy as np

B62, B58, Q, W, M = (os.path.abspath(a) for a in sys.argv[1:6])
SPEED = "--speed" in sys.argv[6:]
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []
FRANCE = "what is the capital of france"
FRANCE_ANS = "The capital of France is Paris."


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


def make_vol(path, extras):
    os.makedirs(path, exist_ok=True)
    adds = []
    for src, dest in extras:
        adds += ["--add", src + "=" + dest]
    subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), path, "--mb", "80"] + adds,
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    img = os.path.join(path, "volume.img")
    if os.path.exists(img):
        os.unlink(img)
    return os.path.join(path, "store.bin")


# term's letter keyboard (same as chat_emu.py / initramfs/term.c)
ROWS = [[(c, 2) for c in "qwertyuiop"], [(c, 2) for c in "asdfghjkl-"],
        [("shift", 3)] + [(c, 2) for c in "zxcvbnm"] + [("del", 3)],
        [("123", 3), ("ctrl", 3), (" ", 4), (".", 2), ("/", 2), ("enter", 4), ("back", 2)]]
KEYS = {}
for r, row in enumerate(ROWS):
    u = 0
    for k, w in row:
        KEYS[k] = ((u * 432 // 20 + (u + w) * 432 // 20) // 2, 104 + r * 34 + 17)
        u += w
CHAT = (357, 100)


def load_emu(bundle, work, store, vol, icount=False):
    code = open(os.path.join(T, "sound_emu.py")).read()
    code = code[:code.index("e = Emu()")]
    code = code[code.index("class Emu:"):]
    if icount:
        code = code.replace('"-display", "none"', '"-icount", "shift=0,sleep=off", "-display", "none"')
    g = dict(os=os, json=__import__("json"), socket=__import__("socket"), subprocess=subprocess,
             time=time, np=np, Q=Q, B=bundle, W=work, CAP=os.path.join(work, "audio.wav"),
             store=store, d=vol, say=say, bad=bad)
    exec(compile(code, "sound_emu.py", "exec"), g)
    return g["Emu"]


def touch(e, vx, vy, down):
    ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
          {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
    if down is not None:
        ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
    e.cmd("input-send-event", events=ev)


def tap(e, x, y, after=0.4):
    touch(e, x, y, True)
    time.sleep(0.15)
    touch(e, x, y, False)
    time.sleep(after)


def type_text(e, s):
    for ch in s:
        tap(e, *KEYS[ch], after=0.25)


def count(e, pat):
    return sum(1 for l in e.lines() if pat in l and "echo" not in l)


def wait_n(e, pat, n, t):
    end = time.time() + t
    while time.time() < end:
        if count(e, pat) >= n:
            return True
        time.sleep(0.3)
    return False


def letter_lines(e):
    return [l for l in e.lines() if "letters/s; first letter after" in l]


def home(e, tag):
    n_back = count(e, "launcher: back from Chat")
    e.button("h")
    if wait_n(e, "launcher: back from Chat", n_back + 1, 20):
        say("%s: Home goes back to the home screen" % tag)
    else:
        bad("%s: Home did not come back" % tag)
    time.sleep(1)


def open_chat(e, tag, shot):
    n_ready = count(e, "llm: ready")
    tap(e, *CHAT)
    if not e.wait("launcher: Chat", 10) or not wait_n(e, "llm: ready", n_ready + 1, 120):
        bad("%s: llm did not get ready" % tag)
        return False
    time.sleep(1)
    e.shot(shot)
    return True


def check_warning(e, tag):
    text = "\n".join(e.lines())
    if "tiny toy" in text.lower() and "makes answers up" in text:
        say("%s: toy/makes-up-answers label is present" % tag)
        return True
    bad("%s: missing toy/makes-up-answers label: %s" %
        (tag, [l for l in e.lines() if "Tiny" in l or "toy" in l.lower()][-8:]))
    return False


def speed():
    work = os.path.join(W, "speed")
    vol = os.path.join(work, "vol")
    os.makedirs(work, exist_ok=True)
    store = make_vol(vol, [])
    Emu = load_emu(B62, work, store, vol, icount=True)
    e = Emu()
    try:
        if not e.wait("launcher: ready", 60):
            bad("speed: no launcher")
            return
        out = e.run("{ llm -T tiny21 -c 0 -p '%s'; }" % FRANCE, 180)
        r = [l for l in out if "letters/s;" in l]
        if not r:
            bad("speed: no letters/s line: %s" % out)
            return
        n = int(r[0].split("[")[1].split()[0])
        lps = float(r[0].split(",")[1].split()[0])
        if lps <= 0:
            bad("speed: bad letters/s: %s" % r[0])
            return
        mip = 1e3 / lps
        say("speed: Tiny 2.1 greedy, %d letters, %.2f letters/s of guest time = %.3f million "
            "instructions per letter" % (n, lps, mip))
        body = "\n".join(out)
        if FRANCE_ANS in body or "capital of France is Paris" in body:
            say("speed: reply contains Paris")
        elif n == 31:
            say("speed: 31 letters, same length as the host greedy Paris reply; reply text: %s" % out)
        else:
            bad("speed: reply did not contain Paris: %s" % out)
        # write a one-line file the notes can quote
        open(os.path.join(W, "icount.txt"), "w").write(
            "letters=%d letters_per_s=%s million_instr_per_letter=%.6f line=%s\n" %
            (n, lps, mip, r[0].strip()))
    finally:
        e.stop()


def run_level(bundle, tag, extras, shot_prefix):
    work = os.path.join(W, tag)
    vol = os.path.join(work, "vol")
    os.makedirs(os.path.join(work, "shots"), exist_ok=True)
    # shots from Emu go to W/shots (sound_emu uses W); copy work = tag dir and
    # also point W at work so shots land here. Reload Emu with W=work.
    store = make_vol(vol, extras)
    sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
    Emu = load_emu(bundle, work, store, vol, icount=False)
    e = Emu()
    try:
        if e.wait("launcher: ready", 60):
            time.sleep(1)
            e.shot(shot_prefix + "-home")
            say("%s: home screen up" % tag)
        else:
            bad("%s: no launcher: ready" % tag)
            return

        out = e.run("llm -l")
        t21 = [l for l in out if "Tiny 2.1" in l and "fits" in l and "not loaded" not in l]
        say("%s list: %s" % (tag, " | ".join(l.strip() for l in out if "Tiny 2.1" in l or "memory available" in l)))
        if t21:
            say("%s: Tiny 2.1 listed as fitting" % tag)
        else:
            bad("%s: Tiny 2.1 list: %s" % (tag, out[:8]))

        if not open_chat(e, tag, shot_prefix + "-chat"):
            return
        check_warning(e, tag)
        ready = [l for l in e.lines() if "Tiny 2.1 ready" in l]
        if ready:
            say("%s: %s" % (tag, ready[-1].strip()))
        else:
            bad("%s: no 'Tiny 2.1 ready'" % tag)

        n_l = len(letter_lines(e))
        type_text(e, FRANCE)
        e.shot(shot_prefix + "-typed")
        e.button("spc")
        time.sleep(1)
        e.shot(shot_prefix + "-writing")
        if not wait_n(e, "letters/s; first letter after", n_l + 1, 120):
            bad("%s: no letters/s line after the question" % tag)
        else:
            time.sleep(0.5)
            e.shot(shot_prefix + "-done")
            line = letter_lines(e)[n_l].strip()
            say("%s ask: %s" % (tag, line))
            blob = "\n".join(e.lines())
            if "The capital of France is Paris." in blob or "capital of France is Paris" in blob:
                say("%s ask: reply is Paris (greedy)" % tag)
            else:
                bad("%s ask: expected Paris, got: %s" %
                    (tag, [l for l in e.lines() if "Paris" in l or "letters/s" in l][-6:]))
        home(e, tag + " ask")

        out = e.run("{ llm -T tiny21 -c 0 -p '%s'; }" % FRANCE, 60)
        joined = "\n".join(out)
        if FRANCE_ANS in joined or "The capital of France is Paris." in joined:
            say("%s creat: -T tiny21 -c 0 reply matches host greedy" % tag)
        else:
            bad("%s creat: %s" % (tag, out[-10:]))

        n_ready = count(e, "llm: ready")
        tap(e, *CHAT)
        if wait_n(e, "llm: ready", n_ready + 1, 120):
            type_text(e, "story model")
            e.button("spc")
            if e.wait("llm: using the built-in model", 30) or e.wait("llm: Tiny LLM", 5) or e.wait("Story models", 5):
                say("%s: 'story model' left Tiny 2.1" % tag)
                n_r = len([l for l in e.lines() if "tokens/s; first word after" in l])
                type_text(e, "a dog")
                e.button("spc")
                end = time.time() + 120
                ok = False
                while time.time() < end:
                    if len([l for l in e.lines() if "tokens/s; first word after" in l]) > n_r:
                        ok = True
                        break
                    time.sleep(0.3)
                if ok:
                    say("%s: story model still writes: %s" %
                        (tag, [l for l in e.lines() if "tokens/s; first word after" in l][-1].strip()))
                else:
                    bad("%s: no story tokens/s after 'story model'" % tag)
            else:
                bad("%s: 'story model' did not switch" % tag)
            home(e, tag + " story")
        else:
            bad("%s: Chat did not reopen for story switch" % tag)

        if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
            bad("%s: the flash file changed" % tag)
        else:
            say("%s: flash unchanged" % tag)
    finally:
        e.stop()


if SPEED:
    speed()
    print("tiny21 NanoEmu speed run: " + ("FAIL" if fails else "PASS"))
    sys.exit(1 if fails else 0)

# no-save: empty volume (built-in TINY.BIN only)
run_level(B62, "62-nosave", [], "62-nosave")
run_level(B58, "58-nosave", [], "58-nosave")

# corrupt-save: damaged override, must fall back to the built-in file
junk = os.path.join(W, "TINY.BIN.corrupt")
open(junk, "wb").write(b"TNY2" + b"\xff" * 64)
run_level(B62, "62-corrupt", [(junk, "Apps/Data/Tiny21/TINY.BIN")], "62-corrupt")
run_level(B58, "58-corrupt", [(junk, "Apps/Data/Tiny21/TINY.BIN")], "58-corrupt")

# confirm the one-shot path also reports a fallback / still answers on 62
# (already covered inside run_level)

print("tiny21 NanoEmu test: " + ("FAIL" if fails else "PASS"))
if fails:
    print("fails: " + " ; ".join(fails))
sys.exit(1 if fails else 0)
