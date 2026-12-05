#!/bin/sh
# SPDX-License-Identifier: MIT
# Put the OS tiles kit (os-tiles-11) together from what was built:
#   iOS/linux.bin   make os-tiles (build/linux/os/linux-os.bin: Android,
#                   Sailfish, Chat and the Linux shell only, the 62 MB level)
#   Apps/*.nanoapp  NanoApps claude/os-tiles: ./start package ios, android,
#                   sailfish, chat, linux (build/packages/*.zip)
#   Apps/Data/TinyTalk/TINYTALK2.BIN  Chat's TinyTalk 2 model
#                   (tools/tinytalk2.py fetch + convert; CC BY-NC-SA 4.0,
#                   so its README.txt with the credit goes next to it)
# plus copy-os-tiles.sh, README.txt (kit/os-tiles-README.txt) and
# SHA256SUMS.txt. No Android or Sailfish image is in the kit.
#
#   sh kit/make-os-tiles-kit.sh LINUX_BIN NANOAPPS_PACKAGES_DIR TINYTALK2_BIN OUT_DIR
set -eu
[ $# = 4 ] || { sed -n '3,14p' "$0"; exit 2; }
BIN=$1
PKG=$2
TT=$3
OUT=$4
KITSRC=$(cd "$(dirname "$0")" && pwd)
[ -f "$BIN" ] || { echo "no $BIN"; exit 1; }
[ -f "$TT" ] || { echo "no $TT (tools/tinytalk2.py fetch, then convert)"; exit 1; }
head -c 4 "$TT" | grep -q TTK2 || { echo "$TT is not a TTK2 file"; exit 1; }
for a in ios android sailfish chat linux; do
	[ -f "$PKG/$a.zip" ] || { echo "no $PKG/$a.zip (./start package $a in NanoApps)"; exit 1; }
done
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/Data/TinyTalk"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
cp "$TT" "$OUT/iPod/Apps/Data/TinyTalk/TINYTALK2.BIN"
cp "$KITSRC/tinytalk2-README.txt" "$OUT/iPod/Apps/Data/TinyTalk/README.txt"
for a in ios android sailfish chat linux; do
	unzip -q "$PKG/$a.zip" -d "$OUT/iPod/Apps"
done
for n in iOS Android Sailfish Chat Linux; do
	[ -f "$OUT/iPod/Apps/$n.nanoapp/app.hbapp" ] || { echo "the packages have no $n.nanoapp/app.hbapp"; exit 1; }
done
cp "$KITSRC/copy-os-tiles.sh" "$OUT/"
mkdir -p "$OUT/mac" && cp "$KITSRC/../tools/nano-usb-log.sh" "$KITSRC/../tools/nano-shot.sh" "$OUT/mac/"
cp "$KITSRC/os-tiles-README.txt" "$OUT/README.txt"
( cd "$OUT" && find iPod -type f ! -name '.*' | LC_ALL=C sort | while read -r f; do
	echo "$(shasum -a 256 "$f" | cut -d' ' -f1)  $f"; done ) > "$OUT/SHA256SUMS.txt"
( cd "$OUT" && shasum -a 256 copy-os-tiles.sh README.txt mac/nano-usb-log.sh mac/nano-shot.sh >> SHA256SUMS.txt )
echo "kit: $OUT"
cat "$OUT/SHA256SUMS.txt"
