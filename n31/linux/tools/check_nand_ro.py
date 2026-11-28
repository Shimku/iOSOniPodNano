#!/usr/bin/env python3
"""Build-time check that the flash driver (mach-nano7/nand.c) can only read.

Run by the Makefile before every kernel build; the build stops if any rule
fails. Together with the compile-time checks inside nand.c (nand_cmd(),
fmc_go() and fmc_w() only compile for values on the read list), this keeps
any program, erase, reset or set-feature path out of the kernel:

 1. one MMIO write in the file (writel in fmc_store), no other write API;
 2. fmc_store() used only by fmc_w(), fmc_go() and __nand_cmd();
 3. __nand_cmd() used only by nand_cmd();
 4. the read lists are exactly the PPN read commands and the read-direction
    transfer values (none with bit 9, memory -> flash, set);
 5. every nand_cmd()/fmc_go() call uses a value on those lists, and no
    fmc_w() goes to the command, transfer, data-out or sequencer registers;
 6. no block-layer write feature (write cache, flush, discard, zeroes).
Usage: check_nand_ro.py nand.c
"""
import re, sys

src = open(sys.argv[1]).read()
code = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
code = re.sub(r"//[^\n]*", "", code)
bad = []

def check(ok, msg):
    if not ok:
        bad.append(msg)

READ_CMDS = {0x90, 0x0a, 0x37, 0x77, 0x7d, 0x79, 0x7a}
READ_GOS = {0x01, 0x22, 0x1e0, 0x20, 0x32, 0x62, 0x1e2, 0x1a0, 0xca, 0x30020}

writes = re.findall(r"\b(writel|writel_relaxed|writew|writeb|writeq|__raw_write[bwlq]|"
                    r"iowrite(?:8|16|32)(?:be)?|iowrite\w*_rep|writes[bwl]|memcpy_toio|"
                    r"memset_io|regmap_\w*write\w*|outs?[bwl])\s*\(", code)
check(writes == ["writel"], "MMIO writes other than the one writel: %s" % writes)
check(re.search(r"static inline void fmc_store\([^)]*\)\s*\{\s*writel\(v, n->fmc \+ off\);\s*\}", code),
      "fmc_store() is not the single writel")
check(len(re.findall(r"\bfmc_store\s*\(", code)) == 4,
      "fmc_store() used outside fmc_w/fmc_go/__nand_cmd")
check(len(re.findall(r"\b__nand_cmd\s*\(", code)) == 2, "__nand_cmd() used outside nand_cmd()")

def macro_set(name):
    m = re.search(r"#define %s\((\w)\)((?:[^\n]*\\\n)*[^\n]*)" % name, code)
    if not m:
        bad.append("%s missing" % name)
        return set()
    return {int(x, 16) for x in re.findall(r"==\s*(0x[0-9a-fA-F]+)", m.group(2))}

cmds, gos = macro_set("NAND_CMD_READ_OK"), macro_set("FMC_GO_READ_OK")
check(cmds == READ_CMDS, "NAND_CMD_READ_OK is not the read list: %s" % sorted(map(hex, cmds)))
check(gos == READ_GOS, "FMC_GO_READ_OK is not the read list: %s" % sorted(map(hex, gos)))
check(not any(g & 0x200 for g in gos), "a transfer value with bit 9 (memory -> flash)")
for v in re.findall(r"\bnand_cmd\(\s*n\s*,\s*(0x[0-9a-fA-F]+)\s*\)", code):
    check(int(v, 16) in READ_CMDS, "nand_cmd(%s) is not a read command" % v)
for v in re.findall(r"\bfmc_go\(\s*n\s*,\s*(0x[0-9a-fA-F]+)\s*\)", code):
    check(int(v, 16) in READ_GOS, "fmc_go(%s) is not a read transfer" % v)
check(not re.search(r"\bnand_cmd\(\s*n\s*,\s*[^0)\s]", code.replace("#define nand_cmd(n, c)", "")),
      "nand_cmd() with a non-literal value")
for v in re.findall(r"\bfmc_w\(\s*n\s*,\s*(0x[0-9a-fA-F]+)\s*,", code):
    o = int(v, 16)
    check(o not in (0x04, 0x08, 0x80) and o < 0xc00, "fmc_w() to register %s" % v)
for w in ("BLK_FEAT_WRITE_CACHE", "BLK_FEAT_FUA", "REQ_OP_WRITE", "REQ_OP_FLUSH",
          "REQ_OP_DISCARD", "REQ_OP_WRITE_ZEROES", "max_discard_sectors",
          "max_write_zeroes_sectors", ".submit_bio"):
    check(w not in code, "block-layer write feature: %s" % w)

if bad:
    sys.stderr.write("check_nand_ro: %s is not strictly read-only:\n  %s\n"
                     % (sys.argv[1], "\n  ".join(bad)))
    sys.exit(1)
print("check_nand_ro: %s: read-only (%d read commands, %d transfer values, 1 MMIO write)"
      % (sys.argv[1], len(cmds), len(gos)))
