#!/bin/sh
# SPDX-License-Identifier: MIT
# One file to move to the personal Mac: kit folders made by
# make-os-tiles-kit.sh (first), make-android-images-kit.sh and/or
# make-sfos-real-extra.sh, plus START-HERE.txt (kit/START-HERE.txt with the
# names filled in). Chat's TinyTalk 2 file is left out when it is the same
# as in the previous OS tiles kit (that folder is already on the Mac; the
# kit's SHA256SUMS.txt checks the copy), so the file stays small.
#
#   sh kit/make-nano7-kits.sh KITS_DIR NAME PREV_TILES TILES [MORE_KIT...]
# e.g. sh kit/make-nano7-kits.sh ~/kits nano7-kits-5 os-tiles-4 os-tiles-5 sfos-real-extra-4
set -eu
[ $# -ge 4 ] || { sed -n '3,12p' "$0"; exit 2; }
K=$(cd "$1" && pwd); NAME=$2; PREV=$3; TILES=$4; shift 3
HERE=$(cd "$(dirname "$0")" && pwd)
TT=iPod/Apps/Data/TinyTalk/TINYTALK2.BIN
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
for d in "$@"; do
	[ -f "$K/$d/SHA256SUMS.txt" ] || { echo "no $K/$d/SHA256SUMS.txt"; exit 1; }
	(cd "$K/$d" && sha256 -c SHA256SUMS.txt >/dev/null) || { echo "$d: its files do not match its SHA256SUMS.txt"; exit 1; }
done
[ "$(sha256 "$K/$TILES/$TT" | cut -d' ' -f1)" = "$(sha256 "$K/$PREV/$TT" | cut -d' ' -f1)" ] ||
	{ echo "TINYTALK2.BIN differs from $PREV's: it has to go in (this script leaves it out)"; exit 1; }
[ ! -e "$K/$NAME.tar" ] || { echo "$K/$NAME.tar exists"; exit 1; }
sed -e "s/@NAME@/$NAME/g" -e "s/@PREV@/$PREV/g" -e "s/@TILES@/$TILES/g" -e "s/@FOLDERS@/$*/g" \
	"$HERE/START-HERE.txt" > "$K/START-HERE.txt"
if grep -n '@[A-Z]*@' "$K/START-HERE.txt"; then echo "a name left unfilled in START-HERE.txt"; exit 1; fi
(cd "$K" && COPYFILE_DISABLE=1 tar -cf "$NAME.tar" --exclude "$TILES/$TT" START-HERE.txt "$@")
rm -f "$K/START-HERE.txt"
(cd "$K" && sha256 "$NAME.tar" > "$NAME.tar.sha256" && ls -l "$NAME.tar" && cat "$NAME.tar.sha256")
