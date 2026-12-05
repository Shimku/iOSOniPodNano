#!/bin/sh
# Host test of kit/copy-android-images.sh on a plain folder standing in for
# the iPod (no iPod): the backup gate, no images built, a changed image, no
# room, copy (one image replaced and kept on the Mac, one new, one already
# the same, one not built here left alone; an app into Android/apps next to
# one of your own, left alone), linux.bin untouched, second copy
# refused, --check, --undo back to exactly what was there, a foreign file
# left by --undo. Runs with sh, dash and bash --posix if they are there.
#   sh tests/android_images_copy_test.sh
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
SCRIPT="$HERE/kit/copy-android-images.sh"
T=$(mktemp -d "${TMPDIR:-/tmp}/andimg-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if [ "$1" = 0 ]; then pass=$((pass + 1)); echo "ok   $2"; else fail=$((fail + 1)); echo "FAIL $2"; fi; }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
snapshot() { ( cd "$1" && find . -type f | sort | while read -r f; do echo "$(sha "$f") $f"; done ); }

run_with() {
	sh_name=$*
	W="$T/$(echo "$sh_name" | tr ' /' '__')"
	K="$W/kit"; V="$W/ipod"
	mkdir -p "$K/mac" "$V/iOS" "$V/Apps" "$V/Android" "$W/orig"
	cp "$SCRIPT" "$K/"
	printf 'tiles linux\n' > "$V/iOS/linux.bin"
	printf '%s  iPod/iOS/linux.bin\n' "$(sha "$V/iOS/linux.bin")" > "$K/tiles-SHA256SUMS.txt"
	echo os-tiles-5 > "$K/tiles-NAME.txt"
	printf 'old 2.3\n' > "$V/Android/android-2.3.sqfs"
	printf 'same 1.6\n' > "$V/Android/android-1.6.sqfs"
	printf 'old 4.4 not built here\n' > "$V/Android/android-4.4.sqfs"
	mkdir -p "$V/Android/apps"; printf 'my own app\n' > "$V/Android/apps/Mine.apk"
	before=$(snapshot "$V")
	export IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/orig" NABASE_BACKUPS="$W/backups" IPOD_VOLUME="$V"
	S="$K/copy-android-images.sh"
	out=$($sh_name "$S" 2>&1); echo "$out" | grep -q "no nano7kit backups"; ok $? "$sh_name: refuses without a backup"
	mkdir -p "$W/backups/b1"
	printf '{\n  "made": "x",\n  "volume": "%s",\n  "base": "nanoapps"\n}\n' "$V" > "$W/backups/b1/backup.json"
	out=$($sh_name "$S" 2>&1); echo "$out" | grep -q "no images built yet"; ok $? "$sh_name: refuses with no images built"
	mkdir -p "$K/images/iPod/Android"
	printf 'new 2.3\n' > "$K/images/iPod/Android/android-2.3.sqfs"
	printf 'new 2.2\n' > "$K/images/iPod/Android/android-2.2.sqfs"
	printf 'same 1.6\n' > "$K/images/iPod/Android/android-1.6.sqfs"
	mkdir -p "$K/images/iPod/Android/apps"; printf 'frozen bubble\n' > "$K/images/iPod/Android/apps/FrozenBubble.apk"
	( cd "$K/images" && for f in iPod/Android/*.sqfs iPod/Android/apps/*.apk; do echo "$(sha "$f")  $f"; done ) > "$K/images/BUILT-SHA256SUMS.txt"
	printf 'x' >> "$K/images/iPod/Android/android-2.2.sqfs"
	out=$($sh_name "$S" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q "changed or is missing" && [ "$(snapshot "$V")" = "$before" ]; ok $? "$sh_name: refuses a changed image, iPod untouched"
	printf 'new 2.2\n' > "$K/images/iPod/Android/android-2.2.sqfs"
	out=$(IPOD_FREE_KB=1 $sh_name "$S" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q "not enough room" && [ "$(snapshot "$V")" = "$before" ]; ok $? "$sh_name: refuses with no room, iPod untouched"
	out=$($sh_name "$S" --check 2>&1); r=$?
	echo "$out" | grep -q "ANDROID_IMAGES_CHECK_DONE" && echo "$out" | grep -q "os-tiles-5's" && echo "$out" | grep -q "android-4.4.sqfs .*left alone" &&
		echo "$out" | grep -q "Android/apps/Mine.apk .*yours" && echo "$out" | grep -q "Android/apps/FrozenBubble.apk .*not on the iPod" &&
		[ "$(snapshot "$V")" = "$before" ]; ok $? "$sh_name: --check sees os-tiles-5's linux.bin, the image not built here and your own app, changes nothing"
	out=$($sh_name "$S" 2>&1); r=$?
	echo "$out" | grep -q "ANDROID_IMAGES_COPY_OK"; ok $(( r + $? )) "$sh_name: copy ends with ANDROID_IMAGES_COPY_OK"
	good=0
	while read -r h f; do [ "$(sha "$V/${f#iPod/}")" = "$h" ] || good=1; done < "$K/images/BUILT-SHA256SUMS.txt"
	ok $good "$sh_name: every built image on the iPod, read back right"
	echo "$out" | grep -q "same     Android/android-1.6.sqfs"; ok $? "$sh_name: an image already the same is not copied again"
	s=$(ls -d "$W/orig/android-images-6"/2*/ | head -n 1)
	[ "$(cat "$s/Android/android-2.3.sqfs")" = "old 2.3" ]; ok $? "$sh_name: the replaced 2.3 image kept on the Mac"
	[ "$(cat "$V/iOS/linux.bin")" = "tiles linux" ] && [ "$(cat "$V/Android/android-4.4.sqfs")" = "old 4.4 not built here" ]; ok $? "$sh_name: linux.bin and the image not built here untouched"
	[ "$(cat "$V/Android/apps/FrozenBubble.apk")" = "frozen bubble" ] && [ "$(cat "$V/Android/apps/Mine.apk")" = "my own app" ]; ok $? "$sh_name: the app copied into Android/apps, your own app there untouched"
	[ -z "$(find "$V" -name '*.part')" ]; ok $? "$sh_name: no temporary files left"
	out=$($sh_name "$S" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q "already copied"; ok $? "$sh_name: a second copy is refused"
	out=$($sh_name "$S" --undo 2>&1); r=$?
	echo "$out" | grep -q "ANDROID_IMAGES_UNDO_OK" && [ "$(snapshot "$V")" = "$before" ]; ok $(( r + $? )) "$sh_name: --undo puts back exactly what was there"
	out=$($sh_name "$S" --undo 2>&1); echo "$out" | grep -q "nothing to undo"; ok $? "$sh_name: a second --undo does nothing"
	$sh_name "$S" >/dev/null 2>&1
	printf 'someone else\n' > "$V/Android/android-2.2.sqfs"
	out=$($sh_name "$S" --undo 2>&1)
	echo "$out" | grep -q "left     Android/android-2.2.sqfs" && [ "$(cat "$V/Android/android-2.2.sqfs")" = "someone else" ]; ok $? "$sh_name: --undo leaves a file it did not copy"
	printf 'other linux\n' > "$V/iOS/linux.bin"; rm -rf "$W/orig/android-images-6"
	out=$($sh_name "$S" 2>&1); r=$?
	echo "$out" | grep -q "not os-tiles-5's" && echo "$out" | grep -q "ANDROID_IMAGES_COPY_OK"; ok $(( r + $? )) "$sh_name: another linux.bin: says so and still copies"
	unset IPOD_TEST_DIR IPOD_ORIGINALS NABASE_BACKUPS IPOD_VOLUME
}

run_with sh
command -v dash >/dev/null 2>&1 && run_with dash
command -v bash >/dev/null 2>&1 && run_with bash --posix
echo "$pass passed, $fail failed"
[ $fail = 0 ]
