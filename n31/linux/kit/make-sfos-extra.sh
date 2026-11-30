#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the sfos-extra folder: the Linux with the Android and Sailfish
# tiles, the copy script, and the Mac-side tools that make the Sailfish
# (Nemo) image from Debian's armhf packages plus nemo-nano.tar.xz (built
# from source by sailfish/build-nemo.sh). No Jolla file is in this folder.
# Usage: make-sfos-extra.sh EXTRAS_ALL LINUX_SAILFISH_BIN SOUT OUT
# EXTRAS_ALL is extras-all (checked against its SHA256SUMS.txt; its
# licences come along), LINUX_SAILFISH_BIN $(SOUT)/linux-sailfish.bin,
# SOUT the folder with nemo-nano.tar.xz and sailfish.sqfs (the tested
# image: its SHA-256 goes in for the Mac build to compare with).
# Also needs ANDROID_EXTRA (its SHA256SUMS.txt: copy-sfos.sh accepts the
# Android kit's linux.bin) and GBA_EXTRA (gpSP's licence).
set -eu
EA=$(cd "$1" && pwd)
BIN=$2
SO=$(cd "$3" && pwd)
OUT=$4
HERE=$(cd "$(dirname "$0")" && pwd)
S=$(cd "$HERE/../sailfish" && pwd)
: "${ANDROID_EXTRA:?ANDROID_EXTRA=the android-extra folder}" "${GBA_EXTRA:?GBA_EXTRA=the gba-extra folder}"
(cd "$EA" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "extras-all is damaged"; exit 1; }
(cd "$ANDROID_EXTRA" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "android-extra is damaged"; exit 1; }
[ "$(sha256sum "$SO/nemo-nano.tar.xz" | cut -d' ' -f1)" = "$(cut -d' ' -f1 "$S/nemo-nano.sha256")" ] || {
	echo "nemo-nano.tar.xz is not the one in sailfish/nemo-nano.sha256"; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT/iPod/iOS" "$OUT/mac" "$OUT/LICENSES/sources" "$OUT/LICENSES/sailfish"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
cp "$HERE/copy-sfos.sh" "$OUT/"
cp "$EA/SHA256SUMS.txt" "$OUT/extras-SHA256SUMS.txt"
cp "$EA/sunday-SHA256SUMS.txt" "$OUT/sunday-SHA256SUMS.txt"
cp "$ANDROID_EXTRA/SHA256SUMS.txt" "$OUT/android-SHA256SUMS.txt"
cp "$S/mac/make-sailfish-image.sh" "$S/mksfos.py" "$S/debs.lock" "$S/nemo-nano.sha256" "$SO/nemo-nano.tar.xz" "$OUT/mac/"
(cd "$SO" && echo "$(sha256sum sailfish.sqfs | cut -d' ' -f1)  iPod/Sailfish/sailfish.sqfs") > "$OUT/mac/IMAGE-SHA256SUMS.txt"
cp -R "$EA/LICENSES/." "$OUT/LICENSES/"
cp "$EA/SOURCES.txt" "$OUT/LICENSES/sources/extras-all-SOURCES.txt"
mkdir -p "$OUT/LICENSES/GBA"
cp "$GBA_EXTRA"/LICENSES/GBA/gpSP-* "$OUT/LICENSES/GBA/"
cp "$GBA_EXTRA/SOURCES.txt" "$OUT/LICENSES/sources/gba-extra-SOURCES.txt"
cp "$S"/licenses/* "$OUT/LICENSES/sailfish/"
cp "$S/patches/lipstick-1.0-nano.patch" "$OUT/LICENSES/sources/"
cp "$HERE/sfos-README.txt" "$OUT/README.txt"
cp "$HERE/sfos-SOURCES.txt" "$OUT/SOURCES.txt"
if grep -rlE '/Users/|/workspace/|/home/' "$OUT" --include='*.txt' --include='*.sh' --include='*.py' | grep -v LICENSES; then
	echo "a personal path in the kit"; exit 1
fi
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256sum "$f"; done > SHA256SUMS.txt)
echo "made $OUT: $(find "$OUT" -type f | wc -l) files, $(du -sb "$OUT" | cut -f1) bytes"
