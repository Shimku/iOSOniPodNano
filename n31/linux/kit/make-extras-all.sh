#!/bin/sh
# SPDX-License-Identifier: MIT
# Puts the five optional extras into one folder with one copy step
# (copy-extras.sh). Usage: make-extras-all.sh FROM OUT
# FROM holds the separate extra folders and the Sunday kit as made before:
# sunday-all, usb-serial-extra, rockbox-extra, bt-extra, quake-extra,
# scummvm-extra (each checked against its own SHA256SUMS.txt first).
# Newest of each wins: linux.bin from scummvm-extra (it has USB serial,
# Bluetooth, Quake and ScummVM), rockbox.bin from bt-extra (Rockbox with
# the Bluetooth option; without iOS/rockbox-bluetooth.txt it plays to the
# wired output as rockbox-extra's did), the iOS app with the Rockbox row
# from rockbox-extra, the game data from quake-extra and scummvm-extra.
set -eu
FROM=$(cd "$1" && pwd)
OUT=$2
HERE=$(cd "$(dirname "$0")" && pwd)
for d in sunday-all usb-serial-extra rockbox-extra bt-extra quake-extra scummvm-extra; do
	(cd "$FROM/$d" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "$d is damaged"; exit 1; }
done
rm -rf "$OUT"
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/Data" "$OUT/mac" "$OUT/LICENSES/sources"
cp "$FROM/scummvm-extra/iPod/iOS/linux.bin" "$OUT/iPod/iOS/linux.bin"
cp "$FROM/bt-extra/iPod/iOS/rockbox.bin" "$OUT/iPod/iOS/rockbox.bin"
cp -R "$FROM/rockbox-extra/iPod/Apps/iOS.nanoapp" "$OUT/iPod/Apps/"
cp -R "$FROM/quake-extra/iPod/Apps/Data/Quake" "$OUT/iPod/Apps/Data/"
cp -R "$FROM/scummvm-extra/iPod/Apps/Data/ScummVM" "$OUT/iPod/Apps/Data/"
cp "$FROM/usb-serial-extra/nano-usb-log.sh" "$OUT/mac/"
cp -R "$FROM/scummvm-extra/LICENSES/." "$OUT/LICENSES/"
cp -R "$FROM/quake-extra/LICENSES/LibreQuake" "$OUT/LICENSES/"
cp "$FROM/rockbox-extra/LICENSES/Rockbox-COPYING.txt" "$OUT/LICENSES/"
cp "$FROM/usb-serial-extra/LICENSES/LICENSE-models.txt" "$OUT/LICENSES/"
for d in usb-serial rockbox bt quake scummvm; do
	s=$d-extra; [ $d = usb-serial ] && s=usb-serial-extra
	cp "$FROM/$s/SOURCES.txt" "$OUT/LICENSES/sources/$s-SOURCES.txt"
done
cp "$FROM/sunday-all/SHA256SUMS.txt" "$OUT/sunday-SHA256SUMS.txt"
cp "$HERE/copy-extras.sh" "$OUT/"
cp "$HERE/extras-README.txt" "$OUT/README.txt"
cp "$HERE/extras-SOURCES.txt" "$OUT/SOURCES.txt"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256sum "$f"; done > SHA256SUMS.txt)
echo "extras-all: $(du -sk "$OUT/iPod" | cut -f1) KB for the iPod, $(wc -l < "$OUT/SHA256SUMS.txt") files checked"
