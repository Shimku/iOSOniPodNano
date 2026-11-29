#!/bin/sh
# SPDX-License-Identifier: MIT
# The optional extras' one copy step (USB serial, Rockbox, Bluetooth, Quake,
# ScummVM), on top of the Sunday kit: plain file copies onto the iPod's disk,
# nothing else. No firmware, no install, no restore.
#
#   sh copy-extras.sh                    copy the extras' files to the iPod
#   sh copy-extras.sh --check            only look: compare the iPod with the
#                                        Sunday kit and the extras
#   sh copy-extras.sh --rockbox-bt ADDR  put iOS/rockbox-bluetooth.txt on the
#                                        iPod with the headphones' address
#                                        (like 12:34:56:78:9A:BC), for Rockbox
#   sh copy-extras.sh --undo             take the extras off again: the iPod is
#                                        back to the Sunday kit, file for file
#
# Before it changes anything it checks:
# - a nano7kit backup (./start nabase backup) finished in the last 2 hours,
#   and the iPod is mounted where that backup found it;
# - the Sunday kit was copied to this iPod by copy-to-ipod.sh from this Mac,
#   and every one of its files on the iPod matches the kit's check numbers
#   (sunday-SHA256SUMS.txt here);
# - every extras file matches SHA256SUMS.txt;
# - there is room on the iPod.
# Anything it would replace is first copied to
# ~/nano7-tests/ipod-originals/extras-all/<time>/ and checked.
# Every file copied to the iPod is read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB (pretend
# free space).
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
SUMS="$KIT/SHA256SUMS.txt"
SSUMS="$KIT/sunday-SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/extras-all
RECORD="$SAVE_TOP/last-copy.txt"
SRECORD="$ORIG/sunday-all/last-copy.txt"
BTREL=iOS/rockbox-bluetooth.txt
MAX_AGE_MIN=120
SPARE_MB=10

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
t=$(mktemp "${TMPDIR:-/tmp}/extras.XXXXXX") || die "no temporary file"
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
BTADDR=
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
--rockbox-bt)
	MODE=bt
	BTADDR=$(printf '%s' "${2:-}" | tr 'abcdef' 'ABCDEF')
	echo "$BTADDR" | grep -Eqx '([0-9A-F]{2}:){5}[0-9A-F]{2}' ||
		{ echo "STOPPED: give the headphones' address, like: sh copy-extras.sh --rockbox-bt 12:34:56:78:9A:BC"; exit 2; }
	;;
*) sed -n '7,15p' "$0"; exit 2 ;;
esac

[ -f "$SUMS" ] || die "SHA256SUMS.txt is not next to this script"
[ -f "$SSUMS" ] || die "sunday-SHA256SUMS.txt is not next to this script"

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

# ---- the lists ------------------------------------------------------------
LIST=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$SUMS")
[ -n "$LIST" ] || die "SHA256SUMS.txt lists no iPod files"
SLIST=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$SSUMS")
[ -n "$SLIST" ] || die "sunday-SHA256SUMS.txt lists no iPod files"
xhash() { echo "$LIST" | awk -v p="$1" '{ h = $1; $1 = ""; sub(/^ /, ""); if ($0 == p) print h }'; }

# Sunday kit file REL: "ok", or why not. With the extras copied, a kit file
# the extras replaced counts when the extras' copy is there and the kit's
# own copy is kept in the extras' save folder.
sunday_state() { # HASH REL
	[ -f "$VOL/$2" ] || { echo "not on the iPod"; return; }
	cur=$(sha "$VOL/$2")
	[ "$cur" = "$1" ] && { echo ok; return; }
	if [ -f "$RECORD" ] && grep -qx "copied $2" "$RECORD" && [ "$cur" = "$(xhash "$2")" ]; then
		s=$(sed -n 's/^saved-in //p' "$RECORD")
		[ -f "$s/$2" ] && [ "$(sha "$s/$2")" = "$1" ] && { echo ok; return; }
	fi
	echo "DIFFERENT from the Sunday kit"
}

if [ "$MODE" = check ]; then
	echo "The Sunday kit:"
	echo "$SLIST" | while read -r h p; do
		st=$(sunday_state "$h" "$p")
		[ "$st" = ok ] && st="same as the kit"
		[ -f "$RECORD" ] && grep -qx "copied $p" "$RECORD" && [ "$st" = "same as the kit" ] &&
			[ "$(sha "$VOL/$p")" != "$h" ] && st="replaced by the extras (the kit's copy is kept)"
		printf '  %-50s %s\n' "$p" "$st"
	done
	echo "The extras:"
	echo "$LIST" | while read -r h p; do
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as the extras"
		else st="DIFFERENT from the extras"; fi
		printf '  %-50s %s\n' "$p" "$st"
	done
	if [ -f "$VOL/$BTREL" ]; then
		printf '  %-50s %s\n' "$BTREL" "there (Rockbox's headphones: $(head -n 1 "$VOL/$BTREL"))"
	fi
	echo "EXTRAS_CHECK_DONE (nothing was changed)"
	exit 0
fi

# ---- the Sunday kit must be there, as copied, on this iPod ----------------
[ -f "$SRECORD" ] || die "the Sunday kit was not copied from this Mac (no $SRECORD). Do the Sunday kit first: sh /path/to/sunday-all/copy-to-ipod.sh"
SVOL=$(sed -n 's/^ipod //p' "$SRECORD")
[ "$SVOL" = "$VOL" ] || die "the Sunday kit was copied to $SVOL, not to $VOL"
echo "Checking the Sunday kit on the iPod..."
bad=$(echo "$SLIST" | while read -r h p; do
	st=$(sunday_state "$h" "$p")
	[ "$st" = ok ] || echo "  $p: $st"
done)
[ -z "$bad" ] || die "the Sunday kit on the iPod does not match its check numbers:
$bad
Put the kit's files back first (sh /path/to/sunday-all/copy-to-ipod.sh, then --check shows every file as same as the kit)."

STAMP=$(date +%Y%m%d-%H%M%S)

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

put_back_or_remove() { # REL
	if grep -qx "was-there $1" "$RECORD"; then
		echo "left     $1 (it was there before the extras)"
	elif [ -f "$OLD/$1" ]; then
		copy_checked "$OLD/$1" "$VOL/$1" "$(sha "$OLD/$1")" || { echo "putting back $1 failed"; return 1; }
		echo "put back $1"
	else
		rm -f "$VOL/$1" || return 1
		echo "removed  $1"
	fi
}

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of an extras copy in $SAVE_TOP; nothing to undo"
	RVOL=$(sed -n 's/^ipod //p' "$RECORD")
	[ "$RVOL" = "$VOL" ] || die "the extras were copied to $RVOL, not to $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	echo "$LIST" | while read -r h p; do
		[ -f "$VOL/$p" ] || continue
		if [ "$(sha "$VOL/$p")" = "$h" ]; then
			put_back_or_remove "$p" || exit 1
		else
			echo "left     $p (not the extras' file)"
		fi
	done || die "undo did not finish"
	bth=$(sed -n 's/^rockbox-bt //p' "$RECORD" | tail -n 1)
	if [ -n "$bth" ] && [ -f "$VOL/$BTREL" ]; then
		if [ "$(sha "$VOL/$BTREL")" = "$bth" ]; then
			put_back_or_remove "$BTREL" || die "undo did not finish"
		else
			echo "left     $BTREL (changed since this script wrote it)"
		fi
	fi
	sed -n 's/^made-dir //p' "$RECORD" | sort -r | while read -r d; do
		rmdir "$VOL/$d" 2>/dev/null && echo "removed  $d/ (it was empty)"
	done
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	bad=$(echo "$SLIST" | while read -r h p; do
		[ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ] || echo "  $p"
	done)
	[ -z "$bad" ] || die "the extras are off, but these Sunday kit files do not match the kit:
$bad"
	echo "Every Sunday kit file on the iPod matches the kit again."
	echo "EXTRAS_UNDO_OK: eject the iPod in Finder."
	exit 0
fi

if [ "$MODE" = bt ]; then
	[ -f "$RECORD" ] || die "copy the extras first (sh copy-extras.sh), then add the headphones"
	t=$(mktemp "${TMPDIR:-/tmp}/extras-bt.XXXXXX") || die "no temporary file"
	printf '%s\n\nMade by copy-extras.sh --rockbox-bt. Only the first line is read.\n' "$BTADDR" > "$t"
	open_save
	if [ -f "$VOL/$BTREL" ] && ! grep -qx "copied $BTREL" "$RECORD"; then
		save_original "$BTREL" || { rm -f "$t"; die "could not save the iPod's $BTREL"; }
		echo "kept     $BTREL (the iPod's copy, in $SAVE)"
	fi
	grep -qx "copied $BTREL" "$RECORD" || echo "copied $BTREL" >> "$RECORD"
	h=$(sha "$t")
	echo "rockbox-bt $h" >> "$RECORD"
	copy_checked "$t" "$VOL/$BTREL" "$h" || { rm -f "$t"; die "writing $BTREL failed"; }
	rm -f "$t"
	sync
	echo "copied   $BTREL ($BTADDR)"
	echo "EXTRAS_ROCKBOX_BT_OK: eject the iPod in Finder."
	exit 0
fi

# ---- copy -----------------------------------------------------------------
echo "Checking the extras' files..."
echo "$LIST" | while read -r h p; do
	[ -f "$KIT/iPod/$p" ] || { echo "missing here: iPod/$p"; exit 1; }
	[ "$(sha "$KIT/iPod/$p")" = "$h" ] || { echo "damaged here: iPod/$p"; exit 1; }
done || die "the extras folder is incomplete or damaged; download it again"

need=$(echo "$LIST" | while read -r h p; do
	[ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ] && continue
	size "$KIT/iPod/$p"
done | awk '{ s += $1 } END { printf "%d\n", s / 1024 }')
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod. The extras need $((need / 1024 + 1)) MB, plus $SPARE_MB MB to spare; the iPod has $((free / 1024)) MB free. Make room (for example take some songs or videos off in Finder), then run this again."
echo "Room:    the extras add $((need / 1024 + 1)) MB; the iPod has $((free / 1024)) MB free"

open_save

# 1. save everything that will be replaced, before anything changes
echo "$LIST" | while read -r h p; do
	[ -f "$VOL/$p" ] || continue
	grep -qx "copied $p" "$RECORD" && continue
	if [ "$(sha "$VOL/$p")" = "$h" ]; then
		grep -qx "was-there $p" "$RECORD" || echo "was-there $p" >> "$RECORD"
		continue
	fi
	save_original "$p" || { echo "could not save $p"; exit 1; }
	echo "kept     $p (the iPod's copy, in $SAVE)"
done || die "saving the iPod's files to $SAVE failed"

# folders the copy makes (removed again by --undo if empty)
echo "$LIST" | while read -r h p; do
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
done || die "copying stopped; the files saved so far are in $SAVE (sh copy-extras.sh --undo takes off what was copied)"
sync
echo "EXTRAS_COPY_OK: eject the iPod in Finder."
