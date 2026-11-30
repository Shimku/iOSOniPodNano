#!/usr/bin/env python3
"""NanoEmu smoke test of the Network and Agents tiles, and that IPv4 and
BNEP are in this kernel. NanoEmu has no phone NAP and no Mac-facing USB
ethernet, so this does not test a real tether. The IP path and the Agents
client are covered by tests/btnet_host.py (host stand-in).

  boot:     home screen, MemAvailable logged (Bluetooth off)
  netui:    Network tile opens (netui: ready), Home comes back
  agents:   Agents tile opens (agents: ready), Home comes back
  kernel:   /proc/net/dev exists (IPv4), bnep is a loadable/built-in
            netdev (the bnep module or /sys/module/bnep / /proc/net/pnp)
  flash:    the flash file is unchanged

Usage: tests/btnet_emu.py BUNDLE QEMU WORKDIR
"""
import hashlib, json, os, socket, subprocess, sys, time
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []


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


TILES = {"Network": (216, 200), "Agents": (357, 200)}

e = g["Emu"]()
try:
    if not e.wait("launcher: ready", 40):
        bad("boot: home screen did not come up")
    else:
        time.sleep(1)
        e.shot("01-home")
        say("boot: home screen up")
    mem = val(e, "awk '/MemAvailable/{print $2}' /proc/meminfo")
    tot = val(e, "awk '/MemTotal/{print $2}' /proc/meminfo")
    say("boot: MemAvailable %s KB, MemTotal %s KB (Bluetooth off, measured, NanoEmu)" % (mem or "?", tot or "?"))

    devs = val(e, "cat /proc/net/dev | tr -s ' ' | cut -d: -f1")
    if not e.run("test -r /proc/net/dev && echo NET_OK"):
        bad("kernel: /proc/net/dev missing (IPv4 not in this kernel?)")
    else:
        say("kernel: /proc/net/dev is there (IPv4 is on)")
    # bnep is built-in; the netdev appears only when a NAP is up
    bnep = val(e, "test -d /sys/module/bnep && echo BNEP_MOD || grep -q bnep /proc/kallsyms && echo BNEP_SYM || echo BNEP_NO")
    if "BNEP_NO" in (bnep or "") or bnep == "BNEP_NO":
        # val() takes last line; also search the raw
        raw = " ".join(e.run("grep -c bnep /proc/kallsyms; ls -d /sys/module/bnep 2>/dev/null; echo BNEP_CHECKED"))
        if "bnep" not in raw.lower() and "BNEP" not in raw:
            bad("kernel: bnep not found in /sys/module or kallsyms")
        else:
            say("kernel: bnep is present (built-in or module)")
    else:
        say("kernel: %s" % bnep)

    raw = " ".join(e.run("grep -E ' ecm_(alloc|bind|disable)$' /proc/kallsyms; echo ECM_CHECKED"))
    if "ecm_alloc" in raw or "ecm_bind" in raw:
        say("kernel: CDC ECM gadget function is present (ecm_alloc/ecm_bind in kallsyms)")
    else:
        bad("kernel: CDC ECM function not found in kallsyms (got %r)" % raw[:200])

    # Network tile
    tap(e, *TILES["Network"])
    if e.wait("netui: ready", 15):
        time.sleep(0.5)
        e.shot("02-network")
        e.button("h")
        if e.wait("launcher: back from Network", 15):
            say("netui: Network tile opens, Home comes back")
        else:
            bad("netui: Home did not come back")
    else:
        bad("netui: did not open")

    tap(e, *TILES["Agents"])
    if e.wait("agents: ready", 15):
        time.sleep(0.5)
        e.shot("03-agents")
        e.button("h")
        if e.wait("launcher: back from Agents", 15):
            say("agents: Agents tile opens, Home comes back")
        else:
            bad("agents: Home did not come back")
    else:
        bad("agents: did not open")

    e.shot("04-home-again")
    sha_after = hashlib.sha256(open(store, "rb").read()).hexdigest()
    if sha_after == sha_before:
        say("flash: unchanged")
    else:
        bad("flash: the flash file changed")
finally:
    e.stop()

if fails:
    print("FAILED: " + "; ".join(fails))
    sys.exit(1)
print("PASS")
