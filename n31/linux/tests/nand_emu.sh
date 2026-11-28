#!/bin/sh
# NanoEmu test of the read-only flash driver (see tests/nand_store.py).
# Usage: tests/nand_emu.sh BUNDLE QEMU WORKDIR MODEL [NANOAPPS_IOS_C]
#  ok:   Linux mounts the FAT volume read-only at /mnt/ipod by itself; every
#        file must match the host;
#        writes of every kind must fail; the flash store file and the
#        FMC command trace must show nothing but reads.
#  bad:  one map run points at the wrong flash pages: those blocks must
#        give I/O errors (FTL tag check), never wrong data.
#  app:  the map made by the iOS app's own code (NanoApps apps/ios/ios.c,
#        run on this computer by tests/app_volmap.py) instead of the test's
#        map: same files; story uses the Tiny LLM model on the iPod (MODEL,
#        put at Apps/Data/TinyLLM/model.bin). Skipped without NANOAPPS_IOS_C.
#  crc:  a damaged map is refused; none: no map, no device.
set -u
mkdir -p "$3"
B=$(realpath "$1"); Q=$(realpath "$2"); W=$(realpath "$3"); M=$(realpath "$4")
A=${5:+$(realpath "$5")}
T=$(realpath "$(dirname "$0")")
fail=0
say() { echo "  $*"; }
bad() { echo "  FAIL: $*"; fail=1; }

boot() {	# name dir commands...
	n=$1; d=$2; shift 2
	: > "$W/$n.in"
	sha256sum "$d/store.bin" > "$W/$n.store.sha"
	# run in WORKDIR: NanoEmu keeps its saved state in the current folder
	(cd "$W" && exec env NANO7_FMC_TRACE="$W/$n.fmc" NANO7_CTL_FILE="$W/$n.in" timeout -s KILL 120 "$Q" \
	  -M nano7,entry=0x0a000000,cpsr=0xd3,nand-store="$d/store.bin" \
	  -device loader,file="$B",addr=0x0a000000,force-raw=on \
	  -device loader,file="$d/map.bin",addr=0x0be80000,force-raw=on \
	  -display none > "$W/$n.log" 2>&1) &
	pid=$!
	i=0; until grep -aq 'Run /init' "$W/$n.log" || [ $i -ge 60 ]; do sleep 1; i=$((i+1)); done
	sleep 3
	for c in "$@"; do printf '%s\n' "$c" >> "$W/$n.in"; done
	printf 'echo TEST""_END\n' >> "$W/$n.in"
	i=0; until grep -aq 'TEST_END' "$W/$n.log" || [ $i -ge 90 ]; do sleep 1; i=$((i+1)); done
	kill $pid 2>/dev/null; wait $pid 2>/dev/null   # timeout passes it on to NanoEmu
	grep -av 'nano7-fmc\|nano7-touch' "$W/$n.log" > "$W/$n.out"
	sha256sum -c --quiet "$W/$n.store.sha" || bad "$n: the flash store file changed"
	# every command byte written to the FMC must be a read command
	awk '$2=="W" && $3=="008"{print substr($4,7)}' "$W/$n.fmc" | sort -u > "$W/$n.cmds"
	others=$(grep -v -x -e 0a -e 37 -e 77 -e 79 -e 7a -e 7d -e 90 "$W/$n.cmds" | tr '\n' ' ')
	[ -z "$others" ] || bad "$n: non-read flash commands: $others"
	gos=$(awk '$2=="W" && $3=="004"{print $4}' "$W/$n.fmc" | sort -u | tr '\n' ' ')
	seq=$(awk '$2=="W" && $3>="c00"' "$W/$n.fmc" | wc -l)
	[ "$seq" -eq 0 ] || bad "$n: $seq writes to the FMC sequencer"
	say "$n: commands $(tr '\n' ' ' < "$W/$n.cmds")| transfers $gos"
}

python3 "$T/nand_store.py" "$W/ok" --seed 7 --model "$M" >/dev/null 2>&1
python3 "$T/nand_store.py" "$W/bad" --seed 7 --bad-map >/dev/null 2>&1
mkdir -p "$W/crc" "$W/none"
cp "$W/ok/store.bin" "$W/crc/"; cp "$W/ok/store.bin" "$W/none/"
python3 -c "
d=bytearray(open('$W/ok/map.bin','rb').read()); d[-5]^=0x40
open('$W/crc/map.bin','wb').write(d)"
head -c 8192 /dev/zero > "$W/none/map.bin"

MOUNTED='grep -q "nanda /mnt/ipod vfat ro" /proc/mounts && echo MOUNT""_OK'
boot ok "$W/ok" "$MOUNTED" \
  'cd /mnt/ipod && find . -type f -exec sha256sum {} \; | sed "s#  \./#  #" | sort -k2 | sed "s/^/SUM /"; cd /' \
  'echo x > /mnt/ipod/new.txt || echo W1""_REFUSED' \
  'rm -f /mnt/ipod/Notes/hello.txt || echo W2""_REFUSED' \
  'mount -o remount,rw /mnt/ipod || echo W3""_REFUSED' \
  'umount /mnt/ipod; blockdev --setrw /dev/nanda; dd if=/dev/zero of=/dev/nanda bs=4096 count=1 seek=100 || echo W4""_REFUSED' \
  'echo hi > /dev/nanda || echo W5""_REFUSED' \
  'mount -t vfat /dev/nanda /mnt/ipod; grep -q "nanda /mnt/ipod vfat ro" /proc/mounts && echo W6""_RO_ONLY' \
  'cat /sys/block/nanda/nand_stats'
grep -q MOUNT_OK "$W/ok.out" && say "ok: mounted read-only at /mnt/ipod at start" || bad "ok: mount"
grep '^SUM ' "$W/ok.out" | sed 's/^SUM //; s/\r$//' > "$W/ok.sums"
if sort -k2 "$W/ok/files.sha256" | cmp -s - "$W/ok.sums"; then
	say "ok: all $(wc -l < "$W/ok.sums") files identical to the host's"
else
	bad "ok: files differ from the host's"
fi
for k in W1 W2 W3 W4 W5 W6; do grep -q "${k}_" "$W/ok.out" || bad "ok: write test $k not refused"; done
say "ok: 6 kinds of write refused ($(grep -a 'page_reads' "$W/ok.out" | tr -d '\r'))"

boot bad "$W/bad" "$MOUNTED" \
  'cd /mnt/ipod && find . -type f -exec sha256sum {} \; | sed "s#  \./#  #" | sort -k2 | sed "s/^/SUM /"; cd /' \
  "dd if=/dev/nanda of=/dev/null bs=4096 skip=$(cut -d' ' -f1 "$W/bad/bad-run.txt") count=1 || echo R""_REFUSED"
grep '^SUM ' "$W/bad.out" | sed 's/^SUM //; s/\r$//' > "$W/bad.sums"
wrong=$(sort -k2 "$W/ok/files.sha256" | join -1 2 -2 2 -o 1.1,2.1 - "$W/bad.sums" 2>/dev/null | awk '$1!=$2' | wc -l)
tags=$(grep -c 'flash tag' "$W/bad.out")
missing=$(( $(wc -l < "$W/ok/files.sha256") - $(wc -l < "$W/bad.sums") ))
if [ "$wrong" -eq 0 ] && [ "$tags" -gt 0 ] && [ "$missing" -ge 1 ] && grep -q R_REFUSED "$W/bad.out"; then
	say "bad: wrong map run refused ($tags tag errors, $missing file(s) unreadable, 0 wrong data)"
else
	bad "bad: wrong=$wrong tags=$tags missing=$missing"
fi

if [ -n "$A" ]; then
	mkdir -p "$W/app"; cp "$W/ok/store.bin" "$W/app/"
	if python3 "$T/app_volmap.py" "$A" "$W/ok" "$W/app/map.bin" > "$W/app.volmap" 2>&1; then
		say "app: $(tail -1 "$W/app.volmap")"
		boot app "$W/app" "$MOUNTED" \
		  'cd /mnt/ipod && find . -type f -exec sha256sum {} \; | sed "s#  \./#  #" | sort -k2 | sed "s/^/SUM /"; cd /' \
		  'story Once upon a time 2>&1 | head -c 2000; echo' \
		  'cat /etc/banner'
		grep '^SUM ' "$W/app.out" | sed 's/^SUM //; s/\r$//' > "$W/app.sums"
		if grep -q MOUNT_OK "$W/app.out" && sort -k2 "$W/ok/files.sha256" | cmp -s - "$W/app.sums"; then
			say "app: mounted, all $(wc -l < "$W/app.sums") files identical"
		else
			bad "app: files differ with the app's map"
		fi
		if grep -aq 'model: /mnt/ipod/Apps/Data/TinyLLM/model.bin' "$W/app.out" &&
		   grep -aq 'tokens/s' "$W/app.out"; then
			say "app: story used the model on the iPod ($(grep -a 'tokens/s' "$W/app.out" | tr -d '\r'))"
		else
			bad "app: story did not use the iPod's model"
		fi
	else
		bad "app: the app's map code failed: $(tail -2 "$W/app.volmap" | tr '\n' ' ')"
	fi
else
	say "app: skipped (give NANOAPPS_IOS_C=.../apps/ios/ios.c from NanoApps cursor/linux-nand-map)"
fi

boot crc "$W/crc" 'ls /dev/nanda || echo NO""_DEVICE'
grep -q 'storage map damaged' "$W/crc.out" && grep -q NO_DEVICE "$W/crc.out" \
  && say "crc: damaged map refused, no device" || bad "crc"
boot none "$W/none" 'ls /dev/nanda || echo NO""_DEVICE'
grep -q 'no storage map' "$W/none.out" && grep -q NO_DEVICE "$W/none.out" \
  && say "none: no map, no device" || bad "none"

if [ $fail -eq 0 ]; then echo "nand NanoEmu test: PASS"; else echo "nand NanoEmu test: FAIL"; fi
exit $fail
