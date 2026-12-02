#!/bin/sh
# SPDX-License-Identifier: MIT
# One file to move to the personal Mac: the three kit folders made by
# make-os-tiles-kit.sh, make-android-images-kit.sh and make-sfos-real-extra.sh,
# plus START-HERE.txt. Chat's TinyTalk 2 file is left out when it is the same
# as in the previous OS tiles kit (that folder is already on the Mac; the
# kit's SHA256SUMS.txt checks the copy), so the file stays small.
#
#   sh kit/make-nano7-kits.sh KITS_DIR NAME TILES ANDROID SFOS [PREV_TILES]
# e.g. sh kit/make-nano7-kits.sh ~/kits nano7-kits-4 os-tiles-4 android-images-3 sfos-real-extra-3 os-tiles-3
set -eu
[ $# -ge 5 ] || { sed -n '3,11p' "$0"; exit 2; }
K=$(cd "$1" && pwd); NAME=$2; TILES=$3; AND=$4; SF=$5; PREV=${6:-}
HERE=$(cd "$(dirname "$0")" && pwd)
TT=iPod/Apps/Data/TinyTalk/TINYTALK2.BIN
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
for d in "$TILES" "$AND" "$SF"; do
	[ -f "$K/$d/SHA256SUMS.txt" ] || { echo "no $K/$d/SHA256SUMS.txt"; exit 1; }
	(cd "$K/$d" && sha256 -c SHA256SUMS.txt >/dev/null) || { echo "$d: its files do not match its SHA256SUMS.txt"; exit 1; }
done
EX=
if [ -n "$PREV" ]; then
	[ "$(sha256 "$K/$TILES/$TT" | cut -d' ' -f1)" = "$(sha256 "$K/$PREV/$TT" | cut -d' ' -f1)" ] ||
		{ echo "TINYTALK2.BIN differs from $PREV's: it has to go in"; exit 1; }
	EX="$TILES/$TT"
fi
[ ! -e "$K/$NAME.tar" ] || { echo "$K/$NAME.tar exists"; exit 1; }
cp "$HERE/START-HERE.txt" "$K/START-HERE.txt"
(cd "$K" && COPYFILE_DISABLE=1 tar -cf "$NAME.tar" ${EX:+--exclude "$EX"} START-HERE.txt "$TILES" "$AND" "$SF")
rm -f "$K/START-HERE.txt"
(cd "$K" && sha256 "$NAME.tar" > "$NAME.tar.sha256" && ls -l "$NAME.tar" && cat "$NAME.tar.sha256")
