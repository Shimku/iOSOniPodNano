#!/usr/bin/env python3
"""NanoEmu test of the USB serial console end to end, in the test-only
loopback kernel (make usb-test; tests/usb_loopback.config): the gadget is
bound to dummy_udc.0 (USBSERIAL_UDC) and the same kernel's USB host side
(dummy_hcd + cdc-acm) plays the Mac, at /dev/ttyACM0. What it shows: the
script, the gadget, the descriptors, the log stream and the shell. What
it cannot show: the iPod's own USB controller and PHY (see usb_emu.py).
  on:       "usbserial on" binds the gadget; the host sees one device,
            1d6b:0104 "iPod nano Linux console", configured
  only acm: the device offers only CDC ACM interfaces (classes 02 and
            0a); the gadget has the one function acm.usb0; no storage
  log:      after "log" (what nano-usb-log.sh sends first) the port shows
            the banner and the kernel log from the start, and a message
            written to /dev/kmsg afterwards
  echo:     a reader that echoes back (a plain cat with echo on) keeps
            the log going and does not start a shell
  shell:    "shell" (after a Return, which ends any echoed half line)
            gives a shell (a command's result comes back);
            "exit" goes back to the log
  off:      "usbserial off": the host's port goes away, the gadget is gone
  flash:    the flash file is unchanged
Usage: tests/usb_loop_emu.py BUNDLE QEMU WORKDIR
"""
import hashlib, json, os, socket, subprocess, sys, time
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []
U = "USBSERIAL_UDC=dummy_udc.0 usbserial"
ACM = "/dev/ttyACM0"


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


def clean(out):
    return [l.strip() for l in out if l.strip() and not l.lstrip().startswith("[")
            and "DONE_" not in l and not l.strip().startswith("~ #")]


def val(e, cmd):
    out = clean(e.run(cmd))
    return out[-1] if out else ""


def capture(e, name, secs, during=""):
    """what the 'Mac' reads from the port for secs seconds, while during runs"""
    f = "/tmp/" + name
    e.run("(timeout %d cat %s > %s) & sleep 1; %s; wait" % (secs, ACM, f, during or "true"),
          t=secs + 30)
    return e.run("cat " + f)


e = g["Emu"]()
try:
    if not e.wait("launcher: ready", 60):
        bad("boot: no home screen")
    out = clean(e.run(U + " on"))
    ok = False
    for _ in range(20):
        if val(e, "[ -c %s ] && echo there || echo not" % ACM) == "there":
            ok = True
            break
        time.sleep(0.5)
    state = val(e, "cat /sys/class/udc/dummy_udc.0/state")
    dev = val(e, "(cd /sys/bus/usb/devices/1-1 && echo $(cat idVendor idProduct product bNumConfigurations))")
    if ok and state == "configured" and "usbserial: on: connect the dock cable to the computer" in out \
            and dev == "1d6b 0104 iPod nano Linux console 1":
        say("on: gadget bound; host sees 1d6b:0104 'iPod nano Linux console', configured, " + ACM)
    else:
        bad("on: %s / %s / %r / %r" % (out, ok, state, dev))

    cls = val(e, "echo $(cat /sys/bus/usb/devices/1-1:1.*/bInterfaceClass)")
    funcs = val(e, "echo $(ls /sys/kernel/config/usb_gadget/nano/functions)")
    drv = val(e, "echo $(ls /sys/bus/usb/drivers)")
    if cls == "02 0a" and funcs == "acm.usb0" and "usb-storage" not in drv and "uas" not in drv:
        say("only acm: interfaces %s (CDC ACM), gadget function %s, host drivers: %s" % (cls, funcs, drv))
    else:
        bad("only acm: %r / %r / %r" % (cls, funcs, drv))

    e.run("stty -F %s raw -echo" % ACM)
    # as nano-usb-log.sh does: ask for the log from the start
    a = capture(e, "log1", 7, "printf '\\rlog\\r' > %s; sleep 2; echo usbtest-marker-1 > /dev/kmsg" % ACM)
    if any("Linux on the iPod nano 7G: kernel log over USB" in l for l in a) and \
            any("Booting Linux on physical CPU" in l for l in a) and \
            any("nano7-usb" in l and "USB device mode off" in l for l in a) and \
            any("usbtest-marker-1" in l for l in a):
        say("log: banner, the log from 'Booting Linux', and a new message as it comes (%d lines)" % len(a))
    else:
        bad("log: %s" % a[-15:])

    e.run("stty -F %s -raw echo" % ACM)
    a = capture(e, "log2", 5, "sleep 1; echo usbtest-marker-2 > /dev/kmsg")
    e.run("stty -F %s raw -echo" % ACM)
    a2 = capture(e, "log3", 4, "echo usbtest-marker-3 > /dev/kmsg")
    if any("usbtest-marker-2" in l for l in a) and any("usbtest-marker-3" in l for l in a2) and \
            not any("~ #" in l or "/ #" in l for l in a + a2):
        say("echo: a reader echoing back keeps the log going, no shell started")
    else:
        bad("echo: %s / %s" % (a[-6:], a2[-6:]))

    a = capture(e, "sh1", 8, "printf '\\rshell\\r' > %s; sleep 2; printf 'echo SHELL_$((6*7)) $(id -u)\\r' > %s; sleep 2"
                % (ACM, ACM))
    if any("SHELL_42 0" in l for l in a):
        say("shell: 'shell' gives a shell; a command's result comes back (SHELL_42 0)")
    else:
        bad("shell: %s" % a[-10:])
    a = capture(e, "sh2", 6, "printf 'exit\\r' > %s; sleep 2; echo usbtest-marker-4 > /dev/kmsg" % ACM)
    if any("kernel log over USB" in l for l in a) and any("usbtest-marker-4" in l for l in a):
        say("shell: 'exit' goes back to the log")
    else:
        bad("exit: %s" % a[-10:])

    out = clean(e.run(U + " off"))
    time.sleep(1)
    gone = val(e, "[ -e %s ] && echo there || echo gone; [ -d /sys/kernel/config/usb_gadget/nano ] && echo there || echo gone" % ACM)
    two = clean(e.run("[ -e %s ] && echo there || echo gone" % ACM))
    st = val(e, U + " status")
    if "usbserial: off" in out and gone == "gone" and two == ["gone"] and st == "usbserial: off":
        say("off: the host's port went away, the gadget is gone, status off")
    else:
        bad("off: %s / %r / %r / %r" % (out, gone, two, st))
    if any("Oops" in l or "BUG:" in l for l in e.lines()):
        bad("kernel: an Oops or BUG in the log")
finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() != sha_before:
    bad("flash: the flash file changed")
else:
    say("flash: unchanged")
print("usb loopback NanoEmu test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
