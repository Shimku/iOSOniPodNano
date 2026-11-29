#!/usr/bin/env python3
"""NanoEmu test of the USB serial console's switch (nano7-usb.c,
initramfs/usbserial, initramfs/settings.c) on the real build. NanoEmu has
no USB controller (its 0x38400000 block reads 0xffffffff), so this covers
what must hold on any iPod, not a USB link:
  boot:     off: nano7_usb.enable is N, dwc2 is not bound, no USB device
            controller, nothing polled, "usbserial status" says off
  bind:     binding dwc2 by hand while off is refused (it waits for the
            PHY, which is not offered), still nothing polled
  settings: the Settings tile, its switch tapped: dwc2 starts, finds no
            USB core ("Bad value for GSNPSID") and stops; the tile says
            the controller did not start and USB is off again
  shell:    "usbserial on" from the shell: the same, exit status 1; the
            kernel keeps running; "usbserial off" is safe after it
  no storage: in /sys/kernel/config only the serial function (acm) can
            be made; mass storage, FunctionFS, TCM and the others cannot
  flash:    the flash file is unchanged
Usage: tests/usb_emu.py BUNDLE QEMU WORKDIR
"""
import hashlib, json, os, socket, subprocess, sys, time
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []
EN = "/sys/module/nano7_usb/parameters/enable"
POLLS = "/sys/module/nano7_usb/parameters/polls"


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


def has(e, s):
    return any(s in l for l in e.lines())


e = g["Emu"]()
try:
    if not e.wait("launcher: ready", 60):
        bad("boot: no home screen")
    en = val(e, "cat " + EN)
    bound = val(e, "ls /sys/bus/platform/drivers/dwc2/ | grep -c 38400000; true")
    udc = val(e, "ls /sys/class/udc | wc -l")
    polls = val(e, "cat " + POLLS)
    st = val(e, "usbserial status")
    if en == "N" and bound == "0" and udc == "0" and polls == "0 0" and st == "usbserial: off" \
            and has(e, "USB device mode off"):
        say("boot: off (enable N, dwc2 not bound, no controller, nothing polled, status off)")
    else:
        bad("boot: enable %r bound %r udc %r polls %r status %r" % (en, bound, udc, polls, st))

    r = val(e, "echo 38400000.usb > /sys/bus/platform/drivers/dwc2/bind; echo rc=$?")
    polls = val(e, "cat " + POLLS)
    if r == "rc=1" and polls == "0 0" and not has(e, "GSNPSID"):
        say("bind: binding dwc2 while off is refused, nothing polled, no USB register read")
    else:
        bad("bind: %r polls %r" % (r, polls))

    tap(e, 357, 188)                        # the Settings tile
    if e.wait("settings: ready", 15):
        time.sleep(1)
        e.shot("01-settings-off")
        n = sum("settings: usbserial:" in l for l in e.lines())
        tap(e, 376, 62)                     # the switch
        end = time.time() + 20
        while time.time() < end and not has(e, "settings: usbserial: the USB controller did not start"):
            time.sleep(0.3)
        time.sleep(1.5)
        e.shot("02-settings-tapped")
        en = val(e, "cat " + EN)
        if has(e, "Bad value for GSNPSID") and \
                has(e, "settings: usbserial: the USB controller did not start; USB stays off") and en == "N":
            say("settings: switch tapped: dwc2 finds no USB core and stops, tile says so, USB off again")
        else:
            bad("settings: GSNPSID %s, message %s, enable %r" % (
                has(e, "GSNPSID"), has(e, "did not start"), en))
        e.button("h")
        if not e.wait("launcher: back from Settings", 15):
            bad("settings: Home did not come back")
    else:
        bad("settings: did not open")

    out = e.run("usbserial on; echo rc=$?")
    alive = val(e, "echo alive")
    off = val(e, "usbserial off; echo rc=$?")
    st = val(e, "usbserial status")
    if any("rc=1" in l for l in out) and any("did not start" in l for l in out) and alive == "alive" \
            and off == "rc=0" and st == "usbserial: off" and not has(e, "Oops") and not has(e, "BUG"):
        say("shell: 'usbserial on' fails cleanly (exit 1), kernel keeps running, off is safe")
    else:
        bad("shell: %s / %r / %r / %r" % (out, alive, off, st))

    t = "/sys/kernel/config/usb_gadget/t/functions/"
    e.run("mount -t configfs configfs /sys/kernel/config 2>/dev/null; mkdir -p " + t)
    made = {}
    for f in ("acm.x", "mass_storage.x", "ffs.x", "tcm.x", "ecm.x", "loopback.x"):
        made[f] = val(e, "mkdir %s%s 2>/dev/null && echo yes || echo no" % (t, f))
    e.run("rmdir %sacm.x 2>/dev/null; rmdir %s /sys/kernel/config/usb_gadget/t" % (t, t))
    if made == {"acm.x": "yes", "mass_storage.x": "no", "ffs.x": "no", "tcm.x": "no",
                "ecm.x": "no", "loopback.x": "no"}:
        say("no storage: only the serial function (acm) can be made; mass_storage, ffs, tcm refused")
    else:
        bad("no storage: %s" % made)
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
print("usb NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
