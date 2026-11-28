#!/bin/sh
# Make the Tiny LLM 42M bundles used to check what the iPod shows when
# things go wrong, and print the NanoEmu command for each. Run after
# `make tinyllm MODEL=42M`. Nothing here touches an iPod.
#   two-pieces      the 42M bundle loaded in two pieces, as the iOS app does
#                   when no single free block fits (should tell stories)
#   two-pieces-bad  the same with 16 bytes zeroed in the second piece
#   no-model        no model.bin packed (Model file missing screen)
#   model-short     model.bin cut to 1 MB (Model file damaged)
#   model-garbage   model.bin of random bytes (Model file damaged)
#   bundle-damaged  16 bytes zeroed after packing (nanort: damaged)
#   extra-14mb      42M plus a 14 MB extra file (still runs)
#   low-memory      42M plus a 16.1 MB extra file (Not enough memory screen)
set -e
cd "$(dirname "$0")/.."
T=../../build/nanort/tinyllm
D=$T/conditions
QEMU=${QEMU:-../../third_party/NanoEmu/emulator/build/qemu-system-arm}
M=/Apps/Data/TinyLLM/model.bin
mkdir -p $D
pk() { out=$1; shift; python3 pack.py $T/nanort-tinyllm.raw $D/$out.bin --elf $T/nanort-tinyllm.elf --base 0x08200000 "$@" >/dev/null; }
zero16() { python3 -c "import sys
b=bytearray(open(sys.argv[1],'rb').read()); p=int(sys.argv[2]); b[p:p+16]=bytes(16); open(sys.argv[1],'wb').write(b)" "$1" "$2"; }

python3 tests/split.py $T/nanort-tinyllm-42M.bin $D/two-pieces-head.bin $D/two-pieces-rest.bin 0x08100000 0x01d00000 0x0a400000
cp $D/two-pieces-rest.bin $D/two-pieces-bad-rest.bin; zero16 $D/two-pieces-bad-rest.bin 5000000
pk no-model
head -c 1048576 $T/model-42M.bin > $D/short.tmp; pk model-short --file $M=$D/short.tmp
python3 -c "import os; open('$D/garbage.tmp','wb').write(os.urandom(4000064))"; pk model-garbage --file $M=$D/garbage.tmp
cp $T/nanort-tinyllm-42M.bin $D/bundle-damaged.bin; zero16 $D/bundle-damaged.bin 21231600
head -c 14000000 /dev/zero > $D/pad.tmp; pk extra-14mb --file $M=$T/model-42M.bin --file /Apps/Data/pad.bin=$D/pad.tmp
head -c 16100000 /dev/zero > $D/pad.tmp; pk low-memory --file $M=$T/model-42M.bin --file /Apps/Data/pad.bin=$D/pad.tmp
rm -f $D/*.tmp

L() { echo "-device loader,file=$1,addr=$2,force-raw=on"; }
echo "$QEMU -M nano7,entry=0x08100000,cpsr=0xd3 $(L $D/two-pieces-head.bin 0x08100000) $(L $D/two-pieces-rest.bin 0x0a400000)"
echo "$QEMU -M nano7,entry=0x08100000,cpsr=0xd3 $(L $D/two-pieces-head.bin 0x08100000) $(L $D/two-pieces-bad-rest.bin 0x0a400000)"
for c in no-model model-short model-garbage bundle-damaged extra-14mb low-memory; do
    echo "$QEMU -M nano7,entry=0x08200000,cpsr=0xd3 $(L $D/$c.bin 0x08200000)"
done
