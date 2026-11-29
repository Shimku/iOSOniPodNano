#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build-time read-only check for Rockbox on the iPod nano 7G.

usage: check_rockbox_ro.py ROCKBOX_BUILD_DIR TARGET_DIR NM

Rockbox is linked with -Wl,--wrap=NAME for every file-changing C library
function in TARGET_DIR/ro-wrap.list, so those calls go through the guard
in ro-guard.c, which allows changes only in the RAM folder
/tmp/rbroot/.rockbox. The build fails when:
  1. rockbox (the program) uses any C library function that is neither
     wrapped nor on the ALLOWED list below (functions that cannot create,
     change or remove a file by name, or start another program). A new
     function in a later Rockbox therefore stops the build until it has
     been looked at and added to one of the two lists;
  2. a codec (*.codec, loaded with dlopen and not covered by --wrap) uses
     any C library function that is not on ALLOWED (codecs read their
     input through Rockbox, not through files);
  3. ro-guard.c has no guard for a wrapped function, rockbox.elf does not
     define __wrap_NAME for one, or the guard's folder is not the RAM one.
"""
import os
import subprocess
import sys

# C library functions Rockbox may use directly: memory, strings, threads,
# time, signals, reading files and folders, and fd-level calls on files
# that were opened through the guard (write, ftruncate, fsync) or on the
# framebuffer, sound and input devices (ioctl, mmap); access and fcntl
# (F_SETFL) for the Bluetooth sound FIFO in nanosnd.h.
ALLOWED = set("""
__dlsym_time64 __errno_location __fstat_time64 __gmtime64_r __libc_start_main
__localtime64_r __lstat_time64 __mktime64 __stat_time64 __time64
__timer_settime64 _exit access atoi atol calloc close closedir dirfd div dlclose
dlopen fcntl fclose fflush fgets fprintf free fscanf fsync ftruncate get_nprocs
ioctl ispunct isxdigit longjmp lseek malloc memccpy memchr memcmp memcpy
memmove memset mmap opendir printf pthread_cond_signal pthread_cond_wait
pthread_create pthread_kill pthread_mutex_lock pthread_mutex_unlock
pthread_self qsort rand read readdir readlink realpath setjmp sigaction
sigaddset sigaltstack sigdelset sigemptyset sigfillset signal sigprocmask
sigsuspend snprintf sprintf srand statfs strcat strchr strcmp strcpy strcspn
strerror strlen strncmp strncpy strrchr strsignal strstr strtol strtoul
sysconf timer_create timer_delete times tolower toupper usleep vsnprintf
write
""".split())

RW_DIR = "/tmp/rbroot/.rockbox"


def nm(tool, args, path):
    out = subprocess.run([tool] + args + [path], capture_output=True, text=True)
    if out.returncode:
        raise SystemExit("check_rockbox_ro: %s %s failed on %s: %s"
                         % (tool, " ".join(args), path, out.stderr.strip()))
    return {l.split()[-1].split("@")[0] for l in out.stdout.splitlines() if l.split()}


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    build, target, tool = sys.argv[1:]
    wrap = []
    with open(os.path.join(target, "ro-wrap.list")) as f:
        for line in f:
            line = line.split("#")[0].strip()
            if line:
                wrap.append(line)
    wrap_set = set(wrap)
    errors = []

    guard_src = open(os.path.join(target, "ro-guard.c")).read()
    for name in wrap:
        if not any(k in guard_src for k in ("__wrap_%s(" % name, "GUARD1(%s," % name,
                                              "GUARD2(%s," % name, "GUARDAT(%s," % name)):
            errors.append("ro-guard.c has no guard for %s" % name)

    exe = os.path.join(build, "rockbox")
    imports = nm(tool, ["-D", "-u"], exe)
    for name in sorted(imports - ALLOWED - wrap_set):
        errors.append("rockbox uses %s, which is neither wrapped nor allowed" % name)

    codecs = []
    for root, _, files in os.walk(build):
        codecs += [os.path.join(root, f) for f in files if f.endswith(".codec")]
    if not codecs:
        errors.append("no codecs found in %s" % build)
    for p in sorted(codecs):
        if not nm(tool, ["-D"], p):
            errors.append("%s: no dynamic symbol table" % os.path.relpath(p, build))
        for name in sorted(nm(tool, ["-D", "-u"], p) - ALLOWED):
            errors.append("codec %s uses %s" % (os.path.relpath(p, build), name))

    elf = os.path.join(build, "rockbox.elf")
    defined = nm(tool, ["--defined-only"], elf)
    for name in wrap:
        if "__wrap_" + name not in defined:
            errors.append("rockbox.elf does not define __wrap_%s" % name)
    with open(elf, "rb") as f:
        if (RW_DIR.encode() + b"\0") not in f.read():
            errors.append("rockbox.elf: the guard's folder is not %s" % RW_DIR)

    if errors:
        for e in errors:
            print("check_rockbox_ro: " + e, file=sys.stderr)
        raise SystemExit(1)
    print("check_rockbox_ro: OK (%d C library functions used, %d of them wrapped; "
          "%d codecs use none that can change files; changes only in %s)"
          % (len(imports), len(imports & wrap_set), len(codecs), RW_DIR))


if __name__ == "__main__":
    main()
