#!/usr/bin/env python3
"""Make a boolean method of a dex (plain .dex, an .odex, or the classes.dex
in a jar) return a constant, in place: static, direct or virtual (an
instance method's code then never reads "this").

  dexpatch.py FILE 'Landroid/view/GLES20Canvas;' isAvailable 0

Used by mkandroid.py: KeyguardUpdateMonitor.isDeviceProvisioned() -> true
(Home), the lock screen off (1.6-2.3: KeyguardViewMediator.doKeyguard()
does nothing; 4.x: LockPatternUtils.isLockScreenDisabled() -> true), and
for 4.x: with no GLES 2.0 on the nano
(software EGL is GLES 1.x only), apps that ask for hardware drawing die in
HardwareRenderer ("eglConfig not initialized"). GLES20Canvas.isAvailable()
returning false makes every process draw in software, as on a device
without GLES 2.0. Only the method's code bytes change (same length); the
dex checksum and signature are recomputed for plain dex files. In an odex
the optimized dex is not checksummed at load (dexFileParse without
kDexParseVerifyChecksum), the odex header checksum covers only the
dependency and optimization data, which stay the same.
"""
import hashlib, struct, sys, zlib


def uleb(b, o):
    r = s = 0
    while True:
        x = b[o]; o += 1
        r |= (x & 0x7f) << s; s += 7
        if x < 0x80:
            return r, o


def patch_dex(b, base, cls, name, val):
    u32 = lambda o: struct.unpack_from("<I", b, base + o)[0]
    def string(i):
        o = base + u32(u32(0x3c) + 4 * i)
        _, o = uleb(b, o)
        return bytes(b[o:b.index(0, o)]).decode("utf-8", "replace")
    tidx = lambda t: u32(u32(0x44) + 4 * t)
    ntypes, nmeth = u32(0x40), u32(0x58)
    want = [t for t in range(ntypes) if string(tidx(t)) == cls]
    if not want:
        return 0
    t = want[0]
    mids = set()
    for m in range(nmeth):
        o = u32(0x5c) + 8 * m
        c, p, n = struct.unpack_from("<HHI", b, base + o)
        if c == t and string(n) == name:
            mids.add(m)
    done = 0
    for k in range(u32(0x60)):
        cd = u32(0x64) + 32 * k
        if u32(cd) != t:
            continue
        o = base + u32(cd + 24)
        sf, o = uleb(b, o); inf, o = uleb(b, o); dm, o = uleb(b, o); vm, o = uleb(b, o)
        for _ in range(sf + inf):
            _, o = uleb(b, o); _, o = uleb(b, o)
        # direct methods, then virtual methods (each list's method indexes
        # are deltas that start again from 0)
        for k in range(dm + vm):
            if k == 0 or k == dm:
                m = 0
            d, o = uleb(b, o); m += d
            _, o = uleb(b, o); code, o = uleb(b, o)
            if m in mids and code:
                c = base + code
                n_insns = struct.unpack_from("<I", b, c + 12)[0]
                if val is None:
                    # return-void ; nop padding (a void method that does nothing)
                    ins = [0x000e] + [0] * (n_insns - 1)
                else:
                    if n_insns < 2:
                        raise SystemExit("dexpatch: %s.%s too short" % (cls, name))
                    # const/4 v0, #val ; return v0 ; nop padding
                    ins = [0x0012 | (val & 0xf) << 12, 0x000f] + [0] * (n_insns - 2)
                struct.pack_into("<%dH" % n_insns, b, c + 16, *ins)
                done += 1
    return done


def fix_dex(b, base):
    size = struct.unpack_from("<I", b, base + 0x20)[0]
    sig = hashlib.sha1(b[base + 32:base + size]).digest()
    b[base + 12:base + 32] = sig
    struct.pack_into("<I", b, base + 8, zlib.adler32(bytes(b[base + 12:base + size])) & 0xffffffff)


def main():
    # VALUE: 0 or 1 (a boolean method returns it), or "void" (a void method returns at once)
    f, cls, name, val = sys.argv[1], sys.argv[2], sys.argv[3], (None if sys.argv[4] == "void" else int(sys.argv[4]))
    b = bytearray(open(f, "rb").read())
    if b[:4] == b"dey\n":
        base = struct.unpack_from("<I", b, 8)[0]
        n = patch_dex(b, base, cls, name, val)
    elif b[:4] == b"dex\n":
        n = patch_dex(b, 0, cls, name, val)
        fix_dex(b, 0)
    else:
        raise SystemExit("dexpatch: not a dex/odex (jars: patch the extracted classes.dex)")
    if n:
        open(f, "wb").write(b)
    print("dexpatch: %s %s.%s -> %s (%d method%s)" % (f, cls, name, "void" if val is None else val, n, "" if n == 1 else "s"))
    return 0 if n else 1


if __name__ == "__main__":
    sys.exit(main())
