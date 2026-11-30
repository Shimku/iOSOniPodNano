#!/bin/sh
# SPDX-License-Identifier: MIT
# The Sailfish tile's one copy step, on top of the Sunday kit and the
# extras (copy-extras.sh), with or without the Android kit: plain file
# copies onto the iPod's disk, nothing else. No firmware, no install, no
# restore.
#
#   sh copy-sfos.sh            copy iOS/linux.bin (Linux with the Android and
#                              Sailfish tiles) and the Sailfish image you built
#                              with mac/make-sailfish-image.sh (Sailfish/ folder)
#   sh copy-sfos.sh --check    only look: the Sunday kit, the extras and
#                              this kit's files on the iPod
#   sh copy-sfos.sh --undo     take it off again: the iPod's linux.bin from
#                              before back, the image and the Sailfish folder gone
#
# The Sailfish image is made on this Mac (README.txt): Debian's own armhf
# packages, downloaded from deb.debian.org and checked against the SHA-256
# in mac/debs.lock, plus the parts built from source (mac/nemo-nano.tar.xz).
#
# Before it changes anything it checks:
# - a nano7kit backup (./start nabase backup) finished in the last 2 hours,
#   and the iPod is mounted where that backup found it;
# - the Sunday kit and the extras were copied to this iPod from this Mac
#   (copy-to-ipod.sh, copy-extras.sh), and every one of their files on the
#   iPod matches its check numbers (iOS/linux.bin may also be the Android
#   kit's: this linux.bin has the Android tile too);
# - every file to copy matches its check numbers (SHA256SUMS.txt here,
#   images/BUILT-SHA256SUMS.txt for the image built on this Mac);
# - there is room on the iPod.
# The iPod's iOS/linux.bin is first copied to
# ~/nano7-tests/ipod-originals/sfos-extra/<time>/ and checked.
# Every file copied to the iPod is read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB (pretend
# free space).
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
SUMS="$KIT/SHA256SUMS.txt"
ISUMS="$KIT/images/BUILT-SHA256SUMS.txt"
SSUMS="$KIT/sunday-SHA256SUMS.txt"
XSUMS="$KIT/extras-SHA256SUMS.txt"
ASUMS="$KIT/android-SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/sfos-extra
RECORD="$SAVE_TOP/last-copy.txt"
SRECORD="$ORIG/sunday-all/last-copy.txt"
XRECORD="$ORIG/extras-all/last-copy.txt"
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
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
*) sed -n '8,14p' "$0"; exit 2 ;;
esac

for f in "$SUMS" "$SSUMS" "$XSUMS" "$ASUMS"; do
	[ -f "$f" ] || die "$(basename "$f") is not next to this script"
done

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
ipod_list() { sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$1"; }
LIST=$(ipod_list "$SUMS")
[ -n "$LIST" ] || die "SHA256SUMS.txt lists no iPod files"
ILIST=
[ -f "$ISUMS" ] && ILIST=$(ipod_list "$ISUMS" | grep ' Sailfish/sailfish\.sqfs$')
SLIST=$(ipod_list "$SSUMS")
XLIST=$(ipod_list "$XSUMS")
# the Android kit's linux.bin (it may be on the iPod instead of the extras')
ALIST=$(ipod_list "$ASUMS" | grep ' iOS/linux.bin$')
[ -n "$SLIST" ] && [ -n "$XLIST" ] || die "the Sunday kit's or the extras' check numbers list no iPod files"
ALL=$(printf '%s\n%s\n' "$LIST" "$ILIST" | sed '/^$/d')
hash_in() { echo "$1" | awk -v p="$2" '{ h = $1; $1 = ""; sub(/^ /, ""); if ($0 == p) print h }'; }

# the Sunday kit and the extras on the iPod: each file as its kit made it,
# except iOS/linux.bin when this kit has replaced it (its own copy kept)
base_problems() {
	echo "$SLIST" | while read -r h p; do
		[ -n "$(hash_in "$XLIST" "$p")" ] && continue      # replaced by the extras
		[ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ] || echo "  $p: not as the Sunday kit made it"
	done
	echo "$XLIST" | while read -r h p; do
		cur=missing
		[ -f "$VOL/$p" ] && cur=$(sha "$VOL/$p")
		[ "$cur" = "$h" ] && continue
		[ -n "$(hash_in "$ALIST" "$p")" ] && [ "$cur" = "$(hash_in "$ALIST" "$p")" ] && continue   # the Android kit's
		if [ -n "$(hash_in "$LIST" "$p")" ] && [ -f "$RECORD" ] && grep -qx "copied $p" "$RECORD" &&
			[ "$cur" = "$(hash_in "$LIST" "$p")" ]; then
			s=$(sed -n 's/^saved-in //p' "$RECORD")
			[ -f "$s/$p" ] && { [ "$(sha "$s/$p")" = "$h" ] || [ "$(sha "$s/$p")" = "$(hash_in "$ALIST" "$p")" ]; } && continue
		fi
		echo "  $p: not as the extras made it"
	done
}

if [ "$MODE" = check ]; then
	bad=$(base_problems)
	if [ -z "$bad" ]; then echo "The Sunday kit and the extras: every file as they made it"
	else echo "The Sunday kit and the extras:"; echo "$bad"; fi
	echo "This kit:"
	echo "$LIST" | while read -r h p; do
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as this kit (Linux with the Android and Sailfish tiles)"
		elif [ "$(sha "$VOL/$p")" = "$(hash_in "$XLIST" "$p")" ]; then st="the extras' copy (no Sailfish tile)"
		elif [ "$(sha "$VOL/$p")" = "$(hash_in "$ALIST" "$p")" ]; then st="the Android kit's copy (no Sailfish tile)"
		else st="DIFFERENT from this kit and the extras"; fi
		printf '  %-40s %s\n' "$p" "$st"
	done
	for f in "$VOL"/Sailfish/sailfish.sqfs; do
		[ -f "$f" ] || continue
		p=Sailfish/$(basename "$f")
		h=$(hash_in "$ILIST" "$p")
		if [ -n "$h" ] && [ "$(sha "$f")" = "$h" ]; then st="same as built on this Mac"
		else st="not the one built on this Mac"; fi
		printf '  %-40s %s\n' "$p" "$st"
	done
	[ -n "$ILIST" ] || echo "  (no Sailfish image built yet: sh mac/make-sailfish-image.sh)"
	echo "SAILFISH_CHECK_DONE (nothing was changed)"
	exit 0
fi

# ---- the Sunday kit and the extras must be there, as copied, on this iPod
for r in "$SRECORD" "$XRECORD"; do
	[ -f "$r" ] || die "no $r: copy the Sunday kit (copy-to-ipod.sh) and the extras (copy-extras.sh) from this Mac first"
	[ "$(sed -n 's/^ipod //p' "$r")" = "$VOL" ] || die "$(dirname "$r") was copied to another iPod place than $VOL"
done
echo "Checking the Sunday kit and the extras on the iPod..."
bad=$(base_problems)
[ -z "$bad" ] || die "these files on the iPod are not as the kits made them:
$bad
Put them back first (copy-to-ipod.sh and copy-extras.sh; their --check shows every file the same). If the GBA tile (Part 6) or the 110M (Part 5) is on, take it off first."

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
		echo "left     $1 (it was there before the Sailfish kit)"
	elif [ -f "$OLD/$1" ]; then
		copy_checked "$OLD/$1" "$VOL/$1" "$(sha "$OLD/$1")" || { echo "putting back $1 failed"; return 1; }
		echo "put back $1"
	else
		rm -f "$VOL/$1" || return 1
		echo "removed  $1"
	fi
}

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a Sailfish copy in $SAVE_TOP; nothing to undo"
	RVOL=$(sed -n 's/^ipod //p' "$RECORD")
	[ "$RVOL" = "$VOL" ] || die "the Sailfish kit was copied to $RVOL, not to $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	sed -n 's/^copied //p' "$RECORD" | while read -r p; do
		[ -f "$VOL/$p" ] || continue
		h=$(sed -n "s|^hash \([0-9a-f]*\) $p\$|\1|p" "$RECORD" | tail -n 1)
		if [ -n "$h" ] && [ "$(sha "$VOL/$p")" = "$h" ]; then
			put_back_or_remove "$p" || exit 1
		else
			echo "left     $p (not the file this script copied)"
		fi
	done || die "undo did not finish"
	sed -n 's/^made-dir //p' "$RECORD" | sort -r | while read -r d; do
		rmdir "$VOL/$d" 2>/dev/null && echo "removed  $d/ (it was empty)"
	done
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	bad=$(base_problems)
	[ -z "$bad" ] || die "the Sailfish kit is off, but these files are not as the Sunday kit and the extras made them:
$bad"
	echo "Every Sunday kit and extras file on the iPod matches again (linux.bin: the one from before this kit)."
	echo "SAILFISH_UNDO_OK: eject the iPod in Finder."
	exit 0
fi

# ---- copy -----------------------------------------------------------------
[ -n "$ILIST" ] || die "no Sailfish image built yet. On this Mac: sh $KIT/mac/make-sailfish-image.sh (README.txt, step 1)"
echo "Checking this kit's files..."
echo "$LIST" | while read -r h p; do
	[ -f "$KIT/iPod/$p" ] && [ "$(sha "$KIT/iPod/$p")" = "$h" ] || { echo "missing or damaged here: iPod/$p"; exit 1; }
done || die "the sfos-extra folder is incomplete or damaged; download it again"
echo "$ILIST" | while read -r h p; do
	[ -f "$KIT/images/iPod/$p" ] && [ "$(sha "$KIT/images/iPod/$p")" = "$h" ] || { echo "missing or changed since it was built: images/iPod/$p"; exit 1; }
done || die "the image changed after mac/make-sailfish-image.sh made it; run that again"
src_of() { if [ -f "$KIT/iPod/$1" ]; then echo "$KIT/iPod/$1"; else echo "$KIT/images/iPod/$1"; fi; }

need=$(echo "$ALL" | while read -r h p; do
	[ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ] && continue
	size "$(src_of "$p")"
done | awk '{ s += $1 } END { printf "%d\n", s / 1024 }')
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod. This needs $((need / 1024 + 1)) MB, plus $SPARE_MB MB to spare; the iPod has $((free / 1024)) MB free. Make room, then run this again."
echo "Room:    this adds $((need / 1024 + 1)) MB; the iPod has $((free / 1024)) MB free"

open_save

# 1. save everything that will be replaced, before anything changes
echo "$ALL" | while read -r h p; do
	[ -f "$VOL/$p" ] || continue
	grep -qx "copied $p" "$RECORD" && continue
	if [ "$(sha "$VOL/$p")" = "$h" ]; then
		grep -qx "was-there $p" "$RECORD" || echo "was-there $p" >> "$RECORD"
		continue
	fi
	save_original "$p" || { echo "could not save $p"; exit 1; }
	echo "kept     $p (the iPod's copy, in $SAVE)"
done || die "saving the iPod's files to $SAVE failed"

echo "$ALL" | while read -r h p; do
	d=$(dirname "$p")
	while [ "$d" != . ] && [ ! -d "$VOL/$d" ]; do
		grep -qx "made-dir $d" "$RECORD" || echo "made-dir $d" >> "$RECORD"
		d=$(dirname "$d")
	done
done

# 2. copy, each file under a temporary name first, then read back
echo "$ALL" | while read -r h p; do
	if [ -f "$VOL/$p" ] && [ "$(sha "$VOL/$p")" = "$h" ]; then
		echo "same     $p"
		continue
	fi
	grep -qx "copied $p" "$RECORD" || echo "copied $p" >> "$RECORD"
	echo "hash $h $p" >> "$RECORD"
	copy_checked "$(src_of "$p")" "$VOL/$p" "$h" || { echo "copy of $p failed or reads back wrong"; exit 1; }
	echo "copied   $p"
done || die "copying stopped; the files saved so far are in $SAVE (sh copy-sfos.sh --undo takes off what was copied)"
sync
echo "SAILFISH_COPY_OK: eject the iPod in Finder."
