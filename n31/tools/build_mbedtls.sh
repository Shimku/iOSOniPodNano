#!/bin/bash
# Download mbedTLS 3.6.2 into build/mbedtls-3.6.2 and compile static ARMv6
# archives build/libmbedtls_n31.a (iOS 3+) and build/libmbedtls_n31_ios2.a (iOS 2).
# Idempotent; safe to re-run.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$SCRIPT_DIR/../.." && pwd)"
BUILD="$REPO/build"
VER="3.6.2"
SRC="$BUILD/mbedtls-$VER"
TARBALL="$BUILD/mbedtls-$VER.tar.bz2"
URL="https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$VER/mbedtls-$VER.tar.bz2"

OUT_STD="$BUILD/libmbedtls_n31.a"
OUT_IOS2="$BUILD/libmbedtls_n31_ios2.a"

if [ -d "$SRC/include/mbedtls" ] && [ -f "$OUT_STD" ] && [ -f "$OUT_IOS2" ]; then
    exit 0
fi

mkdir -p "$BUILD"
if [ ! -d "$SRC/include/mbedtls" ]; then
    if [ ! -s "$TARBALL" ]; then
        echo "[mbedtls] downloading $URL"
        curl -fSL --retry 3 -o "$TARBALL.part" "$URL"
        mv "$TARBALL.part" "$TARBALL"
    fi
    echo "[mbedtls] extracting mbedtls-$VER"
    tar -C "$BUILD" -xjf "$TARBALL"
fi

JOBS="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"

build_variant() {
    local name="$1"
    local out_a="$2"
    shift 2
    if [ -f "$out_a" ]; then
        return 0
    fi
    local objdir="$BUILD/mbedtls-obj-$name"
    rm -rf "$objdir"
    mkdir -p "$objdir"
    echo "[mbedtls] compiling $name ($out_a)..."
    local srcs=()
    for f in "$SRC"/library/*.c; do
        srcs+=("$f")
    done
    local pids=()
    local active=0
    for f in "${srcs[@]}"; do
        local base
        base="$(basename "$f" .c)"
        clang "$@" -Os -fno-stack-protector -D_FORTIFY_SOURCE=0 \
            -I"$SRC/include" -I"$SRC/library" -I"$SCRIPT_DIR" \
            -DMBEDTLS_CONFIG_FILE=\"n31_mbedtls_config.h\" \
            -DMBEDTLS_PSA_CRYPTO_CONFIG_FILE=\"n31_psa_crypto_config.h\" \
            -Wno-unused-function -Wno-deprecated-declarations \
            -c "$f" -o "$objdir/$base.o" &
        pids+=($!)
        active=$((active + 1))
        if [ "$active" -ge "$JOBS" ]; then
            wait "${pids[0]}"
            pids=("${pids[@]:1}")
            active=$((active - 1))
        fi
    done
    for pid in "${pids[@]}"; do
        wait "$pid"
    done
    ar rcs "$out_a.tmp" "$objdir"/*.o
    mv "$out_a.tmp" "$out_a"
    echo "[mbedtls] built $out_a"
}

build_variant "ios4" "$OUT_STD" -target armv6-apple-ios4.0
build_variant "ios2" "$OUT_IOS2" -target armv6-apple-ios2.0 -ffixed-r9
