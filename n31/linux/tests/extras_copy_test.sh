#!/bin/sh
# SPDX-License-Identifier: MIT
# Test of kit/copy-extras.sh together with kit/copy-to-ipod.sh on a
# stand-in iPod (a plain folder): the Sunday kit, then the extras, undo the
# extras (the iPod must be the Sunday kit again, byte for byte), undo the
# Sunday kit (the iPod must be as at the start, byte for byte), and every
# refusal changes nothing.
# Usage: extras_copy_test.sh WORKDIR [SUNDAY_KIT EXTRAS_KIT]
# Without the two kit folders it makes small stand-in kits from kit/.
# SHELLS (default "sh") lists the shells to run the scripts with.
set -u
T=$(cd "$(dirname "$0")" && pwd)
W=$1
SUNDAY=${2:-}
EXTRAS=${3:-}
SHELLS=${SHELLS:-sh}
fails=0
ok() { echo "  ok: $*"; }
bad() { echo "  FAIL: $*"; fails=$((fails + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
tree() { (cd "$1" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $(wc -c < "$f" | tr -d ' ') $f"; done; find . -type d | LC_ALL=C sort); }
sums() { (cd "$1" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do echo "$(sha "$f")  $f"; done > SHA256SUMS.txt); }

standin_kits() {
	K=$W/standin
	rm -rf "$K" && mkdir -p "$K"
	s=$K/sunday-all
	mkdir -p "$s/iPod/Apps/iOS.nanoapp" "$s/iPod/iOS" "$s/iPod/Apps/Data/Doom" "$s/iPod/Apps/Data/TinyLLM" "$s/extras/test-screen"
	cp "$T/../kit/copy-to-ipod.sh" "$s/"
	echo "kit manifest" > "$s/iPod/Apps/iOS.nanoapp/manifest.napp"
	echo "kit app" > "$s/iPod/Apps/iOS.nanoapp/app.hbapp"
	echo "same icon" > "$s/iPod/Apps/iOS.nanoapp/icon.bin"
	head -c 300000 /dev/urandom > "$s/iPod/iOS/nanort.bin"
	head -c 200000 /dev/urandom > "$s/iPod/iOS/linux.bin"
	head -c 100000 /dev/urandom > "$s/iPod/Apps/Data/Doom/freedoom1.wad"
	head -c 100000 /dev/urandom > "$s/iPod/Apps/Data/TinyLLM/tllm42M-4bit.bin"
	echo "test screen" > "$s/extras/test-screen/nanort.bin"
	(cd "$s" && find iPod extras -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f")  $f"; done > SHA256SUMS.txt)
	x=$K/extras-all
	mkdir -p "$x/iPod/Apps/iOS.nanoapp" "$x/iPod/iOS" "$x/iPod/Apps/Data/Quake/LibreQuake" \
	  "$x/iPod/Apps/Data/ScummVM/sky" "$x/iPod/Apps/Data/ScummVM/engine-data" "$x/mac" "$x/LICENSES"
	cp "$T/../kit/copy-extras.sh" "$x/"
	cp "$s/SHA256SUMS.txt" "$x/sunday-SHA256SUMS.txt"
	echo "rockbox manifest" > "$x/iPod/Apps/iOS.nanoapp/manifest.napp"
	echo "rockbox app" > "$x/iPod/Apps/iOS.nanoapp/app.hbapp"
	echo "same icon" > "$x/iPod/Apps/iOS.nanoapp/icon.bin"
	head -c 250000 /dev/urandom > "$x/iPod/iOS/linux.bin"
	head -c 150000 /dev/urandom > "$x/iPod/iOS/rockbox.bin"
	head -c 120000 /dev/urandom > "$x/iPod/Apps/Data/Quake/LibreQuake/pak0.pak"
	head -c 120000 /dev/urandom > "$x/iPod/Apps/Data/Quake/LibreQuake/pak1.pak"
	head -c 90000 /dev/urandom > "$x/iPod/Apps/Data/ScummVM/sky/sky.dsk"
	echo "readme" > "$x/iPod/Apps/Data/ScummVM/sky/readme.txt"
	echo "cpt" > "$x/iPod/Apps/Data/ScummVM/engine-data/sky.cpt"
	echo "helper" > "$x/mac/nano-usb-log.sh"
	echo "licence" > "$x/LICENSES/x.txt"
	sums "$x"
	SUNDAY=$s EXTRAS=$x
}

setup() {
	rm -rf "$W/ipod" "$W/originals" "$W/backups" "$W/kits"
	mkdir -p "$W/kits"
	cp -R "$SUNDAY" "$W/kits/sunday-all"
	cp -R "$EXTRAS" "$W/kits/extras-all"
	# the iPod: the official app (same icon), an old nanort.bin, music, the
	# user's own Quake data, and an old rockbox.bin of the user's own
	mkdir -p "$W/ipod/Apps/iOS.nanoapp" "$W/ipod/iOS" "$W/ipod/iPod_Control/Music/F00" \
	  "$W/ipod/Apps/Data/TinyLLM" "$W/ipod/Apps/Data/Quake/id1"
	echo "old manifest" > "$W/ipod/Apps/iOS.nanoapp/manifest.napp"
	echo "old app" > "$W/ipod/Apps/iOS.nanoapp/app.hbapp"
	cp "$SUNDAY/iPod/Apps/iOS.nanoapp/icon.bin" "$W/ipod/Apps/iOS.nanoapp/icon.bin"
	echo "settings" > "$W/ipod/Apps/iOS.nanoapp/settings.cfg"
	echo "old nanort" > "$W/ipod/iOS/nanort.bin"
	echo "old rockbox" > "$W/ipod/iOS/rockbox.bin"
	echo "ios image" > "$W/ipod/iOS/iOS 3.img"
	echo "song" > "$W/ipod/iPod_Control/Music/F00/ABCD.mp3"
	echo "model" > "$W/ipod/Apps/Data/TinyLLM/model.bin"
	echo "own pak" > "$W/ipod/Apps/Data/Quake/id1/pak0.pak"
	mkdir -p "$W/backups/20261129-090000"
	printf '{\n  "made": "20261129-090000",\n  "volume": "%s",\n  "base": "x"\n}\n' "$W/ipod" > "$W/backups/20261129-090000/backup.json"
	rm -rf "$W/ipod-start" && cp -Rp "$W/ipod" "$W/ipod-start"
	tree "$W/ipod" > "$W/start.txt"
}

run() { # SHELL KIT SCRIPT ARGS...
	s=$1 k=$2 sc=$3; shift 3
	(cd "$W" && IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $s "$W/kits/$k/$sc" "$@") > "$W/out.txt" 2>&1
	echo $? > "$W/rc.txt"
}
rc() { cat "$W/rc.txt"; }
has() { grep -q "$1" "$W/out.txt"; }
sunday() { run "$SH" sunday-all copy-to-ipod.sh "$@"; }
extras() { run "$SH" extras-all copy-extras.sh "$@"; }
refuse() { # WHAT GREP CMD ARGS...
	what=$1 pat=$2; shift 2
	tree "$W/ipod" > "$W/pre.txt"
	"$@"
	[ "$(rc)" = 1 ] && has "$pat" && tree "$W/ipod" | cmp -s - "$W/pre.txt" \
	  && ok "refused: $what" || { bad "refusal: $what"; cat "$W/out.txt"; }
}
xfiles() { sed -n 's/^[0-9a-f]\{64\}  iPod\///p' "$W/kits/extras-all/SHA256SUMS.txt"; }

[ -n "$SUNDAY" ] || standin_kits
SUNDAY=$(cd "$SUNDAY" && pwd)
EXTRAS=$(cd "$EXTRAS" && pwd)

for SH in $SHELLS; do
	echo "== $SH"
	setup
	refuse "extras before the Sunday kit" "the Sunday kit was not copied from this Mac" extras

	sunday
	[ "$(rc)" = 0 ] && has SUNDAY_COPY_OK && ok "Sunday kit copied" || { bad "Sunday copy"; cat "$W/out.txt"; }
	tree "$W/ipod" > "$W/sunday.txt"
	rm -rf "$W/ipod-sunday" && cp -Rp "$W/ipod" "$W/ipod-sunday"

	extras --check
	[ "$(rc)" = 0 ] && has EXTRAS_CHECK_DONE && [ "$(grep -c 'same as the kit' "$W/out.txt")" = "$(grep -c '  iPod/' "$W/kits/extras-all/sunday-SHA256SUMS.txt")" ] \
	  && has "not on the iPod" && ok "check before: the Sunday kit all same, extras not there" || { bad "check before"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/sunday.txt" && ok "check changes nothing" || bad "check changed the iPod"

	# the Sunday kit must match: a changed kit file, the test screen
	cp "$W/ipod/Apps/Data/Doom/freedoom1.wad" "$W/wad.keep"
	printf 'x' >> "$W/ipod/Apps/Data/Doom/freedoom1.wad"
	refuse "a Sunday kit file changed" "does not match its check numbers" extras
	has "Apps/Data/Doom/freedoom1.wad: DIFFERENT" || bad "the refusal names the file"
	cp "$W/wad.keep" "$W/ipod/Apps/Data/Doom/freedoom1.wad"
	rm "$W/ipod/Apps/Data/TinyLLM/tllm42M-4bit.bin"
	refuse "a Sunday kit file missing" "tllm42M-4bit.bin: not on the iPod" extras
	sunday
	sunday --test-screen
	refuse "the test screen in place of nanort.bin" "iOS/nanort.bin: DIFFERENT" extras
	sunday
	tree "$W/ipod" | cmp -s - "$W/sunday.txt" && ok "Sunday kit back in place" || bad "Sunday kit not back"
	sed -i.b "s|^ipod .*|ipod /Volumes/OTHER|" "$W/originals/sunday-all/last-copy.txt"
	refuse "the Sunday kit was copied to another iPod" "the Sunday kit was copied to /Volumes/OTHER" extras
	mv "$W/originals/sunday-all/last-copy.txt.b" "$W/originals/sunday-all/last-copy.txt"

	# room on the iPod
	(cd "$W" && IPOD_FREE_KB=2000 IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $SH "$W/kits/extras-all/copy-extras.sh") > "$W/out.txt" 2>&1; echo $? > "$W/rc.txt"
	[ "$(rc)" = 1 ] && has "not enough room on the iPod. The extras need" && tree "$W/ipod" | cmp -s - "$W/sunday.txt" \
	  && [ ! -d "$W/originals/extras-all" ] && ok "refused: not enough room (nothing changed, nothing saved)" || { bad "room"; cat "$W/out.txt"; }

	# damaged extras file
	printf 'x' >> "$W/kits/extras-all/iPod/iOS/rockbox.bin"
	refuse "damaged extras file" "the extras folder is incomplete or damaged" extras
	cp "$EXTRAS/iPod/iOS/rockbox.bin" "$W/kits/extras-all/iPod/iOS/rockbox.bin"

	# the copy
	extras
	[ "$(rc)" = 0 ] && has EXTRAS_COPY_OK && ok "extras copied" || { bad "extras copy"; cat "$W/out.txt"; }
	xfiles | while read -r f; do cmp -s "$W/kits/extras-all/iPod/$f" "$W/ipod/$f" || echo "$f"; done > "$W/miss.txt"
	[ ! -s "$W/miss.txt" ] && ok "every extras file on the iPod, byte for byte" || bad "not copied: $(cat "$W/miss.txt")"
	[ -z "$(find "$W/ipod" -name '._*' -o -name '*.part')" ] && ok "no ._ or .part files" || bad "stray files"
	[ "$(cat "$W/ipod/Apps/iOS.nanoapp/settings.cfg")" = settings ] && [ "$(cat "$W/ipod/Apps/Data/Quake/id1/pak0.pak")" = "own pak" ] \
	  && [ -f "$W/ipod/iOS/iOS 3.img" ] && ok "other files left alone" || bad "other files touched"
	o=$(sed -n 's/^saved-in //p' "$W/originals/extras-all/last-copy.txt")
	cmp -s "$o/iOS/linux.bin" "$SUNDAY/iPod/iOS/linux.bin" && cmp -s "$o/Apps/iOS.nanoapp/app.hbapp" "$SUNDAY/iPod/Apps/iOS.nanoapp/app.hbapp" \
	  && [ "$(cat "$o/iOS/rockbox.bin")" = "old rockbox" ] && [ ! -f "$o/Apps/iOS.nanoapp/icon.bin" ] \
	  && ok "replaced files kept on the Mac (the kit's linux.bin and app, the old rockbox.bin)" || bad "originals not kept"
	has "^Room:" && ok "says how much room: $(grep '^Room:' "$W/out.txt" | sed 's/^Room: *//')" || bad "no room line"

	extras
	[ "$(rc)" = 0 ] && ! has "copied " && [ "$(grep -c '^same ' "$W/out.txt")" = "$(xfiles | wc -l | tr -d ' ')" ] \
	  && ok "second copy: all the same, nothing copied" || { bad "second copy"; cat "$W/out.txt"; }
	extras --check
	[ "$(grep -c 'same as the extras' "$W/out.txt")" = "$(xfiles | wc -l | tr -d ' ')" ] && has "replaced by the extras" \
	  && ! has DIFFERENT && ok "check after: extras same, the kit's replaced files kept" || { bad "check after"; cat "$W/out.txt"; }
	sunday --check
	has "iOS/linux.bin *DIFFERENT from the kit" && ok "the Sunday check sees the extras' linux.bin" || bad "sunday check"

	# Rockbox's headphones file
	extras --rockbox-bt 12:34:56
	[ "$(rc)" = 2 ] && [ ! -f "$W/ipod/iOS/rockbox-bluetooth.txt" ] && ok "refused: a bad address" || bad "bad address"
	extras --rockbox-bt 12:34:56:78:9a:bc
	[ "$(rc)" = 0 ] && [ "$(head -n 1 "$W/ipod/iOS/rockbox-bluetooth.txt")" = "12:34:56:78:9A:BC" ] && has EXTRAS_ROCKBOX_BT_OK \
	  && ok "rockbox-bluetooth.txt written" || { bad "rockbox-bt"; cat "$W/out.txt"; }
	extras --rockbox-bt 12:34:56:78:9A:BD
	[ "$(head -n 1 "$W/ipod/iOS/rockbox-bluetooth.txt")" = "12:34:56:78:9A:BD" ] && ok "and changed" || bad "rockbox-bt again"

	# refusals with the extras in place
	touch -t 202601010000 "$W/backups/20261129-090000/backup.json"
	refuse "backup older than 2 hours" "no backup from the last 2 hours" extras --undo
	touch "$W/backups/20261129-090000/backup.json"
	(cd "$W" && IPOD_VOLUME="$W/ipod-sunday" IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $SH "$W/kits/extras-all/copy-extras.sh" --undo) > "$W/out.txt" 2>&1; echo $? > "$W/rc.txt"
	[ "$(rc)" = 1 ] && has "but the backup was made from" && ok "refused: another iPod than the backup's" || bad "volume mismatch"
	(cd "$W" && IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" $SH "$W/kits/extras-all/copy-extras.sh") > "$W/out.txt" 2>&1
	[ $? = 1 ] && has "is not a mounted disk" && ok "refused: a plain folder is not the iPod" || bad "mount check"
	mv "$W/backups" "$W/backups.off"
	refuse "no backups at all" "no nano7kit backups found" extras
	mv "$W/backups.off" "$W/backups"
	extras --frobnicate
	[ "$(rc)" = 2 ] && has "copy-extras.sh --check" && ok "unknown option: usage" || bad "usage"

	# undo the extras: the Sunday kit again, byte for byte
	extras --undo
	[ "$(rc)" = 0 ] && has EXTRAS_UNDO_OK && has "matches the kit again" && ok "extras undo" || { bad "extras undo"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/sunday.txt" && diff -r "$W/ipod" "$W/ipod-sunday" >/dev/null \
	  && ok "after the extras' undo the iPod is the Sunday kit state, byte for byte" \
	  || { bad "extras undo left differences"; tree "$W/ipod" | diff "$W/sunday.txt" - | head; }
	extras --undo
	[ "$(rc)" = 1 ] && has "nothing to undo" && ok "second undo refused" || bad "second undo"

	# copy and undo once more (a second round must work the same)
	extras; extras --undo
	tree "$W/ipod" | cmp -s - "$W/sunday.txt" && ok "second round: copy, undo, the Sunday kit state again" || bad "second round"

	# undo the Sunday kit: as at the start, byte for byte
	sunday --undo
	[ "$(rc)" = 0 ] && has SUNDAY_UNDO_OK && ok "Sunday undo" || { bad "Sunday undo"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/start.txt" && diff -r "$W/ipod" "$W/ipod-start" >/dev/null \
	  && ok "after both undos the iPod is as at the start, byte for byte" \
	  || { bad "undo left differences"; tree "$W/ipod" | diff "$W/start.txt" - | head; }
	refuse "extras after the Sunday kit's undo" "the Sunday kit was not copied from this Mac" extras
done
if [ $fails = 0 ]; then echo "extras copy script test: PASS"; else echo "extras copy script test: FAIL ($fails)"; exit 1; fi
