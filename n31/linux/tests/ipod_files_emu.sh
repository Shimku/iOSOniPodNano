#!/bin/sh
# NanoEmu test: Linux sees the iPod's files with the map the iOS app makes
# (NanoApps apps/ios/ios.c, run on this computer by tests/app_volmap.py),
# for both disk layouts (volume at FTL block 0xc140, Apple's layout, and
# 0xb8ab, a disk restored with wInd3x restore --full) and for a volume in
# more pieces than the v1 map holds (v3 map), at both memory levels; and
# that without a map the home screen says why.
# Usage: tests/ipod_files_emu.sh BUNDLE_62MB BUNDLE_58MB QEMU WORKDIR NANOAPPS_IOS_C WAD MODEL
set -u
B62=$(realpath "$1"); B58=$(realpath "$2"); Q=$(realpath "$3"); mkdir -p "$4"; W=$(realpath "$4")
A=$(realpath "$5"); WAD=$(realpath "$6"); M=$(realpath "$7")
T=$(realpath "$(dirname "$0")")
fail=0
say() { echo "  $*"; }
bad() { echo "  FAIL: $*"; fail=1; }
if pgrep -x qemu-system-arm >/dev/null; then echo "another NanoEmu is running: not starting"; exit 2; fi

boot() {	# name bundle storedir map commands...
	bn=$1; bb=$2; bd=$3; bm=$4; shift 4
	: > "$W/$bn.in"
	sha256sum "$bd/store.bin" > "$W/$bn.store.sha"
	(cd "$W" && exec env NANO7_FMC_TRACE="$W/$bn.fmc" NANO7_CTL_FILE="$W/$bn.in" timeout -s KILL 240 "$Q" \
	  -M nano7,entry=0x0a000000,cpsr=0xd3,nand-store="$bd/store.bin" \
	  -device loader,file="$bb",addr=0x0a000000,force-raw=on \
	  -device loader,file="$bm",addr=0x0be80000,force-raw=on \
	  -display none > "$W/$bn.log" 2>&1) &
	pid=$!
	i=0; until grep -aq 'launcher: ready' "$W/$bn.log" || [ $i -ge 150 ]; do sleep 1; i=$((i+1)); done
	sleep 3
	for c in "$@"; do printf '%s\n' "$c" >> "$W/$bn.in"; done
	printf 'echo TEST""_END\n' >> "$W/$bn.in"
	i=0; until grep -aq 'TEST_END' "$W/$bn.log" || [ $i -ge 120 ]; do sleep 1; i=$((i+1)); done
	kill $pid 2>/dev/null; wait $pid 2>/dev/null
	grep -av 'nano7-fmc\|nano7-touch' "$W/$bn.log" > "$W/$bn.out"
	sha256sum -c --quiet "$W/$bn.store.sha" || bad "$bn: the flash store file changed"
	others=$(awk '$2=="W" && $3=="008"{print substr($4,7)}' "$W/$bn.fmc" | sort -u | grep -v -x -e 0a -e 37 -e 77 -e 79 -e 7a -e 7d -e 90 | tr '\n' ' ')
	[ -z "$others" ] || bad "$bn: non-read flash commands: $others"
	rm -f "$W/$bn.fmc"
}

MOUNTED='grep -q "nanda /mnt/ipod vfat ro" /proc/mounts && echo MOUNT""_OK'
SUMS='cd /mnt/ipod && find . -type f -exec sha256sum {} \; | sed "s#  \./#  #" | sort -k2 | sed "s/^/SUM /"; cd /'
for cfg in "c140:0xc140:48" "b8ab:0xb8ab:48" "b8ab-frag:0xb8ab:160:--frag" "c140-frag:0xc140:160:--frag"; do
	n=$(echo $cfg | cut -d: -f1); base=$(echo $cfg | cut -d: -f2); mb=$(echo $cfg | cut -d: -f3); fr=$(echo $cfg | cut -d: -f4)
	python3 "$T/nand_store.py" "$W/$n" --seed 7 --ftl-base $base --mb $mb $fr --model "$M" \
	  --add "$WAD=Apps/Data/Doom/freedoom1.wad" > "$W/$n.store.txt" 2>&1 || { bad "$n: store"; continue; }
	python3 "$T/app_volmap.py" "$A" "$W/$n" "$W/$n/appmap.bin" > "$W/$n.volmap" 2>&1 || { bad "$n: app map: $(tail -1 "$W/$n.volmap")"; continue; }
	say "$n: $(tail -1 "$W/$n.volmap")"
	for lv in 62 58; do
		eval b=\$B$lv
		boot "$n-$lv" "$b" "$W/$n" "$W/$n/appmap.bin" "$MOUNTED" "$SUMS" 'cat /tmp/ipod-why 2>/dev/null || echo NO""_WHY' \
		  'dmesg | grep -i "storage map\|nanda"'
		grep '^SUM ' "$W/$n-$lv.out" | sed 's/^SUM //; s/\r$//' > "$W/$n-$lv.sums"
		if grep -q MOUNT_OK "$W/$n-$lv.out" && sort -k2 "$W/$n/files.sha256" | cmp -s - "$W/$n-$lv.sums" &&
		   grep -q NO_WHY "$W/$n-$lv.out"; then
			say "$n, $lv MB: mounted, all $(wc -l < "$W/$n-$lv.sums") files identical ($(grep -a 'storage map v' "$W/$n-$lv.out" | head -1 | sed 's/.*: storage/storage/' | tr -d '\r'))"
		else
			bad "$n, $lv MB: not mounted or files differ"
		fi
	done
done

# no map, and the app's "why" record: the home screen line and the log
mkdir -p "$W/why"; cp "$W/c140/store.bin" "$W/why/"
head -c 8192 /dev/zero > "$W/why/none.bin"
python3 -c "
import struct
r = struct.pack('<16I', 0x4531334e, 1, 5, 65392, 1064, 2, 2, 4, 1, 4, 8, 11, 4, 8, 0xb8ab, 0xb86b)
open('$W/why/n31e.bin', 'wb').write(r.ljust(8192, b'\0'))"
boot none-62 "$B62" "$W/why" "$W/why/none.bin" 'cat /tmp/ipod-why' 'ls /dev/nanda || echo NO""_DEVICE'
grep -q 'no map from the iOS app' "$W/none-62.out" && grep -q NO_DEVICE "$W/none-62.out" \
  && say "none: no device, home screen: '$(grep -a 'no map from' "$W/none-62.out" | tail -1 | tr -d '\r')'" || bad "none"
boot why-62 "$B62" "$W/why" "$W/why/n31e.bin" 'cat /tmp/ipod-why' 'cat /tmp/ipod-why.log' 'ls /dev/nanda || echo NO""_DEVICE'
grep -q 'disk in too many pieces' "$W/why-62.out" && grep -q 'stopped at step 5' "$W/why-62.out" && grep -q NO_DEVICE "$W/why-62.out" \
  && say "why: '$(grep -a 'stopped at step' "$W/why-62.out" | tail -1 | sed 's/.*nand[^:]*: //' | tr -d '\r')'" || bad "why"

if [ $fail -eq 0 ]; then echo "iPod files NanoEmu test: PASS"; else echo "iPod files NanoEmu test: FAIL"; fi
exit $fail
