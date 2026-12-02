#!/bin/sh
# SPDX-License-Identifier: MIT
# Put the android-images-3 kit together: the Mac-side tools that make the
# Android images for the OS tiles kit's Android tile from Google's SDK
# system images, and the copy step for the images only (iOS/linux.bin
# stays the OS tiles kit's). No Google file and nothing made from one goes in it.
#
#   sh kit/make-android-images-kit.sh IMAGES_DIR OS_TILES_KIT_DIR OUT_DIR
# IMAGES_DIR: android-REL.sqfs made by android/mkandroid.py here (their
# SHA-256 go in as the tested build, for the Mac build to compare with);
# OS_TILES_KIT_DIR: os-tiles-4 (its SHA256SUMS.txt: the linux.bin to expect;
# its folder name goes in tiles-NAME.txt for the copy step's messages).
set -eu
[ $# = 3 ] || { sed -n '3,12p' "$0"; exit 2; }
IMGS=$(cd "$1" && pwd); TILES=$(cd "$2" && pwd); OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)
A=$(cd "$HERE/../android" && pwd)
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/mac/files" "$OUT/LICENSES"
cp "$HERE/copy-android-images.sh" "$OUT/"
cp "$A/mac/make-android-images.sh" "$A/mkandroid.py" "$A/dexpatch.py" "$OUT/mac/"
cp "$A/files/iPod_nano_buttons.kl" "$A/files/iPod_nano_touch_screen.idc" "$OUT/mac/files/"
( cd "$IMGS" && for r in 1.6 2.2 2.3 4.0; do
	[ -f "android-$r.sqfs" ] || { echo "no android-$r.sqfs in $IMGS" >&2; exit 1; }
	echo "$(sha256 "android-$r.sqfs" | cut -d' ' -f1)  iPod/Android/android-$r.sqfs"
done ) > "$OUT/mac/IMAGES-SHA256SUMS.txt"
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
cp "$HERE/android-images-README.txt" "$OUT/README.txt"
cp "$HERE/android-images-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$HERE/android-images-LICENSE.txt" "$OUT/LICENSES/MIT-nano-parts.txt"
if grep -rlE '/Users/|/workspace/|/home/' "$OUT" --include='*.txt' --include='*.sh' --include='*.py'; then
	echo "a personal path in the kit"; exit 1
fi
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(find "$OUT" -type f | wc -l | tr -d ' ') files)"
cat "$OUT/mac/IMAGES-SHA256SUMS.txt"
