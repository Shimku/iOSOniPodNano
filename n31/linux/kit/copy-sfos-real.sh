#!/bin/sh
# SPDX-License-Identifier: MIT
# sfos-real-extra's one copy step: puts the real Sailfish OS image (made on
# this Mac with mac/make-sfos-real-image.sh) in the iPod's Sailfish folder,
# where the Sailfish Home tile starts it. Plain file copies, nothing else.
#
#   sh copy-sfos-real.sh           copy images/iPod/Sailfish/sailfish.sqfs
#   sh copy-sfos-real.sh --check   only look
#   sh copy-sfos-real.sh --undo    put back the image that was there before
#
# Needs the OS tiles kit named in tiles-NAME.txt on the iPod first (its
# copy-os-tiles.sh):
# its Sailfish tile and linux.bin start Sailfish/sailfish.sqfs.
# Before it changes anything it checks:
# - a nano7kit backup (./start nabase backup) finished in the last 2 hours,
#   and the iPod is mounted where that backup found it;
# - the iPod's iOS/linux.bin is that kit's (its check number in
#   tiles-SHA256SUMS.txt);
# - the image matches images/BUILT-SHA256SUMS.txt (written when it was made);
# - there is room on the iPod.
# The iPod's Sailfish/sailfish.sqfs, if there is one, is first copied
# to ~/nano7-tests/ipod-originals/sfos-real-extra/<time>/ and checked. The new
# image is copied under a temporary name, read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
ISUMS="$KIT/images/BUILT-SHA256SUMS.txt"
FSUMS="$KIT/tiles-SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/sfos-real-extra
RECORD="$SAVE_TOP/last-copy.txt"
FRECORD="$ORIG/sfos-extra/last-copy.txt"   # only to name its Nemo image in --check
IMG=Sailfish/sailfish.sqfs
TNAME=$(cat "$KIT/tiles-NAME.txt" 2>/dev/null); TNAME=${TNAME:-the OS tiles kit}
MAX_AGE_MIN=120
SPARE_MB=10

die() {
	echo "STOPPED: $*"
	echo "Nothing more was changed. Send this Terminal text."
	exit 1
}
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
size() { wc -c < "$1" | tr -d ' '; }
CPX=
t=$(mktemp "${TMPDIR:-/tmp}/sfreal.XXXXXX") || die "no temporary file"
if cp -X "$FSUMS" "$t" 2>/dev/null; then CPX=-X; fi
rm -f "$t"
copy_checked() { # SRC DEST SHA
	mkdir -p "$(dirname "$2")" || return 1
	rm -f "$2.part"
	cp $CPX "$1" "$2.part" || { rm -f "$2.part"; return 1; }
	[ "$(sha "$2.part")" = "$3" ] || { rm -f "$2.part"; return 1; }
	mv -f "$2.part" "$2" || return 1
	[ "$(sha "$2")" = "$3" ]
}

MODE=copy
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
*) sed -n '8,10p' "$0"; exit 2 ;;
esac
[ -f "$FSUMS" ] || die "tiles-SHA256SUMS.txt is not next to this script"
LINUX_SHA=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/iOS\/linux.bin$/\1/p' "$FSUMS")
[ -n "$LINUX_SHA" ] || die "tiles-SHA256SUMS.txt has no linux.bin line"

# ---- the backup gate (same as the other kits) ------------------------------
BDIR=
# nano7kit-nabase first: the OS tiles kit's README makes the backup there
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit-nabase/build/nanoapps-base-backups" "$HOME/nano7/nano7kit/build/nanoapps-base-backups"; do
	if [ -n "$d" ] && [ -d "$d" ]; then BDIR=$d; break; fi
done
[ -n "$BDIR" ] || die "no nano7kit backups found. Run the backup gate first (cd to your nano7kit folder, ./start nabase backup)."
LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json -mmin -$MAX_AGE_MIN 2>/dev/null | sort | tail -n 1)
[ -n "$LAST" ] || die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
BVOL=$(sed -n 's/^  "volume": "\(.*\)",$/\1/p' "$LAST" | head -n 1)
VOL=${IPOD_VOLUME:-$BVOL}
[ -n "$VOL" ] || die "could not read the iPod's place from $LAST"
[ "$VOL" = "$BVOL" ] || die "the iPod is at $VOL but the backup was made from $BVOL"
[ -d "$VOL/iOS" ] && [ -d "$VOL/Apps" ] || die "no iPod at $VOL (no iOS and Apps folders). Put it in Disk Mode and wait for Finder to show it."
if [ "${IPOD_TEST_DIR:-0}" != 1 ]; then
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
echo "iPod:    $VOL"
echo "Backup:  $(dirname "$LAST")"

BUILT=
[ -f "$ISUMS" ] && BUILT=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/Sailfish\/sailfish.sqfs$/\1/p' "$ISUMS")
FIMG=$( [ -f "$FRECORD" ] && sed -n "s|^hash \([0-9a-f]*\) $IMG\$|\1|p" "$FRECORD" | tail -n 1)
cur_img=missing; [ -f "$VOL/$IMG" ] && cur_img=$(sha "$VOL/$IMG")
cur_linux=missing; [ -f "$VOL/iOS/linux.bin" ] && cur_linux=$(sha "$VOL/iOS/linux.bin")

if [ "$MODE" = check ]; then
	if [ "$cur_linux" = "$LINUX_SHA" ]; then echo "  iOS/linux.bin          $TNAME's (starts the Sailfish tile)"
	else echo "  iOS/linux.bin          NOT $TNAME's: copy $TNAME first (its copy-os-tiles.sh)"; fi
	if [ "$cur_img" = missing ]; then st="not on the iPod"
	elif [ -n "$BUILT" ] && [ "$cur_img" = "$BUILT" ]; then st="the real Sailfish OS image built on this Mac"
	elif [ -n "$FIMG" ] && [ "$cur_img" = "$FIMG" ]; then st="sfos-extra's Nemo image"
	else st="another file"; fi
	echo "  $IMG  $st"
	[ -n "$BUILT" ] || echo "  (no image built yet: sh mac/make-sfos-real-image.sh)"
	echo "SFOS_REAL_CHECK_DONE (nothing was changed)"
	exit 0
fi

STAMP=$(date +%Y%m%d-%H%M%S)

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP; nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "this kit was copied to another iPod place, not $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	h=$(sed -n "s|^hash \([0-9a-f]*\) $IMG\$|\1|p" "$RECORD" | tail -n 1)
	if [ "$cur_img" != "$h" ]; then
		echo "left     $IMG (not the file this script copied)"
	elif [ -f "$OLD/$IMG" ]; then
		copy_checked "$OLD/$IMG" "$VOL/$IMG" "$(sha "$OLD/$IMG")" || die "putting back $IMG failed; the saved copy is in $OLD"
		echo "put back $IMG (the one that was there before)"
	else
		rm -f "$VOL/$IMG" || die "could not remove $IMG"
		echo "removed  $IMG (there was none before)"
	fi
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "SFOS_REAL_UNDO_OK: eject the iPod in Finder."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
[ "$cur_linux" = "$LINUX_SHA" ] || die "the iPod's iOS/linux.bin is not $TNAME's (it would not start this image from the Sailfish tile). Copy $TNAME first (its copy-os-tiles.sh, or check with copy-os-tiles.sh --check)."
[ -n "$BUILT" ] || die "no image built yet. On this Mac: sh $KIT/mac/make-sfos-real-image.sh (README.txt, step 1)"
SRC="$KIT/images/iPod/$IMG"
echo "Checking the image..."
[ -f "$SRC" ] && [ "$(sha "$SRC")" = "$BUILT" ] || die "the image changed or is missing since mac/make-sfos-real-image.sh made it; run that again"
if [ "$cur_img" = "$BUILT" ]; then echo "same     $IMG"; echo "SFOS_REAL_COPY_OK: eject the iPod in Finder."; exit 0; fi
need=$(( $(size "$SRC") / 1024 ))
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ "$cur_img" != missing ] && free=$((free + $(size "$VOL/$IMG") / 1024))
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod. This needs $((need / 1024 + 1)) MB plus $SPARE_MB MB to spare; there is $((free / 1024)) MB. Make room, then run this again."
echo "Room:    the image is $((need / 1024 + 1)) MB; the iPod has room"

if [ -f "$RECORD" ]; then
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	[ -n "$SAVE" ] && [ -d "$SAVE" ] || die "$RECORD names no folder; send this text"
else
	SAVE="$SAVE_TOP/$STAMP"
	mkdir -p "$SAVE" || die "could not make $SAVE"
	printf 'made %s\nipod %s\nbackup %s\nsaved-in %s\n' "$STAMP" "$VOL" "$(dirname "$LAST")" "$SAVE" > "$RECORD" || die "could not write $RECORD"
fi
# 1. keep the iPod's image (if any) before it is replaced
if [ "$cur_img" != missing ] && [ ! -f "$SAVE/$IMG" ]; then
	mkdir -p "$SAVE/Sailfish" && cp $CPX "$VOL/$IMG" "$SAVE/$IMG.part" && mv -f "$SAVE/$IMG.part" "$SAVE/$IMG" &&
		[ "$(sha "$SAVE/$IMG")" = "$cur_img" ] || die "saving the iPod's $IMG to $SAVE failed"
	echo "kept     $IMG (the iPod's copy, in $SAVE)"
fi
# 2. copy under a temporary name, read back, then rename
echo "hash $BUILT $IMG" >> "$RECORD"
copy_checked "$SRC" "$VOL/$IMG" "$BUILT" || die "the copy of $IMG failed or reads back wrong (sh copy-sfos-real.sh --undo puts the old one back)"
echo "copied   $IMG"
sync
echo "SFOS_REAL_COPY_OK: eject the iPod in Finder."
