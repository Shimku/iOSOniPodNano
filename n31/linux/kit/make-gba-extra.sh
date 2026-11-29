#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the gba-extra folder: the GBA tile's Linux and its two freely
# licensed games.
# Usage: make-gba-extra.sh EXTRAS_ALL LINUX_BIN GAMES LICS OUT
# EXTRAS_ALL is extras-all (checked against its SHA256SUMS.txt; its
# licences come along), LINUX_BIN the linux-nano7.bin built from this
# branch, GAMES $(OUT)/gba-games (make gba-games), LICS
# $(OUT)/gba-licences (gba/gba.mk).
set -eu
EA=$(cd "$1" && pwd)
BIN=$2
G=$3
L=$4
OUT=$5
HERE=$(cd "$(dirname "$0")" && pwd)
(cd "$EA" && sha256sum -c --quiet SHA256SUMS.txt) || { echo "extras-all is damaged"; exit 1; }
rm -rf "$OUT"
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/Data/GBA" "$OUT/LICENSES/sources" "$OUT/LICENSES/GBA/CASCADE7/butano"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
cp "$G/CASCADE7.gba" "$G/nano7-check.gba" "$OUT/iPod/Apps/Data/GBA/"
cp -R "$EA/LICENSES/." "$OUT/LICENSES/"
cp "$EA/SOURCES.txt" "$OUT/LICENSES/sources/extras-all-SOURCES.txt"
cp "$G/CASCADE7-LICENSE.txt" "$G/CASCADE7-README.md" "$OUT/LICENSES/GBA/CASCADE7/"
cp "$L"/butano/*.txt "$OUT/LICENSES/GBA/CASCADE7/butano/"
cp "$L/gba_crt0.s" "$L/MPL-2.0.txt" "$OUT/LICENSES/GBA/CASCADE7/"
cp "$L/gpSP-COPYING-GPL-2.0.txt" "$L/gpSP-open-BIOS-README.md" "$OUT/LICENSES/GBA/"
cp "$HERE/gba-README.txt" "$OUT/README.txt"
cp "$HERE/gba-SOURCES.txt" "$OUT/SOURCES.txt"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort |
	while read -r f; do sha256sum "$f"; done > SHA256SUMS.txt)
echo "made $OUT: $(find "$OUT" -type f | wc -l) files, iPod part $(du -sb "$OUT/iPod" | cut -f1) bytes"
