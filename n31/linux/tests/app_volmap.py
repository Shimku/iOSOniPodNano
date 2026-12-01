#!/usr/bin/env python3
"""Run the iOS app's Linux volume-map code on the computer.

Takes linux_volume_map() and translate_fexts_append() out of a NanoApps
checkout (apps/ios/ios.c, branch cursor/linux-nand-map; read at test time,
not copied into this repository), compiles them with stand-ins for the
iPod software's translation tables (from tests/nand_store.py's truth.txt)
and for flash reads (from its volume.img), and writes the map the app would
leave at 0x0be80000. It then checks that every block of the volume maps to
the same flash page as in the iPod software's tables.

Usage: tests/app_volmap.py NANOAPPS_IOS_C STOREDIR OUT_MAP
"""
import os, re, struct, subprocess, sys, tempfile, zlib

ios_c, d, out_map = sys.argv[1:4]
src = open(ios_c).read()

def grab(start):
    i = src.index(start)
    j = src.index("\n}\n", i) + 3
    return src[i:j]

def cstruct(name):
    i = src.index("struct %s {" % name)
    return src[i:src.index("};", i) + 2]

parts = [cstruct("n31_nand_extent"), cstruct("n31_nand_manifest_hdr"), cstruct("hfs_fext"),
         grab("static inline uint16_t rd_be16("), grab("static inline uint32_t rd_be32("),
         grab("static inline uint16_t rd_le16("), grab("static inline uint32_t rd_le32("),
         grab("static uint32_t crc32_update("),
         grab("static int translate_fexts_append("),
         grab("static int linux_volume_map(")]
parts.insert(parts.index(grab("static int linux_volume_map(")),
             "\n".join([cstruct("n31e_record"), grab("static void linux_map_fail("),
                        grab("static int linux_volume_map3(")]))
for name in ("N31N_MAGIC", "N31N_VER", "LINUX_MAP_MAX_RUNS", "N31N_VER_LINUX3", "LINUX_MAP3_HDR",
             "LINUX_MAP3_MAX_RUNS", "N31E_MAGIC", "MANIFEST_MAX_BYTES"):
    m = re.search(r"#define %s[ \t]+([^\n]*?)[ \t]*(/\*.*)?$" % name, src, re.M)
    parts.insert(0, "#define %s %s" % (name, m.group(1)))

ftl_base, nblk, unmapped = map(int, open(os.path.join(d, "truth.txt")).readline().split())
truth = [tuple(map(int, l.split())) for l in open(os.path.join(d, "truth.txt")).read().split("\n")[1:] if l]

harness = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t g_manifest[0x80000] __attribute__((aligned(16)));
static uint32_t s_disk_lba0;
static uint8_t g_sec[4096];
#define MANIFEST_PHYS ((uintptr_t)g_manifest)
#define TAKEOVER_SEC_BUF ((uintptr_t)g_sec)
struct l2v_ctx { uint32_t unmap_lo, unmap_hi, vblk_pages, sects_per_page, die_blocks,
    num_ces, dies_per_ce, num_banks, bm_stride, page_bits, block_bits, row_addr_bytes, full_addr_bytes; };
static uint32_t (*T)[3]; static unsigned NT; static FILE *VOL; static uint32_t FTL0, NBLK;
static int l2v_lookup(const struct l2v_ctx *c, uint32_t lba, uint32_t *vpn, uint32_t *run)
{
    /* T is sorted by FTL block (truth.txt is written in volume order) */
    unsigned lo = 0, hi = NT;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (T[m][0] + T[m][1] <= lba) lo = m + 1; else hi = m;
    }
    if (lo < NT && lba >= T[lo][0]) {
        *vpn = T[lo][2] + (lba - T[lo][0]); *run = T[lo][0] + T[lo][1] - lba; return 0;
    }
    uint32_t next = lo < NT ? T[lo][0] : 0xffffffffu;
    *vpn = c->unmap_hi; *run = (next == 0xffffffffu) ? 0x100000u : next - lba; return 0;
}
static int ftl_read_4k(const struct l2v_ctx *c, uint32_t lba, uint8_t *dst)
{
    (void)c;
    if (lba < FTL0 || lba >= FTL0 + NBLK) return -1;
    fseek(VOL, (long)(lba - FTL0) * 4096, SEEK_SET);
    return fread(dst, 1, 4096, VOL) == 4096 ? 0 : -1;
}
'''
main = r'''
int main(int argc, char **argv)
{
    FTL0 = strtoul(argv[1], 0, 0); NBLK = strtoul(argv[2], 0, 0);
    struct l2v_ctx c = { strtoul(argv[3], 0, 0), strtoul(argv[3], 0, 0), 1024u, 4u, 1088u, 2u, 2u, 4u, 1u, 8u, 11u, 4u, 8u };
    VOL = fopen(argv[4], "rb");
    FILE *tf = fopen(argv[5], "r"), *bf = fopen(argv[6], "rb");
    T = calloc(400000, sizeof *T);
    while (NT < 400000 && fscanf(tf, "%u %u %u", &T[NT][0], &T[NT][1], &T[NT][2]) == 3) NT++;
    /* as nanort_stage: the good-bank map first goes into the header */
    struct n31_nand_manifest_hdr *h = (struct n31_nand_manifest_hdr *)g_manifest;
    memset(h->good_bank_bm, 0, 1088);
    if (fread(h->good_bank_bm, 1, 1088, bf) != 1088) return 2;
    int runs = linux_volume_map(&c, FTL0);
    printf("linux_volume_map: %d runs, map v%u\n", runs, h->version);
    if (runs <= 0) return 1;
    FILE *o = fopen(argv[7], "wb");
    fwrite(g_manifest, 1, h->version == 3 ? LINUX_MAP3_HDR + (size_t)runs * 8 : sizeof(*h) + (size_t)runs * 16, o);
    fclose(o);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c_path = os.path.join(tmp, "volmap.c")
    open(c_path, "w").write(harness + "\n".join(parts) + main)
    exe = os.path.join(tmp, "volmap")
    subprocess.run(["cc", "-O1", "-Wall", "-Wno-unused-function", "-o", exe, c_path], check=True)
    tf = os.path.join(tmp, "t.txt")
    open(tf, "w").write("\n".join("%d %d %d" % t for t in truth) + "\n")
    r = subprocess.run([exe, str(ftl_base), str(nblk), str(unmapped),
                        os.path.join(d, "volume.img"), tf, os.path.join(d, "bm.bin"), out_map],
                       capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit("app map code failed: " + r.stderr)

m = open(out_map, "rb").read()
hdr = struct.unpack("<12I", m[:48])
magic, ver, secs, n = hdr[0], hdr[1], hdr[2], hdr[3]
if ver == 3:
    fb = struct.unpack("<I", m[1136:1140])[0]
    ext, b0 = [], 0
    for i in range(n):
        v, c = struct.unpack("<2I", m[1152 + 8 * i:1160 + 8 * i])
        ext.append((b0, c, v, fb + b0)); b0 += c
    ok = magic == 0x4E31334E and secs == nblk * 8 and fb == ftl_base
    ok &= zlib.crc32(m[48:1152 + 8 * n]) & 0xffffffff == hdr[8]
else:
    ext = [struct.unpack("<4I", m[1136 + 16 * i:1152 + 16 * i]) for i in range(n)]
    ok = magic == 0x4E31334E and ver == 1 and secs == nblk * 8
    ok &= zlib.crc32(m[48:1136] + m[1136:1136 + 16 * n]) & 0xffffffff == hdr[8]
want = {}
for f0, cnt, v0 in truth:
    for i in range(cnt):
        want[f0 - ftl_base + i] = v0 + i
got, covered = {}, 0
for b0, cnt, v0, f0 in ext:
    ok &= (f0 == ftl_base + b0)
    for i in range(cnt):
        covered += 1
        if v0 < unmapped:
            got[b0 + i] = v0 + i
ok &= covered == nblk and got == want
print("app map v%d: %d runs over %d blocks, magic/CRC/size %s, every block -> same flash page as the tables: %s"
      % (ver, n, covered, "ok" if magic == 0x4E31334E else "BAD", "yes" if got == want else "NO"))
sys.exit(0 if ok else 1)
