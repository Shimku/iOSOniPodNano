#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds our parts of sfreal-nano.tar.xz that are programs, on a Mac (or
# Linux) with clang + lld and the ARM GNU toolchain's libgcc.a:
#   usr/lib/nano-touchfix.so      touchfix.c (ours, MIT)
#   usr/lib/libz.so.1.2.8         zlib 1.2.8+git2, Jolla's source package
#   usr/lib/libpng15.so.15.21.0   libpng 1.5.21, Jolla's source package and
#                                 patches (APNG, multilib), as its spec does
# for Sailfish OS 1.1.6.27 on the nano: ARMv7-A Thumb-2, VFPv3-D16, no NEON
# (Jolla built these two with NEON, which the nano's CPU does not have).
# The same exported symbols and symbol versions as Jolla's builds.
#
#   sh build-open-libs.sh WORK OUT
# WORK: downloads, sysroot and build folders (openlibs.py fills it); OUT
# gets usr/lib/. Needs python3, curl, make, xz, clang + ld.lld + llvm-ar
# (Homebrew llvm and lld: brew install llvm lld), arm-none-eabi-gcc
# (source ~/nano7/env.sh). BUILD-open-libs.txt says what was checked.
set -eu
[ $# = 2 ] || { sed -n '3,17p' "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"
WORK=$(cd "$1" && pwd); OUT=$(cd "$2" && pwd)
LLVM_BIN=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
[ -x "$LLVM_BIN/clang" ] || LLVM_BIN=$(dirname "$(command -v clang)")
LD_LLD=$(command -v ld.lld || echo "$LLVM_BIN/ld.lld")
export LLVM_BIN SFOS_SYSROOT="$WORK/sysroot"
CC="$HERE/jcc"
AR="$LLVM_BIN/llvm-ar"; RANLIB="$LLVM_BIN/llvm-ranlib"; STRIP="$LLVM_BIN/llvm-strip"
[ -x "$AR" ] && [ -x "$LD_LLD" ] || { echo "need llvm-ar and ld.lld (brew install llvm lld)"; exit 1; }
command -v arm-none-eabi-gcc >/dev/null || [ -n "${LIBGCC:-}" ] || { echo "need arm-none-eabi-gcc on PATH (source ~/nano7/env.sh) or LIBGCC"; exit 1; }
# GNU sed first if it is there (libtool on a Mac)
[ -d /opt/homebrew/opt/gnu-sed/libexec/gnubin ] && PATH=/opt/homebrew/opt/gnu-sed/libexec/gnubin:$PATH

python3 "$HERE/openlibs.py" "$WORK"
B="$WORK/build"; ST="$WORK/stage"
rm -rf "$B" "$ST"; mkdir -p "$B" "$ST" "$OUT/usr/lib"

echo "== zlib 1.2.8+git2"
tar -xzf "$WORK/src/zlib/zlib-1.2.8+git2.tar.gz" -C "$B"
Z="$B/zlib-1.2.8+git2/zlib"            # the spec's %setup -n zlib-1.2.8+git2/zlib
# CHOST with four parts: zlib's configure takes the third as the system
# (Linux), not the Mac it runs on. -O2 as Jolla's optflags; no -mfpu=neon
# (the spec adds it on ARM) and no profile-guided pass
(cd "$Z" && CHOST=arm-unknown-linux-gnueabihf CC="$CC" AR="$AR" RANLIB="$RANLIB" CFLAGS=-O2 \
	./configure --prefix=/usr --libdir=/usr/lib > "$B/zlib-configure.log" 2>&1 &&
	grep -q "^SHAREDLIBV=libz.so.1.2.8" Makefile && make -j4 libz.a shared > "$B/zlib-make.log" 2>&1 &&
	make install DESTDIR="$ST" > "$B/zlib-install.log" 2>&1) || { echo "zlib failed: $B/zlib-*.log"; exit 1; }

echo "== libpng 1.5.21"
# the computer this runs on, as libpng's 2014 config.sub spells it (no "arm64")
case "$(uname -s)" in Darwin) BUILD=$(uname -m | sed 's/^arm64$/aarch64/')-apple-darwin ;;
*) BUILD=$(uname -m)-unknown-linux-gnu ;; esac
tar -xJf "$WORK/src/libpng/libpng-1.5.21.tar.xz" -C "$B"
P="$B/libpng-1.5.21"
(cd "$P" && patch -p1 -s < "$WORK/src/libpng/libpng-multilib.patch" &&
	gunzip -c "$WORK/src/libpng/libpng-1.5.21-apng.patch.gz" | patch -p1 -s) || { echo "libpng patches failed"; exit 1; }
# LD=ld.lld: libtool only makes shared libraries with a GNU-compatible ld
(cd "$P" && CC="$CC" LD="$LD_LLD" AR="$AR" RANLIB="$RANLIB" NM="$LLVM_BIN/llvm-nm -B" STRIP="$STRIP" \
	OBJDUMP="$LLVM_BIN/llvm-objdump" CFLAGS=-O2 CPPFLAGS="-I$ST/usr/include" LDFLAGS="-L$ST/usr/lib" \
	./configure --build="$BUILD" --host=arm-linux-gnueabihf --prefix=/usr --libdir=/usr/lib \
	--disable-static --disable-arm-neon > "$B/libpng-configure.log" 2>&1 &&
	make -j4 libpng15.la > "$B/libpng-make.log" 2>&1) || { echo "libpng failed: $B/libpng-*.log"; exit 1; }
[ -f "$P/.libs/libpng15.so.15.21.0" ] || { echo "libpng: no shared library (libtool)"; exit 1; }

echo "== nano-touchfix"
"$CC" -O2 -fPIC -shared -Wall -Werror -o "$OUT/usr/lib/nano-touchfix.so" "$HERE/touchfix.c" -ldl
cp "$ST/usr/lib/libz.so.1.2.8" "$P/.libs/libpng15.so.15.21.0" "$OUT/usr/lib/"
"$STRIP" --strip-unneeded "$OUT/usr/lib/nano-touchfix.so" "$OUT/usr/lib/libz.so.1.2.8" "$OUT/usr/lib/libpng15.so.15.21.0"
chmod 755 "$OUT"/usr/lib/*
ls -l "$OUT/usr/lib"
