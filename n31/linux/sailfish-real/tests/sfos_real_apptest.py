# run inside the live harness (globals: e, W, mem, time): home memory, open an app from Jolla's launcher, watch it
_r = open(os.path.join(W, "apptest.txt"), "a", buffering=1)
def _log(m): _r.write("[%6.1f] %s\n" % (e.t(), m))
def _ps():
    out = e.run("for p in lipstick jolla-settings jolla-contacts jolla-gallery mce; do i=$(pidof $p) && echo $p $(grep -E 'VmRSS|VmSwap' /proc/$i/status | tr -s ' ' | tr '\n' ' '); done; grep -E 'MemAvailable|SwapFree|SwapTotal' /proc/meminfo | tr -s ' ' | tr '\n' ' '; echo", 120)
    _log("ps: %s" % (" | ".join(out or ["(no answer)"])))
APP = globals().get("APPTEST_APP", "jolla-settings"); X, Y = globals().get("APPTEST_XY", (208, 396))
while e.t() < 150: time.sleep(2)
_ps(); e.shot("t-home")
e.pswipe(120, 100, 120, 250, n=10); time.sleep(6); e.shot("t-switcher")
e.ptap(X, Y); _log("tapped %s at %d,%d" % (APP, X, Y))
for k in range(8):
    time.sleep(20); e.shot("t-app%02d" % k)
    if k in (2, 7): _ps()
e.key("home"); time.sleep(15); e.shot("t-key-home"); _log("Home key pressed")
e.key("up"); time.sleep(10); e.shot("t-key-volup"); _log("Volume up pressed")
e.key("p"); time.sleep(15); e.shot("t-key-power"); _log("Power pressed")
_ps()
_log("done")
