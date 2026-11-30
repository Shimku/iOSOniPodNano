#!/bin/sh
# Tests copy-sfos-real.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh sfos_real_copy_test.sh KIT_DIR SFOS_EXTRA_LINUX_BIN
set -u
KIT=$1; LB=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { sha256sum "$1" | cut -d' ' -f1; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps" "$V/Sailfish" "$O/sfos-extra"
cp "$LB" "$V/iOS/linux.bin"
echo "nemo image" > "$V/Sailfish/sailfish.sqfs"; NEMO=$(sha "$V/Sailfish/sailfish.sqfs")
K="$T/kit"; cp -r "$KIT" "$K"; rm -rf "$K/images"
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
run() { sh "$K/copy-sfos-real.sh" "$@" > "$T/out" 2>&1; }
# 1 no backup
run; grep -q "no nano7kit backups" "$T/out" && ok "refuses without a backup" || bad "no-backup gate"
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
# 2 no sfos-extra record
run; grep -q "copy sfos-extra" "$T/out" && ok "refuses without sfos-extra" || bad "sfos-extra gate"
printf 'ipod %s\nhash %s Sailfish/sailfish.sqfs\n' "$V" "$NEMO" > "$O/sfos-extra/last-copy.txt"
# 3 wrong linux.bin
cp "$V/iOS/linux.bin" "$T/lb"; echo x >> "$V/iOS/linux.bin"
run; grep -q "not sfos-extra's" "$T/out" && ok "refuses another linux.bin" || bad "linux.bin gate"
cp "$T/lb" "$V/iOS/linux.bin"
# 4 no image
run; grep -q "no image built yet" "$T/out" && ok "refuses with no image built" || bad "no-image gate"
mkdir -p "$K/images/iPod/Sailfish"; head -c 300000 /dev/urandom > "$K/images/iPod/Sailfish/sailfish.sqfs"
REAL=$(sha "$K/images/iPod/Sailfish/sailfish.sqfs")
echo "$REAL  iPod/Sailfish/sailfish.sqfs" > "$K/images/BUILT-SHA256SUMS.txt"
# 5 changed image (bad save)
echo y >> "$K/images/iPod/Sailfish/sailfish.sqfs"
run; grep -q "image changed or is missing" "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "refuses a changed image, iPod untouched" || bad "changed-image gate"
head -c 300000 /dev/urandom > /dev/null
truncate -s 300000 "$K/images/iPod/Sailfish/sailfish.sqfs"
[ "$(sha "$K/images/iPod/Sailfish/sailfish.sqfs")" = "$REAL" ] || { bad "test setup"; exit 1; }
# 6 no room
IPOD_FREE_KB=100 run; grep -q "not enough room" "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "refuses when there is no room" || bad "room gate"
# 7 copy
run; grep -q SFOS_REAL_COPY_OK "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$REAL" ] && ok "copies and reads back" || { bad "copy"; cat "$T/out"; }
S=$(ls -d "$O"/sfos-real-extra/2*/ | head -1)
[ "$(sha "$S/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "kept the Nemo image on the Mac" || bad "saved copy"
[ ! -e "$V/Sailfish/sailfish.sqfs.part" ] && ok "no temporary file left" || bad "part file"
# 8 check, copy again
run --check; grep -q "real Sailfish OS image built on this Mac" "$T/out" && ok "--check sees the image" || bad "--check"
run; grep -q "same     Sailfish/sailfish.sqfs" "$T/out" && ok "second copy changes nothing" || bad "second copy"
# 9 undo
run --undo; grep -q SFOS_REAL_UNDO_OK "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "--undo puts the Nemo image back" || bad "undo"
run --undo; grep -q "nothing to undo" "$T/out" && ok "second --undo does nothing" || bad "second undo"
# 10 undo leaves a file it did not copy
run >/dev/null; echo other > "$V/Sailfish/sailfish.sqfs"; run --undo; grep -q "left     Sailfish/sailfish.sqfs" "$T/out" && ok "--undo leaves a file it did not copy" || bad "undo foreign file"
echo "passed $pass, failed $fail"
[ $fail = 0 ]
