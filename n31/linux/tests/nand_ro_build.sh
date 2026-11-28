#!/bin/sh
# Test that the read-only rules of mach-nano7/nand.c hold: the real file
# passes tools/check_nand_ro.py and compiles; each planted write path is
# stopped by the check script, by the compiler, or by both.
# Usage: tests/nand_ro_build.sh KSRC KOUT CROSS   (after a kernel build)
set -u
KSRC=$1; KOUT=$2; CROSS=$3
F=$KSRC/arch/arm/mach-nano7/nand.c
ORIG=kernel/arch/arm/mach-nano7/nand.c
fail=0
build() {
	make -s -C "$KSRC" O="$KOUT" ARCH=arm CROSS_COMPILE="$CROSS" \
		KBUILD_BUILD_USER=nano7 KBUILD_BUILD_HOST=linux-handoff \
		arch/arm/mach-nano7/nand.o >/dev/null 2>&1
}
restore() { cp "$ORIG" "$F"; }
trap restore EXIT

cp "$ORIG" "$F"
if python3 tools/check_nand_ro.py "$F" >/dev/null && build; then
	echo "  real driver: check passes, compiles"
else
	echo "  FAIL: the real driver does not pass"; fail=1
fi

# name | text added at the start of fmc_probe_ce()
while IFS='|' read -r name plant; do
	[ -n "$name" ] || continue
	restore
	python3 - "$F" "$plant" <<'PY'
import sys
p, plant = sys.argv[1], sys.argv[2]
s = open(p).read()
key = "\tid[0] = id[1] = 0;\n"
assert key in s
open(p, "w").write(s.replace(key, key + "\t" + plant + "\n", 1))
PY
	python3 tools/check_nand_ro.py "$F" >/dev/null 2>&1; c=$?
	build; b=$?
	how=""
	[ $c -ne 0 ] && how="check script"
	[ $b -ne 0 ] && how="${how:+$how + }compiler"
	if [ -n "$how" ]; then
		echo "  $name: stopped by $how"
	else
		echo "  FAIL: $name got through"; fail=1
	fi
done <<'LIST'
program command 0x80 (classic page program)|nand_cmd(n, 0x80);
program command 0x8a (PPN program)|nand_cmd(n, 0x8a);
program confirm 0x10|nand_cmd(n, 0x10);
erase command 0x60|nand_cmd(n, 0x60);
erase command 0x67 (PPN erase)|nand_cmd(n, 0x67);
erase confirm 0xd7|nand_cmd(n, 0xd7);
set features 0xef|nand_cmd(n, 0xef);
reset 0xff|nand_cmd(n, 0xff);
command from a variable|{ u32 c = id[1]; nand_cmd(n, c); }
transfer memory -> flash 0x2e0|fmc_go(n, 0x2e0);
meta out 0x34|fmc_go(n, 0x34);
command register through fmc_w|fmc_w(n, 0x08, 0x8a);
transfer register through fmc_w|fmc_w(n, 0x04, 0x2e0);
data-out FIFO through fmc_w|fmc_w(n, 0x80, 0);
sequencer program base through fmc_w|fmc_w(n, 0xc04, 0);
raw writel|writel(0x8a, n->fmc + 0x08);
raw writel_relaxed|writel_relaxed(0x60, n->fmc + 0x08);
iowrite32|iowrite32(0x60, n->fmc + 0x08);
direct fmc_store|fmc_store(n, 0x08, 0x8a);
direct __nand_cmd|__nand_cmd(n, 0x8a);
LIST
restore
if [ $fail -eq 0 ]; then echo "nand read-only build test: PASS"; else echo "nand read-only build test: FAIL"; fi
exit $fail
