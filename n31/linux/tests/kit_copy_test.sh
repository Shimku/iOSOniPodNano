#!/bin/sh
# SPDX-License-Identifier: MIT
# Test of kit/copy-to-ipod.sh on a stand-in iPod (a plain folder), with a
# small stand-in kit. Usage: kit_copy_test.sh SCRIPT WORKDIR
# SHELLS (default "sh") lists the shells to run the script with; on the
# Mac it runs under /bin/sh (bash 3.2 in POSIX mode).
set -u
SCRIPT=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
W=$2
SHELLS=${SHELLS:-sh}
fails=0
ok() { echo "  ok: $*"; }
bad() { echo "  FAIL: $*"; fails=$((fails + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
tree() { (cd "$1" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done; find . -type d | LC_ALL=C sort); }

setup() {
	rm -rf "$W" && mkdir -p "$W/kit/iPod/Apps/iOS.nanoapp" "$W/kit/iPod/iOS" \
	  "$W/kit/iPod/Apps/Data/Doom" "$W/kit/iPod/Apps/Data/TinyLLM" "$W/kit/extras/test-screen"
	cp "$SCRIPT" "$W/kit/"
	echo "new manifest" > "$W/kit/iPod/Apps/iOS.nanoapp/manifest.napp"
	echo "new app" > "$W/kit/iPod/Apps/iOS.nanoapp/app.hbapp"
	echo "same icon" > "$W/kit/iPod/Apps/iOS.nanoapp/icon.bin"
	head -c 300000 /dev/urandom > "$W/kit/iPod/iOS/nanort.bin"
	head -c 200000 /dev/urandom > "$W/kit/iPod/iOS/linux.bin"
	head -c 100000 /dev/urandom > "$W/kit/iPod/Apps/Data/Doom/freedoom1.wad"
	head -c 100000 /dev/urandom > "$W/kit/iPod/Apps/Data/TinyLLM/tllm42M-4bit.bin"
	echo "test screen" > "$W/kit/extras/test-screen/nanort.bin"
	(cd "$W/kit" && find iPod extras -type f | LC_ALL=C sort | while read -r f; do
		echo "$(sha "$f")  $f"; done > SHA256SUMS.txt)
	# the iPod: the official app (same icon), an old nanort.bin, music, a
	# TinyLLM folder with the app's model
	mkdir -p "$W/ipod/Apps/iOS.nanoapp" "$W/ipod/iOS" "$W/ipod/iPod_Control/Music" "$W/ipod/Apps/Data/TinyLLM"
	echo "old manifest" > "$W/ipod/Apps/iOS.nanoapp/manifest.napp"
	echo "old app" > "$W/ipod/Apps/iOS.nanoapp/app.hbapp"
	echo "same icon" > "$W/ipod/Apps/iOS.nanoapp/icon.bin"
	echo "settings" > "$W/ipod/Apps/iOS.nanoapp/settings.cfg"
	echo "old nanort" > "$W/ipod/iOS/nanort.bin"
	echo "ios image" > "$W/ipod/iOS/iOS 3.img"
	echo "song" > "$W/ipod/iPod_Control/Music/a.mp3"
	echo "model" > "$W/ipod/Apps/Data/TinyLLM/model.bin"
	# a fresh nano7kit backup of this iPod
	mkdir -p "$W/backups/20261129-090000"
	printf '{\n  "made": "20261129-090000",\n  "volume": "%s",\n  "base": "x"\n}\n' "$W/ipod" > "$W/backups/20261129-090000/backup.json"
	tree "$W/ipod" > "$W/before.txt"
}

run() { # SHELL ARGS...
	s=$1; shift
	(cd "$W" && IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $s "$W/kit/copy-to-ipod.sh" "$@") > "$W/out.txt" 2>&1
	echo $? > "$W/rc.txt"
}
rc() { cat "$W/rc.txt"; }
has() { grep -q "$1" "$W/out.txt"; }

for SH in $SHELLS; do
	echo "== $SH"
	setup
	run "$SH" --check
	[ "$(rc)" = 0 ] && has "not on the iPod" && has SUNDAY_CHECK_DONE && ok "check before" || bad "check before"
	tree "$W/ipod" | cmp -s - "$W/before.txt" && ok "check changes nothing" || bad "check changed the iPod"

	run "$SH"
	[ "$(rc)" = 0 ] && has SUNDAY_COPY_OK && ok "copy" || { bad "copy"; cat "$W/out.txt"; }
	for f in $(cd "$W/kit/iPod" && find . -type f); do
		cmp -s "$W/kit/iPod/$f" "$W/ipod/$f" || bad "not copied: $f"
	done
	[ -z "$(find "$W/ipod" -name '._*' -o -name '*.part')" ] && ok "no ._ or .part files" || bad "stray files"
	[ "$(cat "$W/ipod/Apps/iOS.nanoapp/settings.cfg")" = settings ] && [ -f "$W/ipod/Apps/Data/TinyLLM/model.bin" ] \
	  && [ -f "$W/ipod/iOS/iOS 3.img" ] && ok "other files left alone" || bad "other files touched"
	o=$(ls -d "$W"/originals/sunday-all/2*/ | head -n 1)
	[ "$(cat "$o/iOS/nanort.bin")" = "old nanort" ] && [ "$(cat "$o/Apps/iOS.nanoapp/app.hbapp")" = "old app" ] \
	  && [ ! -f "$o/Apps/iOS.nanoapp/icon.bin" ] && ok "replaced files kept on the Mac" || bad "originals not kept"

	run "$SH"
	[ "$(rc)" = 0 ] && ! has "copied " && [ "$(grep -c '^same ' "$W/out.txt")" = 7 ] && ok "second copy: all the same, nothing copied" || bad "second copy"

	run "$SH" --check
	[ "$(grep -c 'same as the kit' "$W/out.txt")" = 7 ] && ok "check after" || bad "check after"

	run "$SH" --test-screen
	[ "$(rc)" = 0 ] && [ "$(cat "$W/ipod/iOS/nanort.bin")" = "test screen" ] && ok "test screen in" || bad "test screen"
	run "$SH" --check
	has "the test screen" && ok "check sees the test screen" || bad "check test screen"
	run "$SH"
	cmp -s "$W/kit/iPod/iOS/nanort.bin" "$W/ipod/iOS/nanort.bin" && [ "$(cat "$o/iOS/nanort.bin")" = "old nanort" ] \
	  && ok "copy puts the Tiny LLM back, original still kept" || bad "back from test screen"

	run "$SH" --test-screen
	run "$SH" --undo
	[ "$(rc)" = 0 ] && has SUNDAY_UNDO_OK && ok "undo" || { bad "undo"; cat "$W/out.txt"; }
	tree "$W/ipod" | cmp -s - "$W/before.txt" && ok "after undo the iPod is as before, file for file" \
	  || { bad "undo left differences"; tree "$W/ipod" | diff "$W/before.txt" - | head; }
	run "$SH" --undo
	[ "$(rc)" = 1 ] && has "nothing to undo" && ok "second undo refused" || bad "second undo"

	# refusals: each must change nothing
	refuse() { # WHAT GREP ARGS...
		what=$1 pat=$2; shift 2
		tree "$W/ipod" > "$W/pre.txt"
		run "$SH" "$@"
		[ "$(rc)" = 1 ] && has "$pat" && tree "$W/ipod" | cmp -s - "$W/pre.txt" \
		  && ok "refused: $what" || { bad "refusal: $what"; cat "$W/out.txt"; }
	}
	touch -t 202601010000 "$W/backups/20261129-090000/backup.json"
	refuse "backup older than 2 hours" "no backup from the last 2 hours"
	touch "$W/backups/20261129-090000/backup.json"
	sed -i.b 's|"volume": ".*"|"volume": "/Volumes/OTHER"|' "$W/backups/20261129-090000/backup.json"
	refuse "backup of another disk" "no iPod at /Volumes/OTHER"
	(cd "$W" && IPOD_VOLUME="$W/ipod" IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" \
	  $SH "$W/kit/copy-to-ipod.sh") > "$W/out.txt" 2>&1; echo $? > "$W/rc.txt"
	[ "$(rc)" = 1 ] && has "but the backup was made from" && ok "refused: iPod not where the backup found it" || bad "volume mismatch"
	mv "$W/backups/20261129-090000/backup.json.b" "$W/backups/20261129-090000/backup.json"
	rm -rf "$W/backups"
	refuse "no backups at all" "no nano7kit backups found"
	setup
	printf 'x' >> "$W/kit/iPod/iOS/linux.bin"
	refuse "damaged kit file" "the kit is incomplete or damaged"
	setup
	rm -rf "$W/ipod/iOS"
	refuse "no iPod (no iOS folder)" "no iPod at"
	setup
	(cd "$W" && IPOD_ORIGINALS="$W/originals" NABASE_BACKUPS="$W/backups" $SH "$W/kit/copy-to-ipod.sh") > "$W/out.txt" 2>&1
	[ $? = 1 ] && has "is not a mounted disk" && ok "refused: a plain folder is not the iPod" || bad "mount check"
	run "$SH" --frobnicate
	[ "$(rc)" = 2 ] && has "copy-to-ipod.sh --check" && ok "unknown option: usage" || bad "usage"
done
if [ $fails = 0 ]; then echo "kit copy script test: PASS"; else echo "kit copy script test: FAIL ($fails)"; exit 1; fi
