#!/usr/bin/env python3
"""NanoEmu test of the CPU clock driver (kernel/arch/arm/mach-nano7/
nano7-cpufreq.c). Boots Linux once, with an empty test flash volume:
  boot:     the driver reports 342 MHz (the stock value NanoEmu starts
            with, as on an iPod running iOS), changes off, 684 MHz not
            offered; the governor is "userspace"
  refused:  with changes off, asking for 133 MHz is refused and the
            register keeps 342 MHz
  allowed:  after "enable", 133 MHz and back to 342 MHz, read back from
            the register; 684 MHz cannot be chosen (capped at 342)
  features: /proc/cpuinfo lists vfpv4 (and, in NanoEmu, neon)
  flash:    the flash file is unchanged
Usage: tests/cpufreq_emu.py BUNDLE QEMU WORKDIR
"""
import hashlib, json, os, shutil, socket, subprocess, sys, time
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(W, exist_ok=True)
fails = []
CF = "/sys/devices/system/cpu/cpu0/cpufreq/"


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


d = os.path.join(W, "vol")
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"],
               check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

code = open(os.path.join(T, "sound_emu.py")).read()
code = code[code.index("class Emu:"):code.index("e = Emu()")]
g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q, B=B, W=W,
         CAP=os.path.join(W, "audio.wav"), store=store, d=d, say=say, bad=bad)
exec(compile(code, "sound_emu.py", "exec"), g)


def val(e, cmd):
    out = [l.strip() for l in e.run(cmd) if l.strip() and not l.lstrip().startswith("[")]
    return out[-1] if out else ""


e = g["Emu"]()
try:
    e.wait("launcher: ready", 60)
    boot = [l for l in e.lines() if "nano7-cpufreq" in l]
    for l in boot:
        say("boot: " + l.split("] ", 1)[-1])
    freqs = val(e, "cat %sscaling_available_frequencies" % CF)
    gov = val(e, "cat %sscaling_governor" % CF)
    cur = val(e, "cat %scpuinfo_cur_freq" % CF)
    if any("CPU at 342 MHz; changes off" in l and "684 MHz not offered" in l for l in boot) and \
            freqs.split() == ["133000", "342000"] and gov == "userspace" and cur == "342000":
        say("boot: 342 MHz, changes off, 133/342 MHz offered, governor userspace")
    else:
        bad("boot: %s / %s / %s / %s" % (boot, freqs, gov, cur))

    e.run("echo 133000 > %sscaling_setspeed" % CF)
    cur = val(e, "cat %scpuinfo_cur_freq" % CF)
    if cur == "342000" and any("changes are off" in l for l in e.lines()):
        say("refused: 133 MHz refused while changes are off, still 342 MHz")
    else:
        bad("refused: %s" % cur)

    e.run("echo 1 > /sys/module/nano7_cpufreq/parameters/enable")
    e.run("echo 133000 > %sscaling_setspeed" % CF)
    low = val(e, "cat %scpuinfo_cur_freq" % CF)
    e.run("echo 684000 > %sscaling_setspeed" % CF)
    top = val(e, "cat %scpuinfo_cur_freq" % CF)
    if low == "133000" and top == "342000":
        say("allowed: 133 MHz, then asking for 684 MHz gives 342 MHz (the cap)")
    else:
        bad("allowed: %s then %s" % (low, top))
    e.run("echo 0 > /sys/module/nano7_cpufreq/parameters/enable")

    feat = val(e, "grep -m1 Features /proc/cpuinfo")
    if "vfpv4" in feat.split():
        say("features: " + feat)
    else:
        bad("features: %s" % feat)
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
print("cpufreq NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
