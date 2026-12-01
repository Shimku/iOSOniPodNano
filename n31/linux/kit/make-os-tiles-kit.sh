#!/bin/sh
# SPDX-License-Identifier: MIT
# Put the OS tiles kit (os-tiles-2) together from what was built:
#   iOS/linux.bin   make os-tiles (build/linux/os/linux-os.bin: Android,
#                   Sailfish and Chat only, the 62 MB level)
#   Apps/*.nanoapp  NanoApps claude/os-tiles: ./start package ios, android,
#                   sailfish, chat (build/packages/*.zip)
# plus copy-os-tiles.sh, README.txt (kit/os-tiles-README.txt) and
# SHA256SUMS.txt. No Android or Sailfish image is in the kit.
#
#   sh kit/make-os-tiles-kit.sh LINUX_BIN NANOAPPS_PACKAGES_DIR OUT_DIR
set -eu
[ $# = 3 ] || { sed -n '3,11p' "$0"; exit 2; }
BIN=$1
PKG=$2
OUT=$3
KITSRC=$(cd "$(dirname "$0")" && pwd)
[ -f "$BIN" ] || { echo "no $BIN"; exit 1; }
for a in ios android sailfish chat; do
	[ -f "$PKG/$a.zip" ] || { echo "no $PKG/$a.zip (./start package $a in NanoApps)"; exit 1; }
done
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
for a in ios android sailfish chat; do
	unzip -q "$PKG/$a.zip" -d "$OUT/iPod/Apps"
done
for n in iOS Android Sailfish Chat; do
	[ -f "$OUT/iPod/Apps/$n.nanoapp/app.hbapp" ] || { echo "the packages have no $n.nanoapp/app.hbapp"; exit 1; }
done
cp "$KITSRC/copy-os-tiles.sh" "$OUT/"
cp "$KITSRC/os-tiles-README.txt" "$OUT/README.txt"
( cd "$OUT" && find iPod -type f ! -name '.*' | LC_ALL=C sort | while read -r f; do
	echo "$(shasum -a 256 "$f" | cut -d' ' -f1)  $f"; done ) > "$OUT/SHA256SUMS.txt"
( cd "$OUT" && shasum -a 256 copy-os-tiles.sh README.txt >> SHA256SUMS.txt )
echo "kit: $OUT"
cat "$OUT/SHA256SUMS.txt"
