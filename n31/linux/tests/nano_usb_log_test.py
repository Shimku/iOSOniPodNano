#!/usr/bin/env python3
"""Host test of tools/nano-usb-log.sh (the Mac helper), on Linux: a pseudo
terminal stands in for the iPod's /dev/cu.usbmodem port. Under dash and
bash in POSIX mode (the Mac's sh is bash), checks that the helper sends
only a Return and "log", saves the lines without the carriage returns,
and on Ctrl-C says where the file is. macOS itself is not tested here.
Usage: tests/nano_usb_log_test.py WORKDIR
"""
import glob, os, pty, shutil, signal, subprocess, sys, time

W = os.path.abspath(sys.argv[1])
T = os.path.dirname(os.path.abspath(__file__))
H = os.path.join(os.path.dirname(T), "tools", "nano-usb-log.sh")
LINES = b"[    0.000000] Booting Linux\r\n[    1.000000] hello\r\nshell\r\n"
fails = 0
for sh in (["dash"], ["bash", "--posix"]):
    if not shutil.which(sh[0]):
        print("  %s: not installed, skipped" % sh[0])
        continue
    home = os.path.join(W, sh[0])
    shutil.rmtree(home, ignore_errors=True)
    os.makedirs(home)
    m, s = pty.openpty()
    p = subprocess.Popen(sh + [H, os.ttyname(s)], env=dict(os.environ, HOME=home),
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True,
                         # a test run started in the background (sh "&") inherits
                         # SIGINT ignored; the helper must see Ctrl-C as on the Mac
                         preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))
    time.sleep(1)
    sent = os.read(m, 100)
    os.write(m, LINES)
    time.sleep(1)
    os.killpg(p.pid, signal.SIGINT)
    out = p.communicate(timeout=10)[0].decode()
    files = glob.glob(os.path.join(home, "nano7-tests", "usb-logs", "ipod-linux-*.txt"))
    data = open(files[0], "rb").read() if len(files) == 1 else None
    os.close(m)
    os.close(s)
    if sent == b"\rlog\r" and data == LINES.replace(b"\r", b"") and "Saved: " + files[0] in out:
        print("  %s: sends only Return and 'log', saves plain lines, says where" % " ".join(sh))
    else:
        fails += 1
        print("  FAIL %s: sent %r file %r out %r" % (" ".join(sh), sent, data, out))
print("nano-usb-log.sh host test: " + ("FAIL" if fails else "PASS"))
sys.exit(1 if fails else 0)
