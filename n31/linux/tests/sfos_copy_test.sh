#!/bin/sh
# SPDX-License-Identifier: MIT
# Test of kit/copy-sfos.sh on a stand-in iPod (a plain folder), on top of
# kit/copy-to-ipod.sh (Sunday kit) and kit/copy-extras.sh (extras), with
# small stand-in kits: --check changes nothing, every refusal changes
# nothing, the copy puts linux.bin and the built image there byte for byte
# and keeps the extras' linux.bin on the Mac, and --undo gives back the
# Sunday kit + extras state byte for byte (a folder of the user's own in
# Sailfish/ is left alone). Also with the Android kit on first: the copy
# accepts its linux.bin, the undo puts it back, then copy-android.sh
# --undo still works.
# Usage: sfos_copy_test.sh WORKDIR     SHELLS (default "sh"): shells to use
set -u
T=$(cd "$(dirname "$0")" && pwd)
W=$1
mkdir -p "$W" && W=$(cd "$W" && pwd)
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

standin_kits
a=$K/android-extra
mkdir -p "$a/iPod/iOS" "$a/mac" "$a/images/iPod/Android"
cp "$T/../kit/copy-android.sh" "$a/"
cp "$SUNDAY/SHA256SUMS.txt" "$a/sunday-SHA256SUMS.txt"
cp "$EXTRAS/SHA256SUMS.txt" "$a/extras-SHA256SUMS.txt"
head -c 260000 /dev/urandom > "$a/iPod/iOS/linux.bin"
echo "image script" > "$a/mac/make-android-images.sh"
(cd "$a" && for f in iPod/iOS/linux.bin mac/make-android-images.sh copy-android.sh sunday-SHA256SUMS.txt extras-SHA256SUMS.txt; do
	echo "$(sha "$f")  $f"; done > SHA256SUMS.txt)
head -c 180000 /dev/urandom > "$a/images/iPod/Android/android-2.3.sqfs"
(cd "$a/images" && for f in iPod/Android/android-*.sqfs; do echo "$(sha "$f")  $f"; done > BUILT-SHA256SUMS.txt)
ANDROID=$a
f=$K/sfos-extra
mkdir -p "$f/iPod/iOS" "$f/mac" "$f/images/iPod/Sailfish"
cp "$T/../kit/copy-sfos.sh" "$f/"
cp "$SUNDAY/SHA256SUMS.txt" "$f/sunday-SHA256SUMS.txt"
cp "$EXTRAS/SHA256SUMS.txt" "$f/extras-SHA256SUMS.txt"
cp "$a/SHA256SUMS.txt" "$f/android-SHA256SUMS.txt"
head -c 270000 /dev/urandom > "$f/iPod/iOS/linux.bin"
echo "image script" > "$f/mac/make-sailfish-image.sh"
(cd "$f" && for x in iPod/iOS/linux.bin mac/make-sailfish-image.sh copy-sfos.sh sunday-SHA256SUMS.txt extras-SHA256SUMS.txt android-SHA256SUMS.txt; do
	echo "$(sha "$x")  $x"; done > SHA256SUMS.txt)
# what mac/make-sailfish-image.sh leaves (a stand-in image)
head -c 220000 /dev/urandom > "$f/images/iPod/Sailfish/sailfish.sqfs"
(cd "$f/images" && echo "$(sha iPod/Sailfish/sailfish.sqfs)  iPod/Sailfish/sailfish.sqfs" > BUILT-SHA256SUMS.txt)
SFOS=$f

setup() {
	rm -rf "$W/ipod" "$W/originals" "$W/backups" "$W/kits"
	mkdir -p "$W/kits" "$W/ipod/Apps/iOS.nanoapp" "$W/ipod/iOS" "$W/ipod/iPod_Control/Music/F00"
	cp -R "$SUNDAY" "$W/kits/sunday-all"
	cp -R "$EXTRAS" "$W/kits/extras-all"
	cp -R "$ANDROID" "$W/kits/android-extra"
	cp -R "$SFOS" "$W/kits/sfos-extra"
	echo "old manifest" > "$W/ipod/Apps/iOS.nanoapp/manifest.napp"
	echo "song" > "$W/ipod/iPod_Control/Music/F00/ABCD.mp3"
	mkdir -p "$W/backups/20261129-090000"
	printf '{\n  "made": "20261129-090000",\n  "volume": "%s",\n  "base": "x"\n}\n' "$W/ipod" > "$W/backups/20261129-090000/backup.json"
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
android() { run "$SH" android-extra copy-android.sh "$@"; }
sfos() { run "$SH" sfos-extra copy-sfos.sh "$@"; }
refuse() { # WHAT GREP CMD ARGS...
	what=$1 pat=$2; shift 2
	tree "$W/ipod" > "$W/pre.txt"
	"$@"
	[ "$(rc)" = 1 ] && has "$pat" && tree "$W/ipod" | cmp -s - "$W/pre.txt" \
	  && ok "refused: $what" || { bad "refusal: $what"; cat "$W/out.txt"; }
}

for SH in $SHELLS; do
	echo "== $SH"
	setup
	refuse "before the Sunday kit and the extras" "copy the Sunday kit (copy-to-ipod.sh) and the extras" sfos
	sunday; [ "$(rc)" = 0 ] || { bad "Sunday copy"; cat "$W/out.txt"; }
	refuse "before the extras" "copy-extras.sh) from this Mac first" sfos
	extras; [ "$(rc)" = 0 ] || { bad "extras copy"; cat "$W/out.txt"; }
	tree "$W/ipod" > "$W/extras.txt"
	rm -rf "$W/ipod-extras" && cp -Rp "$W/ipod" "$W/ipod-extras"

	sfos --check
	[ "$(rc)" = 0 ] && has SAILFISH_CHECK_DONE && has "every file as they made it" && has "the extras' copy (no Sailfish tile)" \
	  && ok "check before: kits as made, the extras' linux.bin" || { bad "check before"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/extras.txt" && ok "check changes nothing" || bad "check changed the iPod"

	# refusals
	printf 'x' >> "$W/ipod/iOS/rockbox.bin"
	refuse "an extras file changed" "iOS/rockbox.bin: not as the extras made it" sfos
	extras; tree "$W/ipod" | cmp -s - "$W/extras.txt" || bad "extras not back"
	mv "$W/kits/sfos-extra/images" "$W/images.off"
	refuse "no image built" "no Sailfish image built yet" sfos
	mv "$W/images.off" "$W/kits/sfos-extra/images"
	printf 'x' >> "$W/kits/sfos-extra/images/iPod/Sailfish/sailfish.sqfs"
	refuse "the image changed after it was built" "the image changed after mac/make-sailfish-image.sh made it" sfos
	cp "$SFOS/images/iPod/Sailfish/sailfish.sqfs" "$W/kits/sfos-extra/images/iPod/Sailfish/"
	printf 'x' >> "$W/kits/sfos-extra/iPod/iOS/linux.bin"
	refuse "a damaged kit file" "incomplete or damaged" sfos
	cp "$SFOS/iPod/iOS/linux.bin" "$W/kits/sfos-extra/iPod/iOS/"
	(cd "$W" && IPOD_FREE_KB=300 IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $SH "$W/kits/sfos-extra/copy-sfos.sh") > "$W/out.txt" 2>&1; echo $? > "$W/rc.txt"
	[ "$(rc)" = 1 ] && has "not enough room on the iPod" && tree "$W/ipod" | cmp -s - "$W/extras.txt" \
	  && [ ! -d "$W/originals/sfos-extra" ] && ok "refused: not enough room (nothing changed, nothing saved)" || { bad "room"; cat "$W/out.txt"; }
	touch -t 202601010000 "$W/backups/20261129-090000/backup.json"
	refuse "backup older than 2 hours" "no backup from the last 2 hours" sfos
	touch "$W/backups/20261129-090000/backup.json"
	(cd "$W" && IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" $SH "$W/kits/sfos-extra/copy-sfos.sh") > "$W/out.txt" 2>&1
	[ $? = 1 ] && has "is not a mounted disk" && ok "refused: a plain folder is not the iPod" || bad "mount check"
	sfos --frobnicate
	[ "$(rc)" = 2 ] && has "copy-sfos.sh --check" && ok "unknown option: usage" || bad "usage"

	# the copy
	sfos
	[ "$(rc)" = 0 ] && has SAILFISH_COPY_OK && ok "copied" || { bad "copy"; cat "$W/out.txt"; }
	cmp -s "$SFOS/iPod/iOS/linux.bin" "$W/ipod/iOS/linux.bin" \
	  && cmp -s "$SFOS/images/iPod/Sailfish/sailfish.sqfs" "$W/ipod/Sailfish/sailfish.sqfs" \
	  && ok "linux.bin and the image on the iPod, byte for byte" || bad "files not on the iPod"
	[ -z "$(find "$W/ipod" -name '._*' -o -name '*.part')" ] && ok "no ._ or .part files" || bad "stray files"
	o=$(sed -n 's/^saved-in //p' "$W/originals/sfos-extra/last-copy.txt")
	cmp -s "$o/iOS/linux.bin" "$EXTRAS/iPod/iOS/linux.bin" && ok "the extras' linux.bin kept on the Mac" || bad "original not kept"
	[ "$(cat "$W/ipod/iPod_Control/Music/F00/ABCD.mp3")" = song ] && ok "music left alone" || bad "music touched"
	sfos
	[ "$(rc)" = 0 ] && ! has "copied " && [ "$(grep -c '^same ' "$W/out.txt")" = 2 ] && ok "second copy: all the same" || { bad "second copy"; cat "$W/out.txt"; }
	sfos --check
	has "every file as they made it" && has "same as this kit" && [ "$(grep -c 'same as built on this Mac' "$W/out.txt")" = 1 ] \
	  && ok "check after: kits fine (linux.bin replaced by this kit), images as built" || { bad "check after"; cat "$W/out.txt"; }

	# undo: the Sunday kit + extras state, byte for byte
	sfos --undo
	[ "$(rc)" = 0 ] && has SAILFISH_UNDO_OK && ok "undo" || { bad "undo"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/extras.txt" && diff -r "$W/ipod" "$W/ipod-extras" >/dev/null \
	  && ok "after the undo the iPod is the Sunday kit + extras state, byte for byte" \
	  || { bad "undo left differences"; tree "$W/ipod" | diff "$W/extras.txt" - | head; }
	sfos --undo
	[ "$(rc)" = 1 ] && has "nothing to undo" && ok "second undo refused" || bad "second undo"

	# a Sailfish folder of the user's own stays, with its file
	mkdir -p "$W/ipod/Sailfish" && echo "mine" > "$W/ipod/Sailfish/notes.txt"
	tree "$W/ipod" > "$W/own.txt"
	sfos; sfos --undo
	[ "$(rc)" = 0 ] && tree "$W/ipod" | cmp -s - "$W/own.txt" && ok "own Sailfish/notes.txt and folder left alone by copy + undo" || { bad "own folder"; cat "$W/out.txt"; }
	rm -rf "$W/ipod/Sailfish"

	# with the Android kit on first
	android; [ "$(rc)" = 0 ] || { bad "android copy"; cat "$W/out.txt"; }
	tree "$W/ipod" > "$W/android.txt"
	sfos --check
	has "every file as they made it" && has "the Android kit's copy (no Sailfish tile)" && ok "check: the Android kit's linux.bin accepted" || { bad "check with android"; cat "$W/out.txt"; }
	sfos
	[ "$(rc)" = 0 ] && has SAILFISH_COPY_OK && cmp -s "$SFOS/iPod/iOS/linux.bin" "$W/ipod/iOS/linux.bin" \
	  && cmp -s "$ANDROID/images/iPod/Android/android-2.3.sqfs" "$W/ipod/Android/android-2.3.sqfs" \
	  && ok "copied over the Android kit (its images stay)" || { bad "copy over android"; cat "$W/out.txt"; }
	sfos; [ "$(rc)" = 0 ] && ! has "copied " && ok "second copy over the Android kit: all the same" || { bad "second copy over android"; cat "$W/out.txt"; }
	sfos --undo
	[ "$(rc)" = 0 ] && has SAILFISH_UNDO_OK && tree "$W/ipod" | cmp -s - "$W/android.txt" \
	  && ok "undo: back to the Android kit's state, byte for byte" || { bad "undo over android"; cat "$W/out.txt"; tree "$W/ipod" | diff "$W/android.txt" - | head; }
	android --undo
	[ "$(rc)" = 0 ] && tree "$W/ipod" | cmp -s - "$W/extras.txt" && ok "then copy-android.sh --undo: the extras state" || { bad "android undo"; cat "$W/out.txt"; }
	extras --undo; sunday --undo
	[ "$(rc)" = 0 ] && ok "Sunday kit and extras undo afterwards" || { bad "kit undo"; cat "$W/out.txt"; }
done
if [ $fails = 0 ]; then echo "sfos copy script test: PASS"; else echo "sfos copy script test: FAIL ($fails)"; exit 1; fi
