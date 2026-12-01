#!/usr/bin/env python3
"""NanoEmu test of the 110M Tiny LLM streamed from flash (initramfs/llm.c,
initramfs/tllm-q4stream.patch).

MODELS is a folder with tllm110M.bin (made by mkmodel.py --seq 256 from the
MIT-licensed karpathy/tinyllamas stories110M.bin), tllm42M.bin and
tllm15M.bin. The test makes tllm110M-q4.bin (every matrix in 4 bits,
tools/q4all.py), tllm110M-4bit.bin (4-bit table, int8 layers, emb4.py),
tllm42M-4bit.bin and tllm15M-q4.bin, and puts all but the int8 110M on a
test flash volume.

Bluetooth off (the larger memory level), one boot:
  list:    "llm -l": the 110M does not fit whole; streamed it fits, only by
           hand
  same:    the 15M model whole and streamed (layers kept or not, read-ahead
           thread, page cache reads) writes the same words; the 15M all
           4-bit model gives the same state checksums on every engine, and
           the same words whole and streamed
  stream:  the 110M (4-bit) streamed with every read printed (-v): the
           read pattern, MB per word and the flash driver's page reads per
           word; again with no layers kept; the 110M with int8 layers
  chat:    the Chat tile starts on Tiny 2.1; "story model" still picks the
           42M (4-bit table) by itself and
           offers the 110M; "big model" shows the speed warning and
           switches; an answer is written (stops after 60 words); "small
           model" goes back; "big model" again and Home in the middle of
           an answer: back to the home screen, all the memory free again
Bluetooth on with NanoEmu's headphones connected (the smaller memory
level), a second boot:
  bt:      "llm -l" and a streamed answer: fewer layers kept, still runs
Both boots: no writes reach the flash driver and the flash file is
unchanged.
With --speed it instead boots with -icount shift=0 (one instruction per
nanosecond of guest time) and runs the 110M (vfp engine, as on the iPod)
in each streaming setting and the 42M whole: instructions per word, and
how many of them are reading.
Usage: tests/llm110_emu.py BUNDLE QEMU WORKDIR MODELS [--speed]
WORKDIR/shots has the screenshots.
"""
import hashlib, json, os, re, socket, subprocess, sys, time
import numpy as np

B, Q, W, M = (os.path.abspath(a) for a in sys.argv[1:5])
SPEED = "--speed" in sys.argv[5:]
T = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
fails = []
DIR = "/mnt/ipod/Apps/Data/TinyLLM/"
PEER = "02:4E:50:48:53:01"          # NanoEmu's NanoPhones


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


for f in ("tllm110M.bin", "tllm42M.bin", "tllm15M.bin"):
    if not os.path.exists(os.path.join(M, f)):
        raise SystemExit("%s: no %s" % (M, f))
tools = os.path.join(T, "..", "tools")
made = {}
for name, tool, src in (("tllm110M-q4.bin", "q4all.py", "tllm110M.bin"),
                        ("tllm110M-4bit.bin", "emb4.py", "tllm110M.bin"),
                        ("tllm42M-4bit.bin", "emb4.py", "tllm42M.bin"),
                        ("tllm15M-q4.bin", "q4all.py", "tllm15M.bin")):
    made[name] = os.path.join(W, name)
    subprocess.run([sys.executable, os.path.join(tools, tool), os.path.join(M, src), made[name]],
                   check=True, stdout=subprocess.DEVNULL)
d = os.path.join(W, "vol")
adds = []
for src in list(made.values()) + [os.path.join(M, "tllm15M.bin")]:
    adds += ["--add", src + "=Apps/Data/TinyLLM/" + os.path.basename(src)]
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "256"] + adds,
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
for p in made.values():
    os.unlink(p)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

# the emulator helper of the ScummVM test
code = open(os.path.join(T, "scummvm_emu.py")).read()
code = code[code.index("class Emu:"):code.index("    def audio(self):")]
g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q, B=B, W=W,
         SHOTS=SHOTS, say=say, bad=bad)
exec(compile(code, "scummvm_emu.py", "exec"), g)
Emu = g["Emu"]

# term's letter keyboard (as in chat_emu.py)
ROWS = [[(c, 2) for c in "qwertyuiop"], [(c, 2) for c in "asdfghjkl-"],
        [("shift", 3)] + [(c, 2) for c in "zxcvbnm"] + [("del", 3)],
        [("123", 3), ("ctrl", 3), (" ", 6), (".", 2), ("/", 2), ("enter", 4)]]
KEYS = {}
for r, row in enumerate(ROWS):
    u = 0
    for k, w in row:
        KEYS[k] = ((u * 432 // 20 + (u + w) * 432 // 20) // 2, 104 + r * 34 + 17)
        u += w
CHAT = (357, 100)


def type_text(e, s):
    for ch in s:
        e.tap(*KEYS[ch], hold=0.15)


def nand(e):
    v = e.val("cat /sys/block/nanda/nand_stats")
    m = re.search(r"page_reads (\d+) cache_hits (\d+) tag_errors (\d+)", v)
    return tuple(int(x) for x in m.groups()) if m else (0, 0, 0)


def writes(e):
    """sectors written to the flash device since boot (/proc/diskstats)"""
    v = e.val("awk '$3==\"nanda\"{print $8, $10}' /proc/diskstats")
    return v


def field(out, pat):
    m = [l.strip() for l in out if pat in l]
    return m[-1] if m else ""


def tokens_chk(out):
    m = re.search(r"tokens ([0-9a-f]{8})", field(out, "llm: check"))
    return m.group(1) if m else None


def state_chk(out):
    m = re.search(r"llm: check ([0-9a-f]{8})", field(out, "llm: check"))
    return m.group(1) if m else None


def per_word(out):
    m = re.search(r"([\d.]+) MB per word, (\d+) reads, ([\d.]+) s of reading per word", field(out, "MB per word"))
    return (float(m.group(1)), int(m.group(2)), float(m.group(3))) if m else None


def kept(out):
    m = re.search(r"streamed: (\d+) of (\d+) layers kept", field(out, "layers kept in memory"))
    return int(m.group(1)) if m else None


def rate(out):
    m = re.search(r"\[(\d+) tokens, ([\d.]+) tokens/s", field(out, "tokens/s"))
    return (int(m.group(1)), float(m.group(2))) if m else None


Q4 = DIR + "tllm110M-q4.bin"
I8 = DIR + "tllm110M-4bit.bin"
ASK = "-t 0 -s 1 -k -p 'Once upon a time'"


def speed():
    e = Emu("speed", d, icount=True)
    try:
        e.run("sleep 3")
        rows = []
        for label, cmd in (("42M (4-bit table), whole", "llm -m %stllm42M-4bit.bin -e vfp -n 6 %s" % (DIR, ASK)),
                           ("110M 4-bit, 3 layers kept", "llm -S -m %s -e vfp -n 6 %s" % (Q4, ASK)),
                           ("110M 4-bit, no layers kept", "llm -S -m %s -e vfp -R 0 -n 6 %s" % (Q4, ASK)),
                           ("110M 4-bit, none kept, read-ahead", "llm -S -m %s -e vfp -R 0 -a -n 6 %s" % (Q4, ASK)),
                           ("110M 4-bit, none kept, page cache", "llm -S -m %s -e vfp -R 0 -b -n 6 %s" % (Q4, ASK)),
                           ("110M int8 layers, none kept", "llm -S -m %s -e vfp -R 0 -n 6 %s" % (I8, ASK))):
            p0 = nand(e)[0]
            out = e.run(cmd, 3600)
            p1 = nand(e)[0]
            r, pw = rate(out), per_word(out)
            if not r:
                bad("speed: %s: %s" % (label, out[-5:]))
                continue
            insn = 1e9 / r[1] if r[1] else 0
            line = "%s: %.0f M instructions per word" % (label, insn / 1e6)
            if pw:
                line += ", of which reading %.0f M (%.1f MB per word, %.0f flash pages per word)" % (
                    pw[2] * 1e3, pw[0], (p1 - p0) / max(1, r[0]))
            say("speed: " + line)
            rows.append(line)
        open(os.path.join(W, "speed.txt"), "w").write("\n".join(rows) + "\n")
    finally:
        e.p.kill()


def main_boot():
    e = Emu("off", d)
    try:
        e.run("sleep 3")
        out = e.run("llm -l")
        say("list: " + " | ".join(l.strip() for l in out if "KB" in l))
        lst = " ".join(out)
        if "tllm110M-q4.bin: file" in lst and "does not fit" in field(out, "tllm110M-q4.bin") and \
                re.search(r"streamed: \d+ KB \+ \d+ KB per layer kept: fits \(only by hand", lst):
            say("list: the 110M does not fit whole and fits streamed (only by hand)")
        else:
            bad("list: %s" % out)

        out = e.run("llm -m %s -p hi" % Q4)
        if any("llm: not enough memory for" in l for l in out) and not any("tokens/s" in l for l in out):
            say("list: llm -m without -S still says not enough memory for the 110M")
        else:
            bad("list: llm -m without -S: %s" % out[-4:])

        # same words whole and streamed (15M), and across engines (15M 4-bit)
        base = "llm -m %stllm15M.bin -n 40 %s" % (DIR, ASK)
        ref = tokens_chk(e.run(base))
        got = {}
        for opt in ("-S", "-S -R 0", "-S -R 0 -a", "-S -R 0 -b", "-S -R 2 -a"):
            got[opt] = tokens_chk(e.run(base.replace("-n 40", "-n 40 " + opt)))
        if ref and all(v == ref for v in got.values()):
            say("same: 15M whole and streamed (%s) write the same words (%s)" % (", ".join(got), ref))
        else:
            bad("same: 15M whole %s, streamed %s" % (ref, got))
        engs = {}
        for en in ("plain", "vfp", "neon"):
            out = e.run("llm -m %stllm15M-q4.bin -e %s -n 30 %s" % (DIR, en, ASK))
            if any("does not have" in l for l in out):
                continue
            engs[en] = (state_chk(out), tokens_chk(out))
        s_q4 = tokens_chk(e.run("llm -m %stllm15M-q4.bin -S -R 0 -n 30 %s" % (DIR, ASK)))
        if len(engs) >= 2 and len(set(engs.values())) == 1 and s_q4 == list(engs.values())[0][1]:
            say("same: 15M all 4-bit: engines %s give the same state checksums; streamed the same words"
                % ", ".join(engs))
        else:
            bad("same: 15M all 4-bit engines %s, streamed %s" % (engs, s_q4))

        # the 110M streamed, every read printed
        p0 = nand(e)
        out = e.run("llm -S -m %s -e vfp -n 8 -v %s" % (Q4, ASK), 1800)
        p1 = nand(e)
        k, pw, r = kept(out), per_word(out), rate(out)
        reads = re.findall(r"llm: read \d+\+\d+ \(\d+ bytes asked\) in \d+ us", " ".join(out))
        open(os.path.join(W, "read-pattern.txt"), "w").write("\n".join(l.strip() for l in reads) + "\n")
        answer = re.sub(r"llm: read \d+\+\d+ \(\d+ bytes asked\) in \d+ us", "", " ".join(out))
        answer = re.sub(r"\s+", " ", answer).split("Once upon a time")
        answer = "Once upon a time" + answer[-1].split("[")[0] if len(answer) > 1 else ""
        if k is not None and pw and r and r[0] == 8 and p1[2] == p0[2]:
            sizes = sorted(set(int(re.search(r"\+(\d+)", l).group(1)) for l in reads[-8 * (12 - k):]))
            say("stream: 110M (4-bit), %d of 12 layers kept; %.1f MB per word in %d reads per word (sizes %s);"
                " %.0f flash pages (16 KB) per word including the opening check"
                % (k, pw[0], pw[1] // 8, sizes, (p1[0] - p0[0]) / 8.0))
            say("stream: " + answer.strip()[:160])
            say("stream: " + field(out, "llm: streamed:"))
        else:
            bad("stream: %s" % out[-12:])
        out = e.run("llm -S -m %s -e vfp -R 0 -n 8 %s" % (Q4, ASK), 1800)
        pw0, same0 = per_word(out), tokens_chk(out)
        out = e.run("llm -S -m %s -e vfp -n 8 %s" % (Q4, ASK), 1800)
        if pw0 and same0 == tokens_chk(out):
            say("stream: no layers kept: %.1f MB per word, same words" % pw0[0])
        else:
            bad("stream: -R 0: %s" % pw0)
        out = e.run("llm -S -m %s -e vfp -R 0 -n 8 %s" % (I8, ASK), 1800)
        pw8 = per_word(out)
        if pw8:
            say("stream: 110M with int8 layers, none kept: %.1f MB per word (%s)" % (pw8[0], field(out, "layers kept")))
        else:
            bad("stream: int8 layers: %s" % out[-8:])

        # Chat: offers the 110M, used only by hand
        n_ready = e.count("llm: ready")
        e.tap(*CHAT)
        if not e.wait_count("llm: ready", 120, n_ready + 1):
            bad("chat: llm did not get ready")
        else:
            time.sleep(1)
            used = [l for l in e.lines() if l.startswith("llm: Tiny LLM")][-1]
            offer = e.has("llm: offering " + Q4)
            e.shot("01-chat-offers-110M")
            if "42M (4-bit table)" in used and offer:
                say("chat: story models still picked the 42M (4-bit table) and offer the 110M")
            else:
                bad("chat: %s / offer %s" % (used, offer))
            type_text(e, "story model")
            e.button("spc")
            if not e.wait("Story models", 30):
                bad("chat: 'story model' did not switch")
            n_s = e.count("llm: streamed:")
            type_text(e, "big model")
            e.button("spc")
            if e.wait_count("Now using the 110M", 300, 1):
                time.sleep(1)
                e.shot("02-chat-110M-warning")
                say("chat: 'big model': " + " / ".join(l.strip() for l in e.lines()
                                                         if "estimate" in l and "llm:" in l)[-200:])
                n_r = e.count("tokens/s; first word after")
                type_text(e, "the cat")
                e.button("spc")
                time.sleep(6)
                e.shot("03-chat-110M-writing")
                if e.wait_count("tokens/s; first word after", 1800, n_r + 1):
                    time.sleep(1)
                    e.shot("04-chat-110M-answer")
                    say("chat: 110M answer: " + e.last("tokens/s; first word after") + " " +
                        e.last("MB per word"))
                    if not e.has("stopped after 60 words"):
                        say("chat: (the story ended before 60 words)")
                else:
                    bad("chat: no 110M answer")
                    say("chat: last lines: %s" % [l for l in e.lines() if "nano7-" not in l][-6:])
                    say("chat: dmesg: %s" % e.run("dmesg | tail -n 8")[-9:])
                type_text(e, "small model")
                e.button("spc")
                if e.wait("Back to the 42M", 120):
                    n_r = e.count("tokens/s; first word after")
                    type_text(e, "a dog")
                    e.button("spc")
                    if e.wait_count("tokens/s; first word after", 300, n_r + 1):
                        time.sleep(1)
                        e.shot("05-chat-back-to-42M")
                        say("chat: 'small model' goes back to the 42M: " + e.last("tokens/s; first word after"))
                    else:
                        bad("chat: no 42M answer after going back")
                else:
                    bad("chat: 'small model' did not go back")
            else:
                bad("chat: 'big model' did not switch (%d)" % n_s)
            # the 110M again, and Home in the middle of an answer
            type_text(e, "big model")
            e.button("spc")
            if e.wait_count("Now using the 110M", 300, 2):
                type_text(e, "a dog")
                e.button("spc")
                time.sleep(4)
            else:
                bad("chat: 'big model' a second time did not switch")
            n_back = e.count("launcher: back from Chat")
            e.button("h")
            if e.wait_count("launcher: back from Chat", 30, n_back + 1):
                say("chat: Home in the middle of a 110M answer goes back to the home screen")
            else:
                bad("chat: Home did not come back")
            time.sleep(2)
            out = e.run("llm -l")
            say("chat: after Home: " + field(out, "memory available"))
            m = re.search(r"memory available: (\d+) KB", field(out, "memory available"))
            m0 = re.search(r"memory available: (\d+) KB", lst)
            if not (m and m0 and int(m.group(1)) > int(m0.group(1)) - 2048):
                bad("chat: the memory did not come back after Home")
        g = e.run("dmesg | grep -c 'garbled PMU read'")
        say("buttons: garbled PMU reads ignored this boot (dmesg lines): %s" % (g[-1].strip() if g else "?"))
        if e.has("term: Home: back") and e.count("term: Home: back") != e.count("launcher: back from Chat"):
            bad("chat: Chat closed without Home (term: %s)" % [l for l in e.lines() if l.startswith("term:")])
        w = writes(e)
        if w.split() and all(x == "0" for x in w.split()):
            say("flash: no writes reached the flash driver (diskstats: %s)" % w)
        else:
            bad("flash: diskstats writes %r" % w)
    finally:
        e.p.kill()


def bt_boot():
    e = Emu("bt", d, bt=True)
    try:
        e.run("sleep 3")
        kb0 = int(e.val("awk '/MemAvailable/{print $2}' /proc/meminfo") or 0)
        e.run("bt on", 120)
        e.run("bt scan 6", 60)
        e.run("bt pair " + PEER, 90)
        st = e.val("bt status")
        kb = int(e.val("awk '/MemAvailable/{print $2}' /proc/meminfo") or 0)
        say("bt: %s; MemAvailable %d KB with Bluetooth off, %d KB on (%d KB less)" % (st, kb0, kb, kb0 - kb))
        if "on" not in st:
            bad("bt: Bluetooth did not come on: %r" % st)
        out = e.run("llm -l")
        i = [k for k, l in enumerate(out) if "tllm110M-q4.bin: file" in l]
        say("bt: " + field(out, "memory available") + "; 110M (4-bit) " +
            (out[i[0] + 1].strip() if i and i[0] + 1 < len(out) else "?"))
        out = e.run("llm -S -m %s -e vfp -n 8 %s" % (Q4, ASK), 1800)
        k, pw, r = kept(out), per_word(out), rate(out)
        if k is not None and pw and r and r[0] == 8:
            say("bt: 110M streamed with Bluetooth on: %d of 12 layers kept, %.1f MB per word; %s"
                % (k, pw[0], field(out, "memory available now")))
        else:
            bad("bt: %s" % out[-10:])
        w = writes(e)
        if w.split() and all(x == "0" for x in w.split()):
            say("bt: no writes reached the flash driver")
        else:
            bad("bt: diskstats writes %r" % w)
    finally:
        e.p.kill()


if SPEED:
    speed()
else:
    main_boot()
    bt_boot()
if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
print("110M NanoEmu test%s: %s" % (" (speed)" if SPEED else "", "FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
