#!/bin/sh
# Host tests for the Linux bundle under iPod-like conditions (see host_linux.c).
# Usage: tests/run.sh BUNDLE   (from n31/linux)
set -e
B=$1; T=${TMPDIR:-/tmp}/linux-host.$$
mkdir -p $T
cc -O1 -g -no-pie -Wall -Wno-unused-function -Wl,-Ttext-segment=0x40000000 -o $T/host_linux tests/host_linux.c
for span in "0x08400000 0x08530000" "0x09000000 0x09130000" "0x0a000000 0x0a130000" "0x0b800000 0x0b930000"; do
  $T/host_linux "$B" $span ok
done
echo "NanoApp of 1.2 MB and 3 MB at every 256 KB of memory:"
$T/host_linux "$B" 0x08000000 0x08130000 sweep 0x40000
$T/host_linux "$B" 0x08000000 0x08300000 sweep 0x40000
echo "Damaged files (app near 0x09000000, then in the middle):"
$T/host_linux "$B" 0x09000000 0x09130000 fuzz ${SEED:-1} ${COUNT:-400}
$T/host_linux "$B" 0x09e00000 0x09f30000 fuzz $((${SEED:-1}+1)) ${COUNT:-400}
echo "Memory damaged after the app's checks (the shim's own check):"
$T/host_linux "$B" 0x09000000 0x09130000 fuzz-mem ${SEED:-1} ${COUNT:-400}
$T/host_linux "$B" 0x09e00000 0x09f30000 fuzz-mem $((${SEED:-1}+1)) ${COUNT:-400}
echo "Two pieces (the app never splits this bundle; if it did, the shim refuses):"
$T/host_linux "$B" 0x09000000 0x09130000 split
[ -n "$KEEP" ] && echo "kept $T" || rm -rf $T
