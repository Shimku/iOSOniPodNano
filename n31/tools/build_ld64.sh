#!/bin/bash
# Build open-source APSL 2.0 ld64 (tpoechtrager/cctools-port) with armv6/armv7
# support into build/ld64/bin/arm-apple-darwin11-ld. Idempotent; safe to re-run.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD="$REPO/build"
SRC="$BUILD/cctools-port"
PREFIX="$BUILD/ld64"
LD_BIN="$PREFIX/bin/arm-apple-darwin11-ld"
PIN="ef969083aecf77dee1814d6961a06b88af23edef"
URL="https://github.com/tpoechtrager/cctools-port.git"

if [ -x "$LD_BIN" ]; then
    exit 0
fi

mkdir -p "$BUILD"
if [ ! -d "$SRC/.git" ]; then
    echo "[ld64] fetching cctools-port ($PIN)"
    rm -rf "$SRC"
    git init -q "$SRC"
    git -C "$SRC" remote add origin "$URL"
    git -C "$SRC" fetch --depth 1 origin "$PIN"
    git -C "$SRC" checkout -q -f "$PIN"
fi

echo "[ld64] configuring and building arm-apple-darwin11-ld..."
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"
(
    cd "$SRC/cctools"
    ./configure --target=arm-apple-darwin11 --prefix="$PREFIX" \
        --disable-tapi --disable-lto-support >/dev/null
    make -C ld64 -j"$JOBS" >/dev/null
    make -C ld64 install >/dev/null
)

if [ ! -x "$LD_BIN" ]; then
    echo "[ld64] ERROR: failed to build $LD_BIN" >&2
    exit 1
fi
echo "[ld64] built $LD_BIN"
