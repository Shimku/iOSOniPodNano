#!/bin/sh
# Instructions per page decompression on 32-bit ARM, counted with qemu-arm.
# Needs clang, ld.lld and qemu-arm. ZP_SRC=<other n31_zpager.c> measures another copy.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src="${ZP_SRC:-$here/../../../xnu/osfmk/vm/n31_zpager.c}"
tmp=$(mktemp -d)
python3 "$here/extract.py" "$src" "$tmp/lz4_extract.inc"
count() { qemu-arm -one-insn-per-tb -d exec,nochain -D "$tmp/q.log" "$1"; grep -c '^Trace' "$tmp/q.log"; }
k=0
for name in "one 32-bit colour" "one 16-bit colour" "white" "structs" "sparse"; do
    for reps in 0 10; do
        clang -w -target armv7a-linux-gnueabi -mcpu=cortex-a5 -marm -O2 -ffreestanding -fno-builtin \
            -nostdlib -static -fuse-ld=lld -Wl,-e,_start -DKIND=$k -DREPS=$reps -I"$tmp" \
            "$here/bench_arm.c" -o "$tmp/b$reps"
    done
    n0=$(count "$tmp/b0"); n1=$(count "$tmp/b10")
    printf '%-20s %6d instructions per page\n' "$name" $(( (n1 - n0) / 10 ))
    k=$((k + 1))
done
rm -rf "$tmp"
