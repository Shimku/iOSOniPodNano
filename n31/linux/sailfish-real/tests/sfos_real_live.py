# --script for sfos_emu.py: run python lines appended to OUTDIR/ctl.txt (e = the emulator), screenshot every 60 s
import traceback
_ctl = os.path.join(W, "ctl.txt"); open(_ctl, "w").close()
_out = open(os.path.join(W, "ctl.out"), "a", buffering=1)
_pos = 0; _end = time.time() + MINUTES * 60; _next = time.time() + 60; _k = 0
while time.time() < _end and e.p.poll() is None:
    data = open(_ctl).read()
    if len(data) > _pos and data.endswith("\n"):
        for line in data[_pos:].splitlines():
            try:
                r = eval(compile(line, "ctl", "eval"))
                _out.write("OK %s -> %r\n" % (line, r))
            except SyntaxError:
                try:
                    exec(line); _out.write("OK %s\n" % line)
                except Exception:
                    _out.write("ERR %s\n%s\n" % (line, traceback.format_exc()))
            except Exception:
                _out.write("ERR %s\n%s\n" % (line, traceback.format_exc()))
        _pos = len(data)
    if time.time() > _next:
        _k += 1; _next = time.time() + 60; e.shot("a%03d" % _k)
    time.sleep(0.3)
