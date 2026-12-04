#!/bin/sh
# SPDX-License-Identifier: MIT
# The OS tiles kit (os-tiles-10): plain file copies onto the iPod's disk in
# Disk Mode, nothing else. No firmware, no install, no restore.
#
#   sh copy-os-tiles.sh           copy the Android, Sailfish and Chat Home
#                                 tiles, the iOS app without its Linux row,
#                                 iOS/linux.bin (starts the tile's OS
#                                 straight away, no Linux home) and
#                                 Chat's TinyTalk 2 model file
#   sh copy-os-tiles.sh --check   only look: what is on the iPod now
#   sh copy-os-tiles.sh --undo    put back exactly what was there before
#
# Run it from your nano7kit folder (cd ~/nano7/nano7kit-nabase) right after
# ./start nabase backup. Before it changes anything it checks:
# - a nano7kit backup finished in the last 2 hours, and the iPod is mounted
#   where that backup found it;
# - every file to copy matches its check number (SHA256SUMS.txt here);
# - there is room on the iPod.
# Every file it replaces is first saved to
# ~/nano7-tests/ipod-originals/os-tiles-10/<time>/ and checked; every file it
# copies is read back and checked. It also takes away what the first tiles
# kit left that no longer belongs: iOS/.boot-once and its Linux tile
# (Apps/Linux.nanoapp), both saved first like everything else.
# Android and Sailfish images are not in this kit: the ones already in the
# Android and Sailfish folders are used.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

NAME=os-tiles-10
TAG=OSTILES10
KIT=$(cd "$(dirname "$0")" && pwd)
SUMS="$KIT/SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/$NAME
RECORD="$SAVE_TOP/last-copy.txt"
MAX_AGE_MIN=120
SPARE_MB=10
STALE="iOS/.boot-once Apps/Linux.nanoapp/manifest.napp Apps/Linux.nanoapp/app.hbapp Apps/Linux.nanoapp/icon.bin"

die() {
	echo "STOPPED: $*"
	echo "Nothing more was changed. Send this Terminal text."
	exit 1
}

sha() {
	if command -v shasum >/dev/null 2>&1; then
		shasum -a 256 "$1" | cut -d' ' -f1
	else
		sha256sum "$1" | cut -d' ' -f1
	fi
}

size() { wc -c < "$1" | tr -d ' '; }

# copy without macOS extra data (no ._ files on the iPod)
CPX=
t=$(mktemp "${TMPDIR:-/tmp}/ostiles.XXXXXX") || die "no temporary file"
if cp -X "$SUMS" "$t" 2>/dev/null; then CPX=-X; fi
rm -f "$t"

copy_checked() { # SRC DEST SHA
	mkdir -p "$(dirname "$2")" || return 1
	rm -f "$2.part"
	cp $CPX "$1" "$2.part" || { rm -f "$2.part"; return 1; }
	mv -f "$2.part" "$2" || return 1
	[ "$(sha "$2")" = "$3" ]
}

MODE=copy
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
*) sed -n '6,12p' "$0"; exit 2 ;;
esac

[ -f "$SUMS" ] || die "SHA256SUMS.txt is not next to this script"
LIST=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$SUMS")
[ -n "$LIST" ] || die "SHA256SUMS.txt lists no iPod files"
hash_in() { echo "$LIST" | awk -v p="$1" '{ h = $1; $1 = ""; sub(/^ /, ""); if ($0 == p) print h }'; }

# ---- the backup gate ------------------------------------------------------
BDIR=
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit-nabase/build/nanoapps-base-backups"; do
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

# ---- check ----------------------------------------------------------------
if [ "$MODE" = check ]; then
	echo "$LIST" | while read -r h p; do
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as this kit"
		else st="different (not this kit's)"; fi
		printf '  %-34s %s\n' "$p" "$st"
	done
	for p in $STALE; do
		if [ -e "$VOL/$p" ]; then printf '  %-34s %s\n' "$p" "there (left by the first tiles kit; this kit takes it away)"
		else printf '  %-34s %s\n' "$p" "not there (good)"; fi
	done
	n=0
	for f in "$VOL"/Android/android*.sqfs; do
		[ -f "$f" ] || continue
		n=$((n + 1)); echo "  Android/$(basename "$f")   the Android tile lists it"
	done
	[ $n -gt 0 ] || echo "  (no Android image in Android/: the Android tile will say so)"
	if [ -f "$VOL/Sailfish/sailfish.sqfs" ]; then echo "  Sailfish/sailfish.sqfs            the Sailfish tile starts it"
	else echo "  (no Sailfish/sailfish.sqfs: the Sailfish tile will say so)"; fi
	[ -f "$RECORD" ] && echo "Last copy: $(sed -n 's/^made //p' "$RECORD") (sh copy-os-tiles.sh --undo puts back what was there)"
	echo "${TAG}_CHECK_DONE (nothing was changed)"
	exit 0
fi

# ---- undo -----------------------------------------------------------------
if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no $RECORD: nothing was copied from this Mac, so there is nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "the last copy went to another iPod place than $VOL"
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	[ -d "$SAVE" ] || die "the saved originals ($SAVE) are gone; use the nabase backup instead"
	bad=0
	while read -r tag a b; do
		case "$tag" in
		saved)	# saved SHA REL: put the original back
			[ -f "$SAVE/$b" ] && [ "$(sha "$SAVE/$b")" = "$a" ] || { echo "  $b: the saved copy is damaged"; bad=1; continue; }
			copy_checked "$SAVE/$b" "$VOL/$b" "$a" || { echo "  $b: could not put it back"; bad=1; continue; }
			echo "  $b: put back" ;;
		new)	# new REL: was not there before
			rm -f "$VOL/$a" && echo "  $a: taken away (was not there before)" ;;
		esac
	done < "$RECORD"
	[ $bad = 0 ] || die "some files could not be put back (above); the saved copies are in $SAVE"
	for d in Android Sailfish Chat Linux; do
		rmdir "$VOL/Apps/$d.nanoapp" 2>/dev/null && echo "  Apps/$d.nanoapp: taken away (was not there before)"
	done
	for d in Apps/Data/TinyTalk Apps/Data; do
		rmdir "$VOL/$d" 2>/dev/null && echo "  $d: taken away (empty, was not there before)"
	done
	mv -f "$RECORD" "$RECORD.undone-$(date +%Y%m%d-%H%M%S)"
	sync
	echo "${TAG}_UNDO_OK (the saved copies stay in $SAVE)"
	exit 0
fi

# ---- copy -----------------------------------------------------------------
echo "Checking this kit's files..."
echo "$LIST" | while read -r h p; do
	[ -f "$KIT/iPod/$p" ] || { echo "missing iPod/$p"; exit 1; }
	[ "$(sha "$KIT/iPod/$p")" = "$h" ] || { echo "damaged iPod/$p"; exit 1; }
done || die "this kit's folder is incomplete or damaged (above); copy the kit to this Mac again"

need=0
for p in $(echo "$LIST" | awk '{ print $2 }'); do need=$((need + $(size "$KIT/iPod/$p"))); done
need_kb=$((need / 1024 + SPARE_MB * 1024))
free_kb=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ "$free_kb" -ge "$need_kb" ] || die "not enough room on the iPod: $free_kb KB free, $need_kb KB needed"

[ ! -f "$RECORD" ] || die "this kit was already copied ($(sed -n 's/^made //p' "$RECORD")). Run sh copy-os-tiles.sh --undo first, then copy again."
STAMP=$(date +%Y%m%d-%H%M%S)
SAVE="$SAVE_TOP/$STAMP"
mkdir -p "$SAVE" || die "could not make $SAVE"
{
	echo "made $STAMP"
	echo "ipod $VOL"
	echo "backup $(dirname "$LAST")"
	echo "saved-in $SAVE"
} > "$RECORD.new" || die "could not write $RECORD"

echo "Saving what is on the iPod now..."
for p in $(echo "$LIST" | awk '{ print $2 }') $STALE; do
	if [ -f "$VOL/$p" ]; then
		h=$(sha "$VOL/$p")
		copy_checked "$VOL/$p" "$SAVE/$p" "$h" || die "could not save $p to $SAVE"
		echo "saved $h $p" >> "$RECORD.new"
	else
		echo "new $p" >> "$RECORD.new"
	fi
done
mv -f "$RECORD.new" "$RECORD" || die "could not write $RECORD"

echo "Copying..."
echo "$LIST" | while read -r h p; do
	copy_checked "$KIT/iPod/$p" "$VOL/$p" "$h" || { echo "  $p: copy did not read back right"; exit 1; }
	echo "  $p"
done || die "a copy failed (above). sh copy-os-tiles.sh --undo puts back what was there"
for p in $STALE; do
	if [ -f "$VOL/$p" ]; then
		rm -f "$VOL/$p" && echo "  $p: taken away (saved)"
	fi
done
rmdir "$VOL/Apps/Linux.nanoapp" 2>/dev/null
sync
echo "Done. Eject the iPod (diskutil eject \"$VOL\"), then on its Home Screen:"
echo "  Android: pick a version (or it starts the only one). Sailfish, Chat: start at once."
echo "  Back to the iPod from any of them: hold Home 2 s."
echo "${TAG}_COPY_OK"
