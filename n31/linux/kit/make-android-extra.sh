#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the android-extra folder: the Linux with the Android tile and the
# Mac-side tools that make the Android images from Google's SDK system
# images. No Google file and nothing made from one goes in this folder.
# Usage: make-android-extra.sh EXTRAS_ALL LINUX_TILE_BIN IMAGES_SUMS OUT
# EXTRAS_ALL is extras-all (checked against its SHA256SUMS.txt; its
# licences come along), LINUX_TILE_BIN $(OUT)/android/linux-tile.bin
# (make android-tile), IMAGES_SUMS the sha256 of the images as built on
# Linux by android/mkandroid.py (for the Mac build to compare with).
set -eu
EA=$(cd "$1" && pwd)
BIN=$2
IS=$3
OUT=$4
HERE=$(cd "$(dirname "$0")" && pwd)
A=$(cd "$HERE/../android" && pwd)
(cd "$EA" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "extras-all is damaged"; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT/iPod/iOS" "$OUT/mac/files" "$OUT/LICENSES/sources"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
cp "$HERE/copy-android.sh" "$OUT/"
cp "$EA/SHA256SUMS.txt" "$OUT/extras-SHA256SUMS.txt"
cp "$EA/sunday-SHA256SUMS.txt" "$OUT/sunday-SHA256SUMS.txt"
cp "$A/mac/make-android-images.sh" "$A/mkandroid.py" "$A/dexpatch.py" "$OUT/mac/"
cp "$A/files/iPod_nano_buttons.kl" "$A/files/iPod_nano_touch_screen.idc" "$OUT/mac/files/"
cp "$IS" "$OUT/mac/IMAGES-SHA256SUMS.txt"
cp -R "$EA/LICENSES/." "$OUT/LICENSES/"
cp "$EA/SOURCES.txt" "$OUT/LICENSES/sources/extras-all-SOURCES.txt"
# the GBA tile's emulator (gpSP) is in this linux.bin too: its licence and
# sources from gba-extra (GBA_EXTRA; the games are not part of this kit)
if [ -n "${GBA_EXTRA:-}" ]; then
	mkdir -p "$OUT/LICENSES/GBA"
	cp "$GBA_EXTRA"/LICENSES/GBA/gpSP-* "$OUT/LICENSES/GBA/"
	cp "$GBA_EXTRA/SOURCES.txt" "$OUT/LICENSES/sources/gba-extra-SOURCES.txt"
else
	echo "GBA_EXTRA (the gba-extra folder) is needed for gpSP's licence"; exit 1
fi
cp "$HERE/android-README.txt" "$OUT/README.txt"
cp "$HERE/android-SOURCES.txt" "$OUT/SOURCES.txt"
if grep -rlE '/Users/|/workspace/|/home/' "$OUT" --include='*.txt' --include='*.sh' --include='*.py' | grep -v LICENSES; then
	echo "a personal path in the kit"; exit 1
fi
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256sum "$f"; done > SHA256SUMS.txt)
echo "made $OUT: $(find "$OUT" -type f | wc -l) files, iPod part $(du -sb "$OUT/iPod" | cut -f1) bytes"
