#!/usr/bin/env python3
"""NanoEmu test of Chat's story models at the iPod's memory (llm.c SPARE_KB).

On the iPod (1 Dec) llm reported 41.4 to 42.6 MB available with the 62 MB
Linux, and the 42M (4-bit table) model needs 37.6 MB. NanoEmu gives that
Linux about 3 MB more, so this test first fills /tmp (RAM) until llm sees
TARGET_KB (default 42,394 KB = 41.4 MB, the iPod's lowest reading), then:
  list:   llm -l lists the 42M (4-bit table) as fitting under the 3 MB rule
  run:    two 200-word stories in a row: the first picks that model by
          itself, the second (about 1.3 MB less free after the first, as
          measured) may pick the all-4-bit file; both finish; no out-of-memory kill in dmesg; the home screen (launcher)
          is still running
  low:    with /tmp filled to 1 MB less than that model needs plus 3 MB,
          llm skips it and picks the 42M (all 4-bit) file instead, and the
          story finishes
With --no-fill the volume and the bundle are used as they are (58 MB level:
the all-4-bit file is picked, the 4-bit table one is skipped).
Usage: tests/chat_mem_emu.py BUNDLE QEMU WORKDIR MODELS [--no-fill] [TARGET_KB]
"""
import hashlib, json, os, re, socket, subprocess, sys, time
import numpy as np

B, Q, W, M = (os.path.abspath(a) for a in sys.argv[1:5])
rest = sys.argv[5:]
FILL = "--no-fill" not in rest
nums = [int(a) for a in rest if a.isdigit()]
TARGET = nums[0] if nums else 42394
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(W, exist_ok=True)
fails = []


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


d = os.path.join(W, "vol")
if not os.path.exists(os.path.join(d, "store.bin")):
    adds = []
    for f in ("tllm42M-4bit.bin", "tllm42M-q4.bin"):
        adds += ["--add", os.path.join(M, f) + "=Apps/Data/TinyLLM/" + f]
    subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "112"] + adds,
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    img = os.path.join(d, "volume.img")
    if os.path.exists(img):
        os.unlink(img)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

code = open(os.path.join(T, "sound_emu.py")).read()
code = code[:code.index("e = Emu()")]
code = code[code.index("class Emu:"):]
g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q, B=B, W=W,
         CAP=os.path.join(W, "audio.wav"), store=store, d=d, say=say, bad=bad)
exec(compile(code, "sound_emu.py", "exec"), g)
e = g["Emu"]()


def listing():
    out = e.run("llm -l", 300)
    av = [int(re.search(r"memory available: (\d+) KB", l).group(1)) for l in out if "memory available:" in l]
    return (av[0] if av else 0), out


def story(tag, want):
    # short commands only: a long line wraps on the serial console and the
    # wrapped end marker would be taken as the end
    e.run("cd /tmp; P='Once upon a time'", 20)
    e.run("llm -T stories -s 7 -n 200 -p \"$P\" >s.txt 2>&1", 1500)
    out = e.run("tail -4 s.txt", 20)
    used = [l for l in e.run("grep -e 'Tiny LLM' -e skipping s.txt", 20) if "llm:" in l]
    for l in used[:-1]:
        say("%s: %s" % (tag, l.strip()))
    oom = e.run("dmesg | grep -i -e oom -e 'out of mem' | tail -3", 20)
    alive = [l for l in e.run("pidof launcher", 20) if l.strip()]
    ok = used and any(w in used[-1] for w in want.split("|")) and not oom and alive and any(l.strip() for l in out)
    if ok:
        say("%s: %s; story ends: %r; no out-of-memory line in dmesg; launcher running" %
            (tag, used[-1].strip(), out[-1].strip()[-70:]))
    else:
        bad("%s: used=%s oom=%s launcher=%s out=%s" % (tag, used[-1:] if used else None, oom, alive, out[-6:]))


try:
    if not e.wait("launcher: ready", 90):
        bad("no launcher")
        raise SystemExit
    time.sleep(2)
    a0, out = listing()
    say("before: llm sees %d KB" % a0)
    if FILL:
        fill = a0 - TARGET
        if fill > 0:
            e.run("dd if=/dev/zero of=/tmp/f1 bs=1k count=%d 2>/dev/null" % fill, 120)
        a1, out = listing()
        line = [l for l in out if "4-bit table" in l]
        say("filled /tmp: llm sees %d KB (the iPod showed 42,394 to 43,622 KB)" % a1)
        if abs(a1 - TARGET) > 600:
            bad("fill: %d KB, wanted %d" % (a1, TARGET))
        if line and line[0].rstrip().endswith("fits"):
            say("list: " + line[0].strip())
        else:
            bad("list: %s" % out)
        story("run 1", "4-bit table")
        story("run 2", "4-bit table|tllm42M-q4.bin")   # the second start has about 1.3 MB less (measured)
        # 1 MB short of the 4-bit table model: the all-4-bit file instead
        need = [int(re.search(r"= (\d+) KB", l).group(1)) for l in out if "4-bit table" in l][0]
        a2, _ = listing()
        more = a2 - (need + 3 * 1024 - 1024)
        if more > 0:
            e.run("dd if=/dev/zero of=/tmp/f2 bs=1k count=%d 2>/dev/null" % more, 120)
        a3, out = listing()
        say("low: llm sees %d KB" % a3)
        story("low", "tllm42M-q4.bin")
    else:
        line = [l for l in out if "TinyLLM" in l]
        for l in line:
            say("list: " + l.strip())
        story("run", "tllm42M-q4.bin" if a0 < 38544 + 3072 else "4-bit table")
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before:
    say("flash: unchanged")
else:
    bad("flash: the flash file changed")
print("chat-mem NanoEmu test: " + ("PASS" if not fails else "FAIL (%d)" % len(fails)), flush=True)
sys.exit(1 if fails else 0)
