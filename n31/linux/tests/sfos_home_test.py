# sfos_emu.py --script: the Sailfish (Nemo) home screen on the nano, in
# NanoEmu: boot to home, touch (swipe to the app grid, launch apps),
# the buttons (Home, Power, Volume), memory. Run with e = the emulator.
# Panel coordinates: upright 240 x 432 (ptap/pswipe).
import re as _re


def app_up(prev, sec=150):
    end = time.time() + sec
    while time.time() < end:
        n = len(_re.findall(r"nano-qmlrun: .* up", e.text()))
        if n > prev:
            return True
        time.sleep(1)
    return False


def qmlrun_count():
    return len(_re.findall(r"nano-qmlrun: .* up", e.text()))


def open_apps_page():
    e.pswipe(120, 360, 120, 90)
    time.sleep(3)
    return bool(_re.search(r"nano-home: page apps", e.text()))


# grid cell k (3 columns, 76 x 86, from y = 18 + 28)
def cell(k):
    return (6 + 38 + 76 * (k % 3), 18 + 28 + 30 + 86 * (k // 3))


ok = e.wait(r"sailfish: stage 2", 90)
step("stage2", ok, "at %.0f s (%.0f s after Start)" % (e.t(), e.t() - t_start))
ok = e.wait(r'nano-home: window added "Home"', 400)
R["t_home"] = round(e.t() - t_start, 1)
step("home", ok, "home window %.0f s after Start" % (e.t() - t_start))
time.sleep(12)
e.shot("01-home")
mem(e, "home")
napps = _re.findall(r"nano-home: (\d+) apps", e.text())
step("launcher_model", bool(napps) and int(napps[-1]) >= 4, "%s apps" % (napps[-1] if napps else "no"))

ok = open_apps_page()
time.sleep(4)
e.shot("02-apps")
step("swipe_to_apps", ok, "")

launched = []
for k in range(4):
    if k:
        if not _re.search(r"nano-home: page apps", e.text()[-3000:]):
            open_apps_page()
            time.sleep(3)
    before = qmlrun_count()
    x, y = cell(k)
    e.ptap(x, y)
    m = None
    ok = app_up(before, 180)
    if ok:
        m = _re.findall(r"nano-qmlrun: (.*) up", e.text())[-1]
        launched.append(m)
    t_app = e.t()
    time.sleep(10)
    e.shot("%02d-app-%d" % (3 + k * 2, k))
    step("app%d" % k, ok, "%s up at %.0f s" % (m, t_app))
    mem(e, "app %s" % m)
    if k == 0 and ok:
        # About refreshes on a tap: touch reaches the app
        n0 = len(_re.findall(r"about: refresh", e.text()))
        e.ptap(120, 300)
        time.sleep(3)
        step("touch_in_app", len(_re.findall(r"about: refresh", e.text())) > n0, "")
        e.key("home")
        time.sleep(4)
        step("home_key", bool(_re.search(r"nano-home: Home key", e.text())), "")
        # Home also shows the Home page (open apps)
        time.sleep(4)
        e.shot("%02d-open-apps" % (4 + k * 2))
        # tap the open app's card: back to it
        e.ptap(64, 225)
        time.sleep(4)
        step("to_front", bool(_re.search(r"nano-home: to front", e.text())), "")
        e.key("up")
        e.shot("%02d-volume-osd" % (4 + k * 2))
        step("volume_key", bool(_re.search(r"nano-home: volume key 1", e.text())), "")
        time.sleep(3)
    if ok:
        nrm = len(_re.findall(r"nano-home: window removed", e.text()))
        e.key("p")
        time.sleep(5)
        step("power_closes_%d" % k, len(_re.findall(r"nano-home: window removed", e.text())) > nrm, "")
R["launched"] = launched
e.shot("20-end")
out = e.run("for p in /proc/[0-9]*; do c=$(tr '\\0' ' ' < $p/cmdline 2>/dev/null); case \"$c\" in *nano-*|*dbus-daemon*) echo \"RSS $c $(grep VmRSS $p/status)\";; esac; done", 30) or []
R["rss"] = [l for l in out if l.startswith("RSS")]
for l in R["rss"]:
    say(l)
mem(e, "end")
