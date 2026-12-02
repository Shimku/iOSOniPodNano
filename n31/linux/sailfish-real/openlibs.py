#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""openlibs.py WORK: the inputs for build-open-libs.sh, from Jolla's public
repository for Sailfish OS 1.1.6.27 (releases.jolla.com), each file checked
against its SHA-256 below:
  WORK/sysroot   Jolla's glibc 2.15 (libraries, headers, start files),
                 kernel headers 3.7.2 and libgcc_s: what programs on
                 Sailfish OS 1.1.6.27 are linked against
  WORK/src       Jolla's zlib and libpng source packages, unpacked (the
                 upstream tarball, the spec, Jolla's patches)
Nothing here is Jolla's closed software (glibc: LGPL; kernel headers: GPL
with the syscall note; libgcc: GPL with the runtime exception; zlib and
libpng: their own licences). Downloads go to WORK/dl and are kept."""
import hashlib, os, stat, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mksfreal import cpio_entries, rpm_payload  # noqa: E402

R = "https://releases.jolla.com/releases/1.1.6.27/jolla/armv7hl/"
SYSROOT = [
    ("core/armv7hl/glibc-2.15-1.5.1.armv7hl.rpm", "8bbcdfd62a07638f04c6597242e549cea2b6d5d0808736d660e600e58c0e3d0b"),
    ("core/armv7hl/glibc-devel-2.15-1.5.1.armv7hl.rpm", "9dadf6e58c60a551cc85fd2b85e6f133a5c321ccb144acc7aefad2a4f20fc214"),
    ("core/armv7hl/glibc-headers-2.15-1.5.1.armv7hl.rpm", "324789df6cba7a870e4d919eae47eefd29f85c6735165290c299c6cd9d10db45"),
    ("core/armv7hl/kernel-headers-3.7.2-1.1.1.armv7hl.rpm", "dd95a197ef028ab8ee24db8e23ec0abe4a5e7540d067b43c6e7a3d085cfb04e5"),
    ("core/armv7hl/libgcc-4.6.4-1.1.4.armv7hl.rpm", "604f53760dad528bc947bbac638378e91314b7529fe03af5648366ff2eeb827c"),
]
SOURCES = [
    ("core/src/zlib-1.2.8+git2-1.3.11.src.rpm", "b3e2e4bf58eb9fc628fc45d6a6345c7215888561b9d9bcc9cef2ee94cfc178b5", "zlib"),
    ("core/src/libpng-1.5.21-1.3.1.src.rpm", "8f145710e0d253a421106c30eb85620b22fe85ce50d6d96017c263fc3afea501", "libpng"),
]


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def fetch(rel, want, dl):
    p = os.path.join(dl, os.path.basename(rel))
    if not os.path.exists(p) or sha(p) != want:
        subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", p + ".part", R + rel.replace("+", "%2B")], check=True)
        os.replace(p + ".part", p)
    if sha(p) != want:
        os.unlink(p)
        sys.exit("openlibs: %s does not match its SHA-256; stopping" % rel)
    return p


def unpack(rpm, out):
    """the RPM's files under out (symlinks kept, hard links as copies)"""
    links = {}
    for name, mode, data, nlink, ino in cpio_entries(rpm_payload(rpm)):
        name = name.lstrip("./")
        if not name or ".." in name.split("/"):
            continue
        p = os.path.join(out, name)
        if stat.S_ISDIR(mode):
            os.makedirs(p, exist_ok=True)
            continue
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if os.path.lexists(p):
            os.unlink(p)
        if stat.S_ISLNK(mode):
            os.symlink(data.decode(), p)
        elif stat.S_ISREG(mode):
            if nlink > 1 and not data:
                links.setdefault(ino, []).append(p)
                continue
            with open(p, "wb") as f:
                f.write(data)
            os.chmod(p, (mode & 0o755) | 0o644)
            for q in links.pop(ino, []):
                with open(q, "wb") as f:
                    f.write(data)


def main():
    work = os.path.abspath(sys.argv[1])
    dl = os.path.join(work, "dl")
    os.makedirs(dl, exist_ok=True)
    for rel, want in SYSROOT:
        unpack(fetch(rel, want, dl), os.path.join(work, "sysroot"))
        print("openlibs: sysroot <- %s" % os.path.basename(rel))
    for rel, want, name in SOURCES:
        unpack(fetch(rel, want, dl), os.path.join(work, "src", name))
        print("openlibs: src/%s <- %s" % (name, os.path.basename(rel)))


if __name__ == "__main__":
    main()
