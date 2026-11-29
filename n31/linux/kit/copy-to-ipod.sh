#!/bin/sh
# SPDX-License-Identifier: MIT
# The Sunday kit's one copy step: plain file copies onto the iPod's disk
# (the copy route), nothing else. No firmware, no install, no restore.
#
#   sh copy-to-ipod.sh               copy the kit's files to the iPod
#   sh copy-to-ipod.sh --check       only look: compare the iPod with the kit
#   sh copy-to-ipod.sh --test-screen put the test screen in as iOS/nanort.bin
#                                    (only if asked; run without options
#                                    afterwards to put the Tiny LLM back)
#   sh copy-to-ipod.sh --undo        take the kit's files off again and put
#                                    back what the copy replaced
#
# Before it changes anything it checks:
# - a nano7kit backup (./start nabase backup) finished in the last 2 hours,
#   and the iPod is mounted where that backup found it;
# - every kit file matches SHA256SUMS.txt;
# - there is room on the iPod.
# Anything it would replace is first copied to
# ~/nano7-tests/ipod-originals/sunday-all/<time>/ and checked.
# Every file copied to the iPod is read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod).
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
SUMS="$KIT/SHA256SUMS.txt"
SAVE_TOP=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}/sunday-all
RECORD="$SAVE_TOP/last-copy.txt"
MAX_AGE_MIN=120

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
t=$(mktemp "${TMPDIR:-/tmp}/sunday.XXXXXX") || die "no temporary file"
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
--test-screen) MODE=testscreen ;;
--undo) MODE=undo ;;
*) sed -n '5,12p' "$0"; exit 2 ;;
esac

[ -f "$SUMS" ] || die "SHA256SUMS.txt is not next to this script"

# ---- the backup gate ------------------------------------------------------
BDIR=
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit/build/nanoapps-base-backups"; do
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
	# the "Mounted on" column (the name may have spaces)
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
echo "iPod:    $VOL"
echo "Backup:  $(dirname "$LAST")"

# ---- the kit --------------------------------------------------------------
# iPod files: SHA256SUMS lines for iPod/...; the test screen is extra.
LIST=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$SUMS")
[ -n "$LIST" ] || die "SHA256SUMS.txt lists no iPod files"
TS_REL=extras/test-screen/nanort.bin
TS_SHA=$(sed -n "s|^\([0-9a-f]\{64\}\)  $TS_REL\$|\1|p" "$SUMS")

if [ "$MODE" = check ]; then
	echo "$LIST" | while read -r h p; do
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as the kit"
		elif [ "$p" = iOS/nanort.bin ] && [ "$(sha "$VOL/$p")" = "$TS_SHA" ]; then st="the test screen"
		else st="DIFFERENT from the kit"; fi
		printf '  %-42s %s\n' "$p" "$st"
	done
	echo "SUNDAY_CHECK_DONE (nothing was changed)"
	exit 0
fi

echo "Checking the kit files..."
echo "$LIST" | while read -r h p; do
	[ -f "$KIT/iPod/$p" ] || { echo "missing in the kit: iPod/$p"; exit 1; }
	[ "$(sha "$KIT/iPod/$p")" = "$h" ] || { echo "damaged in the kit: iPod/$p"; exit 1; }
done || die "the kit is incomplete or damaged; download it again"

STAMP=$(date +%Y%m%d-%H%M%S)

# Where the iPod's own files are kept before they are replaced. Until an
# --undo, every run uses the first run's folder, and a file already kept
# there is never overwritten: it is the iPod's original.
open_save() {
	if [ -f "$RECORD" ]; then
		SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
		[ -n "$SAVE" ] && [ -d "$SAVE" ] || die "$RECORD names no folder; send this text"
	else
		SAVE="$SAVE_TOP/$STAMP"
		mkdir -p "$SAVE" || die "could not make $SAVE"
		{
			echo "made $STAMP"
			echo "ipod $VOL"
			echo "backup $(dirname "$LAST")"
			echo "saved-in $SAVE"
		} > "$RECORD" || die "could not write $RECORD"
	fi
}

save_original() { # REL: keep the iPod's copy before it is replaced
	[ -f "$SAVE/$1" ] && return 0
	mkdir -p "$(dirname "$SAVE/$1")" || return 1
	cp $CPX "$VOL/$1" "$SAVE/$1.part" || return 1
	mv -f "$SAVE/$1.part" "$SAVE/$1" || return 1
	[ "$(sha "$SAVE/$1")" = "$(sha "$VOL/$1")" ]
}

if [ "$MODE" = testscreen ]; then
	[ -n "$TS_SHA" ] && [ "$(sha "$KIT/$TS_REL")" = "$TS_SHA" ] || die "the test screen file in the kit is missing or damaged"
	p=iOS/nanort.bin
	open_save
	if [ -f "$VOL/$p" ]; then
		cur=$(sha "$VOL/$p")
		kit42=$(echo "$LIST" | sed -n 's|^\([0-9a-f]*\) iOS/nanort.bin$|\1|p')
		if [ "$cur" != "$kit42" ] && [ "$cur" != "$TS_SHA" ] && ! grep -qx "copied $p" "$RECORD"; then
			save_original $p || die "could not save the iPod's $p"
			echo "kept     $p (the iPod's copy, in $SAVE)"
		fi
	fi
	grep -qx "copied $p" "$RECORD" || echo "copied $p" >> "$RECORD"
	copy_checked "$KIT/$TS_REL" "$VOL/$p" "$TS_SHA" || die "copying the test screen failed"
	sync
	echo "copied   $p (the test screen)"
	echo "SUNDAY_TEST_SCREEN_OK: eject the iPod in Finder. Afterwards, run this"
	echo "script again without options to put the Tiny LLM back."
	exit 0
fi

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP; nothing to undo"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	echo "$LIST" | while read -r h p; do
		[ -f "$VOL/$p" ] || continue
		cur=$(sha "$VOL/$p")
		if [ "$cur" = "$h" ] || { [ "$p" = iOS/nanort.bin ] && [ "$cur" = "$TS_SHA" ]; }; then
			if grep -qx "was-there $p" "$RECORD"; then
				echo "left     $p (it was there before the kit)"
			elif [ -n "$OLD" ] && [ -f "$OLD/$p" ]; then
				copy_checked "$OLD/$p" "$VOL/$p" "$(sha "$OLD/$p")" || { echo "putting back $p failed"; exit 1; }
				echo "put back $p"
			else
				rm -f "$VOL/$p" || exit 1
				echo "removed  $p"
			fi
		else
			echo "left     $p (not the kit's file)"
		fi
	done || die "undo did not finish"
	sed -n 's/^made-dir //p' "$RECORD" | sort -r | while read -r d; do
		rmdir "$VOL/$d" 2>/dev/null && echo "removed  $d/ (it was empty)"
	done
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "SUNDAY_UNDO_OK: eject the iPod in Finder."
	exit 0
fi

# ---- copy -----------------------------------------------------------------
need=0
for p in $(echo "$LIST" | cut -d' ' -f2); do
	[ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$(echo "$LIST" | sed -n "s|^\([0-9a-f]*\) $p\$|\1|p")" ] && continue
	need=$((need + $(size "$KIT/iPod/$p")))
done
free=$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')
[ $((need / 1024 + 10240)) -lt "$free" ] || die "not enough room on the iPod: needs $((need / 1048576 + 10)) MB, has $((free / 1024)) MB free"

open_save

# 1. save everything that will be replaced, before anything changes
echo "$LIST" | while read -r h p; do
	[ -f "$VOL/$p" ] || continue
	grep -qx "copied $p" "$RECORD" && continue
	cur=$(sha "$VOL/$p")
	if [ "$cur" = "$h" ]; then
		# already the same before the kit: --undo leaves it
		grep -qx "was-there $p" "$RECORD" || echo "was-there $p" >> "$RECORD"
		continue
	fi
	save_original "$p" || { echo "could not save $p"; exit 1; }
	echo "kept     $p (the iPod's copy, in $SAVE)"
done || die "saving the iPod's files to $SAVE failed"

# folders the copy makes (removed again by --undo if empty)
for p in $(echo "$LIST" | cut -d' ' -f2); do
	d=$(dirname "$p")
	while [ "$d" != . ] && [ ! -d "$VOL/$d" ]; do
		grep -qx "made-dir $d" "$RECORD" || echo "made-dir $d" >> "$RECORD"
		d=$(dirname "$d")
	done
done

# 2. copy, each file under a temporary name first, then read back
echo "$LIST" | while read -r h p; do
	if [ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ]; then
		echo "same     $p"
		continue
	fi
	grep -qx "copied $p" "$RECORD" || echo "copied $p" >> "$RECORD"
	copy_checked "$KIT/iPod/$p" "$VOL/$p" "$h" || { echo "copy of $p failed or reads back wrong"; exit 1; }
	echo "copied   $p"
done || die "copying stopped; the files saved so far are in $SAVE"
sync
echo "SUNDAY_COPY_OK: eject the iPod in Finder."
