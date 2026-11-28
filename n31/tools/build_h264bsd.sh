#!/bin/bash
# Download h264bsd (Android's software H.264 baseline decoder, Apache-2.0 / MIT,
# https://github.com/oneam/h264bsd) at a pinned commit into build/h264bsd-<rev>
# and compile it into build/libh264bsd_n31.a for armv6 iOS 3+.
# Used by libn31vdec.dylib (n31_vdec.c). Idempotent; safe to re-run.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD="$REPO/build"
REV="42bcb5d753ad86d84903354bf3c68423c28adb7b"
SRC="$BUILD/h264bsd-$REV"
TARBALL="$BUILD/h264bsd-$REV.tar.gz"
URL="https://github.com/oneam/h264bsd/archive/$REV.tar.gz"
OUT="$BUILD/libh264bsd_n31.a"
CC="${CC:-clang}"

if [ -f "$OUT" ] && [ -f "$SRC/src/h264bsd_decoder.h" ]; then
    exit 0
fi

mkdir -p "$BUILD"
if [ ! -f "$SRC/src/h264bsd_decoder.h" ]; then
    if [ ! -s "$TARBALL" ]; then
        echo "[h264bsd] downloading $URL"
        curl -fSL --retry 3 -o "$TARBALL.part" "$URL"
        mv "$TARBALL.part" "$TARBALL"
    fi
    tar -C "$BUILD" -xzf "$TARBALL"
fi

RES="$("$CC" -print-resource-dir)"
OBJ="$BUILD/h264bsd-obj"
rm -rf "$OBJ"
mkdir -p "$OBJ"
echo "[h264bsd] compiling for armv6"
for f in "$SRC"/src/*.c; do
    "$CC" -target armv6-apple-ios3.0 -O2 -ffreestanding -nostdinc -isystem "$RES/include" \
        -I"$SCRIPT_DIR/n31_vdec_compat" -I"$SRC/src" -fno-stack-protector \
        -Wno-everything -c "$f" -o "$OBJ/$(basename "$f" .c).o"
done
rm -f "$OUT.tmp"
# ld64 needs a Darwin-format archive: GNU ar (Linux hosts) writes another layout.
if ar --version 2>/dev/null | grep -q GNU; then
    LLVM_AR="$(dirname "$RES")/../../bin/llvm-ar"
    [ -x "$LLVM_AR" ] || LLVM_AR="$(command -v llvm-ar || true)"
    "$LLVM_AR" rcs --format=darwin "$OUT.tmp" "$OBJ"/*.o
else
    ar rcs "$OUT.tmp" "$OBJ"/*.o
fi
mv "$OUT.tmp" "$OUT"
echo "[h264bsd] built $OUT"
