#!/bin/sh
# SPDX-License-Identifier: MIT
# android-images-6's one copy step: puts the Android images made on this Mac
# (mac/make-android-images.sh) in the iPod's Android folder, where the OS
# tiles kit's Android tile lists them, and the apps it downloaded (Frozen
# Bubble, Replica Island, OpenSudoku) in Android/apps, the folder for your
# own apps (other files there are left alone). Plain file copies, nothing else; the iPod's
# iOS/linux.bin is not touched (the first Android kit's copy step replaced
# it; this one does not).
#
#   sh copy-android-images.sh           copy images/iPod/Android/android-*.sqfs and apps/*.apk
#   sh copy-android-images.sh --check   only look
#   sh copy-android-images.sh --undo    put back the images that were there before
#
# Before it changes anything it checks:
# - a nano7kit backup (./start nabase backup) finished in the last 2 hours,
#   and the iPod is mounted where that backup found it;
# - every image matches images/BUILT-SHA256SUMS.txt (written when it was made);
# - there is room on the iPod.
# It says (and goes on) if the iPod's iOS/linux.bin is not the OS tiles kit's
# named in tiles-NAME.txt (its check number in tiles-SHA256SUMS.txt):
# the images work with it, the old Linux home just shows them differently.
# Each image it replaces is first copied to
# ~/nano7-tests/ipod-originals/android-images-6/<time>/ and checked; each new
# one is copied under a temporary name, read back, checked, then renamed.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
ISUMS="$KIT/images/BUILT-SHA256SUMS.txt"
TSUMS="$KIT/tiles-SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/android-images-6
TNAME=$(cat "$KIT/tiles-NAME.txt" 2>/dev/null); TNAME=${TNAME:-the OS tiles kit}
RECORD="$SAVE_TOP/last-copy.txt"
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
t=$(mktemp "${TMPDIR:-/tmp}/andimg.XXXXXX") || die "no temporary file"
if cp -X "$TSUMS" "$t" 2>/dev/null; then CPX=-X; fi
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
*) sed -n '10,12p' "$0"; exit 2 ;;
esac

# ---- the backup gate (same as the other kits) ------------------------------
BDIR=
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit-nabase/build/nanoapps-base-backups" "$HOME/nano7/nano7kit/build/nanoapps-base-backups"; do
	if [ -n "$d" ] && [ -d "$d" ]; then BDIR=$d; break; fi
done
[ -n "$BDIR" ] || die "no nano7kit backups found. Run the backup first (cd ~/nano7/nano7kit-nabase, ./start nabase backup)."
LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json -mmin -$MAX_AGE_MIN 2>/dev/null | sort | tail -n 1)
if [ "$MODE" != check ] && [ -z "$LAST" ]; then
	die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
fi
[ -n "$LAST" ] || LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json 2>/dev/null | sort | tail -n 1)
BVOL=
[ -n "$LAST" ] && BVOL=$(sed -n 's/^ *"volume": *"\([^"]*\)".*$/\1/p' "$LAST" | head -n 1)
VOL=${IPOD_VOLUME:-${BVOL:-/Volumes/IPOD}}
[ -z "$BVOL" ] || [ "$VOL" = "$BVOL" ] || die "the iPod is at $VOL but the backup was made from $BVOL"
[ -d "$VOL/iOS" ] && [ -d "$VOL/Apps" ] || die "no iPod at $VOL (no iOS and Apps folders). Put it in Disk Mode and wait for Finder to show it."
if [ "${IPOD_TEST_DIR:-0}" != 1 ]; then
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
echo "iPod:    $VOL"
[ -n "$LAST" ] && echo "Backup:  $(dirname "$LAST")"

LIST=
[ -f "$ISUMS" ] && LIST=$(sed -n -e 's/^\([0-9a-f]\{64\}\)  iPod\/\(Android\/android-[0-9.]*\.sqfs\)$/\1 \2/p' \
	-e 's/^\([0-9a-f]\{64\}\)  iPod\/\(Android\/apps\/[A-Za-z0-9._-]*\.apk\)$/\1 \2/p' "$ISUMS")
TLINUX=
[ -f "$TSUMS" ] && TLINUX=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/iOS\/linux.bin$/\1/p' "$TSUMS")
cur_linux=missing; [ -f "$VOL/iOS/linux.bin" ] && cur_linux=$(sha "$VOL/iOS/linux.bin")
tiles_note() {
	if [ -n "$TLINUX" ] && [ "$cur_linux" = "$TLINUX" ]; then echo "  iOS/linux.bin   $TNAME's (the Android tile lists these images)"
	else echo "  iOS/linux.bin   not $TNAME's: copy $TNAME too (its copy-os-tiles.sh) to start these from the Android tile"; fi
}

# ---- check ------------------------------------------------------------------
if [ "$MODE" = check ]; then
	tiles_note
	[ -n "$LIST" ] || echo "  (no images built yet: sh mac/make-android-images.sh)"
	echo "$LIST" | while read -r h p; do
		[ -n "$p" ] || continue
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as the one built on this Mac"
		else st="another file (an older build?)"; fi
		printf '  %-26s %s\n' "$p" "$st"
	done
	for f in "$VOL"/Android/android-*.sqfs; do
		[ -f "$f" ] || continue
		p=Android/$(basename "$f")
		echo "$LIST" | grep -q " $p\$" || printf '  %-26s %s\n' "$p" "on the iPod, not built here (left alone)"
	done
	for f in "$VOL"/Android/apps/*; do
		[ -f "$f" ] || continue
		p=Android/apps/$(basename "$f")
		case "$p" in Android/apps/._*) continue ;; esac
		echo "$LIST" | grep -q " $p\$" || printf '  %-26s %s\n' "$p" "yours (left alone)"
	done
	[ -f "$RECORD" ] && echo "Last copy: $(sed -n 's/^made //p' "$RECORD") (sh copy-android-images.sh --undo puts back what was there)"
	echo "ANDROID_IMAGES_CHECK_DONE (nothing was changed)"
	exit 0
fi

STAMP=$(date +%Y%m%d-%H%M%S)

# ---- undo -------------------------------------------------------------------
if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP; nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "this kit was copied to another iPod place, not $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	bad=0
	for p in $(sed -n 's/^hash [0-9a-f]* //p' "$RECORD"); do
		h=$(sed -n "s|^hash \([0-9a-f]*\) $p\$|\1|p" "$RECORD" | tail -n 1)
		cur=missing; [ -f "$VOL/$p" ] && cur=$(sha "$VOL/$p")
		if [ "$cur" != "$h" ]; then
			echo "left     $p (not the file this script copied)"
		elif [ -f "$OLD/$p" ]; then
			copy_checked "$OLD/$p" "$VOL/$p" "$(sha "$OLD/$p")" || { echo "  $p: could not put it back"; bad=1; continue; }
			echo "put back $p"
		else
			rm -f "$VOL/$p" && echo "removed  $p (there was none before)"
		fi
	done
	[ $bad = 0 ] || die "some images could not be put back (above); the saved copies are in $OLD"
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "ANDROID_IMAGES_UNDO_OK: eject the iPod in Finder."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
[ -n "$LIST" ] || die "no images built yet. On this Mac: sh $KIT/mac/make-android-images.sh (README.txt, step 1)"
[ ! -f "$RECORD" ] || die "this kit was already copied ($(sed -n 's/^made //p' "$RECORD")). Run sh copy-android-images.sh --undo first, then copy again."
tiles_note
echo "Checking the images..."
need=0
echo "$LIST" | while read -r h p; do
	f="$KIT/images/iPod/$p"
	[ -f "$f" ] && [ "$(sha "$f")" = "$h" ] || { echo "  $p: changed or missing since make-android-images.sh made it"; exit 1; }
done || die "an image changed or is missing; run sh mac/make-android-images.sh again"
for p in $(echo "$LIST" | awk '{ print $2 }'); do
	need=$((need + $(size "$KIT/images/iPod/$p") / 1024))
	[ -f "$VOL/$p" ] && need=$((need - $(size "$VOL/$p") / 1024))
done
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod: $((free / 1024)) MB free, $((need / 1024 + SPARE_MB)) MB needed. Make room, then run this again."
SAVE="$SAVE_TOP/$STAMP"
mkdir -p "$SAVE/Android" || die "could not make $SAVE"
printf 'made %s\nipod %s\nbackup %s\nsaved-in %s\n' "$STAMP" "$VOL" "$(dirname "$LAST")" "$SAVE" > "$RECORD" || die "could not write $RECORD"
echo "$LIST" | while read -r h p; do
	if [ -f "$VOL/$p" ]; then
		c=$(sha "$VOL/$p")
		# already the same file: nothing to copy, and --undo leaves it
		if [ "$c" = "$h" ]; then echo "same     $p"; echo "same $h $p" >> "$RECORD"; continue; fi
		mkdir -p "$(dirname "$SAVE/$p")" && cp $CPX "$VOL/$p" "$SAVE/$p.part" && mv -f "$SAVE/$p.part" "$SAVE/$p" && [ "$(sha "$SAVE/$p")" = "$c" ] ||
			{ echo "  saving the iPod's $p failed"; exit 1; }
		echo "kept     $p (the iPod's copy, in $SAVE)"
	fi
	echo "hash $h $p" >> "$RECORD"
	copy_checked "$KIT/images/iPod/$p" "$VOL/$p" "$h" || { echo "  $p: the copy failed or reads back wrong"; exit 1; }
	echo "copied   $p"
done || die "a copy failed (above). sh copy-android-images.sh --undo puts back what was there"
sync
echo "ANDROID_IMAGES_COPY_OK: eject the iPod in Finder."
