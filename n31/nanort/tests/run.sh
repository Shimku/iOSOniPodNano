#!/bin/sh
# Host tests for nanort's bundle loading under iPod-like conditions.
# Usage: tests/run.sh BUNDLE ELF   (from n31/nanort)
set -e
B=$1; E=$2; T=${TMPDIR:-/tmp}/nanort-host.$$
mkdir -p $T
HS=$(${NM:-arm-none-eabi-nm} "$E" | awk '$3=="__heap_start"{print "0x"$1}')
cc -O1 -g -fno-builtin -no-pie -Wall -Wno-unused-function \
  -Dmemset=nr_memset -Dmemcpy=nr_memcpy -Dmemmove=nr_memmove -Dmemcmp=nr_memcmp \
  -Dstrlen=nr_strlen -Dstrcmp=nr_strcmp -Dstrncmp=nr_strncmp \
  -c mem.c -o $T/mem.o
cc -O1 -g -no-pie -Wall -c tests/host_bundle.c -o $T/hb.o
# keep the program and its malloc heap clear of the 0x08000000 window
cc -no-pie -Wl,-Ttext-segment=0x40000000 -o $T/host_bundle $T/hb.o $T/mem.o -Wl,--defsym=__heap_start=$HS
echo "heap starts at $HS"
for span in "0x08400000 0x08530000" "0x09000000 0x09130000" "0x0a000000 0x0a130000" "0x0b800000 0x0b930000"; do
  echo "NanoApp loaded at $span:"
  $T/host_bundle "$B" $span ok || [ $? = 3 ]
done
echo "NanoApp of 1.2 MB and 3 MB at every 256 KB of memory:"
$T/host_bundle "$B" 0x08000000 0x08130000 sweep 0x40000
$T/host_bundle "$B" 0x08000000 0x08300000 sweep 0x40000
echo "Fuzz (NanoApp near 0x09000000):"
$T/host_bundle "$B" 0x09000000 0x09130000 fuzz ${SEED:-1} ${COUNT:-400}
echo "Memory damaged after loading (nanort's own check):"
$T/host_bundle "$B" 0x09000000 0x09130000 fuzz-nanort ${SEED:-1} ${COUNT:-400}
echo "Fuzz and damage with the NanoApp in the middle (big bundles load in two pieces):"
$T/host_bundle "$B" 0x09e00000 0x09f30000 fuzz $((${SEED:-1}+1)) ${COUNT:-400}
$T/host_bundle "$B" 0x09e00000 0x09f30000 fuzz-nanort $((${SEED:-1}+1)) ${COUNT:-400}
[ -n "$KEEP" ] && echo "kept $T" || rm -rf $T
