#!/usr/bin/env python3
"""NanoEmu test of the Chat tile (initramfs/llm.c, the Tiny LLM in Linux).

The model files are not in this repository. MODELS is a folder with the kit's
tllm42M.bin and tllm15M.bin (Tiny LLM format, from the MIT-licensed
karpathy/tinyllamas weights); the test makes tllm42M-4bit.bin from
tllm42M.bin with tools/emb4.py, as the kit instructions do, and puts all
three in Apps/Data/TinyLLM on a test flash volume. Then it boots Linux once:
  list:     "llm -l": the 42M model (int8) does not fit the low-memory
            rule, the 42M with the 4-bit table and the 15M do
  too big:  "llm -m tllm42M.bin" says "not enough memory" and loads nothing
  chat:     the Chat tile starts on Tiny 2.1; "story model" then picks the
            42M (4-bit table); a beginning typed on the on-screen keyboard,
            Play: the answer streams, then the tokens/s line; Home goes back
  again:    the Chat tile a second time still loaded the 42M (4-bit table)
  low mem:  with 40 MB held in a RAM disk, the Chat tile still opens Tiny 2.1
            (story models do not fit); "story model" then uses the built-in
            260K model; Home goes back
  flash:    the flash file is unchanged
With --speed it instead boots NanoEmu with -icount shift=0 (one guest
instruction per nanosecond of guest time), so the tokens/s that llm prints
give the instructions per token of each model with each engine (plain,
vfp, neon; same seed, whose state checksums must match), for the device
estimate.
Usage: tests/chat_emu.py BUNDLE QEMU WORKDIR MODELS [--speed]
WORKDIR/shots has the screenshots.
"""
import hashlib, os, shutil, subprocess, sys, time
import numpy as np

B, Q, W, M = (os.path.abspath(a) for a in sys.argv[1:5])
SPEED = "--speed" in sys.argv[5:]
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []
DIR = "/mnt/ipod/Apps/Data/TinyLLM/"


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


for f in ("tllm42M.bin", "tllm15M.bin"):
    if not os.path.exists(os.path.join(M, f)):
        raise SystemExit("%s: no %s (the kit's Tiny LLM models)" % (M, f))
q4 = os.path.join(W, "tllm42M-4bit.bin")
subprocess.run([sys.executable, os.path.join(T, "..", "tools", "emb4.py"),
                os.path.join(M, "tllm42M.bin"), q4], check=True, stdout=subprocess.DEVNULL)

d = os.path.join(W, "vol")
adds = []
for src in (os.path.join(M, "tllm42M.bin"), q4, os.path.join(M, "tllm15M.bin")):
    adds += ["--add", src + "=Apps/Data/TinyLLM/" + os.path.basename(src)]
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "160"] + adds,
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
os.unlink(q4)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

# the emulator helpers of the sound test
code = open(os.path.join(T, "sound_emu.py")).read()
code = code[:code.index("e = Emu()")]
code = code[code.index("class Emu:"):]
if SPEED:
    code = code.replace('"-display", "none"', '"-icount", "shift=0,sleep=off", "-display", "none"')
g = dict(os=os, json=__import__("json"), socket=__import__("socket"), subprocess=subprocess,
         time=time, np=np, Q=Q, B=B, W=W, CAP=os.path.join(W, "audio.wav"), store=store, d=d,
         say=say, bad=bad)
exec(compile(code, "sound_emu.py", "exec"), g)
Emu = g["Emu"]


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


# term's letter keyboard (initramfs/term.c): 4 rows of 34 px from y 104,
# keys in twentieths of the 432 px width
ROWS = [[(c, 2) for c in "qwertyuiop"], [(c, 2) for c in "asdfghjkl-"],
        [("shift", 3)] + [(c, 2) for c in "zxcvbnm"] + [("del", 3)],
        [("123", 3), ("ctrl", 3), (" ", 4), (".", 2), ("/", 2), ("enter", 4), ("back", 2)]]
KEYS = {}
for r, row in enumerate(ROWS):
    u = 0
    for k, w in row:
        KEYS[k] = ((u * 432 // 20 + (u + w) * 432 // 20) // 2, 104 + r * 34 + 17)
        u += w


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


def rate_lines(e):
    return [l for l in e.lines() if "tokens/s; first word after" in l]


CHAT = (357, 100)


def speed():
    """each model with each engine the CPU has, same seed: the instructions
    per token, and the state checksums, which must be the same"""
    e = Emu()
    res = {}
    try:
        e.wait("launcher: ready", 60)
        for name in ("tllm42M-4bit.bin", "tllm15M.bin"):
            for eng in ("plain", "vfp", "neon"):
                out = e.run("{ llm -m %s%s -e %s -s 7 -k -p 'Once upon a time, a little fox' | "
                            "grep -E 'tokens/s|^llm:'; }" % (DIR, name, eng), 1500)
                r = [l for l in out if "tokens/s;" in l]
                k = [l.split()[2] for l in out if l.startswith("llm: check ")]
                if not r or not k:
                    bad("speed: no answer from %s with %s: %s" % (name, eng, out))
                    continue
                n = int(r[0].split("[")[1].split()[0])
                tps = float(r[0].split(",")[1].split()[0])
                res[(name, eng)] = (1e3 / tps, k[0])
                say("speed: %s, %s: %d tokens, %.2f tokens/s of guest time = %.0f million instructions "
                    "per token, check %s" % (name, eng, n, tps, 1e3 / tps, k[0]))
            ks = {res[(name, x)][1] for x in ("plain", "vfp", "neon") if (name, x) in res}
            if len(ks) == 1:
                say("speed: %s: the three engines give the same state checksum" % name)
            else:
                bad("speed: %s: checksums differ: %s" % (name, ks))
    finally:
        e.stop()
    print("chat NanoEmu speed run: " + ("FAIL" if fails else "PASS"))
    sys.exit(1 if fails else 0)


if SPEED:
    speed()

e = Emu()
try:
    if e.wait("launcher: ready", 60):
        time.sleep(1)
        e.shot("01-home")
        say("home: home screen up with the Chat tile")
    else:
        bad("home: no 'launcher: ready'")

    # list
    out = e.run("llm -l")
    say(" | ".join(l.strip() for l in out))
    l42 = [l for l in out if l.strip().startswith("42M ") and "tllm42M.bin" in l]
    l4b = [l for l in out if "tllm42M-4bit.bin" in l]
    l15 = [l for l in out if "tllm15M.bin" in l]
    if l42 and l42[0].endswith("does not fit") and l4b and "(4-bit table)" in l4b[0] and \
            l4b[0].endswith(": fits") and l15 and l15[0].endswith(": fits"):
        say("list: 42M int8 does not fit, 42M (4-bit table) and 15M fit")
    else:
        bad("list: %s" % out)

    # too big, asked for by name
    out = e.run("llm -m %stllm42M.bin -p hi" % DIR)
    if any("llm: not enough memory for" in l for l in out) and not any("tokens/s" in l for l in out):
        say("too big: " + [l for l in out if "not enough memory" in l][0].strip())
    else:
        bad("too big: %s" % out)

    def chat(tag, text, first_shot):
        n_rates = len(rate_lines(e))
        n_ready = count(e, "llm: ready")
        tap(e, *CHAT)
        if not e.wait("launcher: Chat", 10) or not wait_n(e, "llm: ready", n_ready + 1, 120):
            bad("%s: llm did not get ready" % tag)
            return None
        time.sleep(1)
        e.shot(first_shot)
        type_text(e, "story model")
        e.button("spc")
        if not e.wait("Story models", 30):
            bad("%s: 'story model' did not switch" % tag)
            return None
        type_text(e, text)
        e.shot(first_shot + "-typed")
        e.button("spc")                         # Play = Enter
        time.sleep(4)
        e.shot(first_shot + "-writing")
        if not wait_n(e, "tokens/s; first word after", n_rates + 1, 240):
            bad("%s: no tokens/s line" % tag)
            return None
        time.sleep(1)
        e.shot(first_shot + "-done")
        return rate_lines(e)[n_rates].strip()

    def home(tag):
        n_back = count(e, "launcher: back from Chat")
        e.button("h")
        if wait_n(e, "launcher: back from Chat", n_back + 1, 20):
            say("%s: Home goes back to the home screen" % tag)
        else:
            bad("%s: Home did not come back" % tag)
        time.sleep(1)

    # chat with the biggest model that fits
    r = chat("chat", "the cat", "02-chat")
    used = [l for l in e.lines() if l.startswith("llm: Tiny LLM")]
    if r and used and "42M (4-bit table)" in used[-1]:
        say("chat: " + used[-1].strip())
        say("chat: " + r)
        lines = e.lines()
        i = max(k for k, l in enumerate(lines) if l.startswith("llm: Tiny LLM"))
        ans = " ".join(lines[i:]).split("the cat", 1)[-1]
        if len(ans.split()) > 10:
            say("chat: answer streamed (%d words before the tokens/s line)" % len(ans.split("[")[0].split()))
        else:
            bad("chat: answer too short: %r" % ans[:200])
    else:
        bad("chat: %s / %s" % (r, used))
    home("chat")

    # again: the memory came back
    n_ready = count(e, "llm: ready")
    tap(e, *CHAT)
    if wait_n(e, "llm: ready", n_ready + 1, 120):
        used = [l for l in e.lines() if l.startswith("llm: Tiny LLM")]
        if "42M (4-bit table)" in used[-1]:
            say("again: " + used[-1].strip())
        else:
            bad("again: %s" % used[-1])
    else:
        bad("again: llm did not get ready")
    home("again")

    # low memory: hold 40 MB in a RAM disk
    out = e.run("mkdir -p /tmp/ballast && mount -t tmpfs -o size=41m ballast /tmp/ballast && "
                "dd if=/dev/zero of=/tmp/ballast/x bs=1M count=40 2>/dev/null; { llm -l | head -n 1; }")
    say("low mem: " + " ".join(l.strip() for l in out))
    n_page = count(e, "llm: not enough memory")
    n_ready = count(e, "llm: ready")
    tap(e, *CHAT)
    if wait_n(e, "llm: not enough memory", n_page + 1, 60) and wait_n(e, "llm: ready", n_ready + 1, 60):
        time.sleep(1.5)
        e.shot("05-low-memory-tiny21")
        page = [l for l in e.lines() if l.startswith("llm: not enough memory")][-1].strip()
        say("low mem: " + page)
        if "tllm15M.bin" not in page:
            bad("low mem: should name the smallest story model (15M)")
        if not any("story models do not fit; Tiny 2.1 still runs" in l for l in e.lines()) and            not any("Tiny 2.1 ready" in l for l in e.lines()):
            bad("low mem: Tiny 2.1 should still open")
        n_rates = len(rate_lines(e))
        type_text(e, "story model")
        e.button("spc")
        ok = e.wait("llm: using the built-in model", 30) or e.wait("Story models", 5)
        used = [l for l in e.lines() if l.startswith("llm: Tiny LLM")]
        if ok and used and "/usr/share/tinyllm/model.bin" in used[-1]:
            time.sleep(1)
            type_text(e, "a dog")
            e.button("spc")
            if wait_n(e, "tokens/s; first word after", n_rates + 1, 120):
                time.sleep(1)
                e.shot("06-built-in-model")
                say("low mem: 'story model' uses the built-in model: " + rate_lines(e)[n_rates].strip())
            else:
                bad("low mem: no answer from the built-in model")
        else:
            bad("low mem: 'story model' did not start the built-in model: %s" % used[-1:])
        home("low mem")
    else:
        bad("low mem: no 'not enough memory' / Tiny 2.1 ready")
    e.run("umount /tmp/ballast")
    e.shot("07-home-after-chat")
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
print("chat NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
