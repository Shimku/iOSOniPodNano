#!/usr/bin/env python3
"""Make a NanoEmu flash (NAND page store) holding a FAT32 volume, and the map
the iOS app leaves for the kernel ("N31N" manifest at 0x0be80000), to test
the read-only flash driver (kernel/arch/arm/mach-nano7/nand.c) in NanoEmu.

The volume's 4 KB blocks are scattered over the flash in runs of random
length, at random places, through the same virtual page -> chip/row/sector
rule as the iOS kernel (n31_nand.c vpn_to_phys), with some blocks missing
from the map (they read as zeros) and some erase blocks with a bad bank.
Each 4 KB sector carries its FTL tag (meta[2] = FTL block number).

Usage: tests/nand_store.py OUTDIR [--seed N] [--bad-map] [--model FILE]
                          [--add FILE=PATH ...] [--mb N]
  OUTDIR/volume.img    the FAT32 volume (made with mkfs.fat, or mformat, and mtools)
  OUTDIR/store.bin     NanoEmu nand-store= file
  OUTDIR/map.bin       manifest, loaded at 0x0be80000
  OUTDIR/files.sha256  sha256 of every file on the volume (path relative)
  OUTDIR/truth.txt     the FTL view (for the iOS app's map code, app_volmap.py)
--model puts FILE at Apps/Data/TinyLLM/model.bin, where the Tiny LLM app
keeps its model (for the story test). --add puts FILE at PATH on the volume
(for example the Doom WAD at Apps/Data/Doom/freedoom1.wad). --mb sets the
volume size (default 48).
--ftl-base N puts the volume's first block at FTL block N (default
0xc140; a disk restored with wInd3x restore --full starts at 0xb86b, its
volume at 0xb8ab). --frag stores every block as its own run (block pairs
swapped on the flash), for a volume in more pieces than the v1 map holds.
--bad-map points one run of the map at the wrong flash pages: the driver
must refuse those blocks (wrong FTL tag) instead of returning wrong data.
"""
import hashlib, os, random, struct, subprocess, sys, zlib

out = sys.argv[1]
seed = int(sys.argv[sys.argv.index("--seed") + 1]) if "--seed" in sys.argv else 7
bad_map = "--bad-map" in sys.argv
model = sys.argv[sys.argv.index("--model") + 1] if "--model" in sys.argv else None
adds = [sys.argv[i + 1].split("=", 1) for i, a in enumerate(sys.argv) if a == "--add"]
rnd = random.Random(seed)
os.makedirs(out, exist_ok=True)

# ---- the volume ----
VOL_MB = int(sys.argv[sys.argv.index("--mb") + 1]) if "--mb" in sys.argv else 48
img = os.path.join(out, "volume.img")
with open(img, "wb") as f:
    f.truncate(VOL_MB << 20)
if os.path.exists("/usr/sbin/mkfs.fat"):
    subprocess.run(["/usr/sbin/mkfs.fat", "-F", "32", "-n", "IPOD", "-S", "4096",
                    "-s", "1", "-i", "1d07a110", "--invariant", img],
                   check=True, stdout=subprocess.DEVNULL)
else:
    # no dosfstools (a Mac): mtools' mformat with the same FAT32 layout:
    # 4096-byte sectors, one sector per cluster, the same serial and label
    subprocess.run(["mformat", "-i", img, "-F", "-M", "4096", "-c", "1",
                    "-N", "1d07a110", "-v", "IPOD", "::"],
                   check=True, stdout=subprocess.DEVNULL)
tree = {
    "iPod_Control/Device/SysInfo": b"ModelNumStr: test\n",
    "iOS/README.txt": b"Files for the iOS app go here.\n",
    "iOS/nanort.bin": rnd.randbytes(700 * 1024),
    "Apps/Tiny LLM.nanoapp/manifest.napp": b"name=Tiny LLM\n",
    "Music/A long file name that needs VFAT.txt": b"long names work\n" * 50,
    "Music/song01.raw": rnd.randbytes(3 * 1024 * 1024 + 123),
    "Notes/hello.txt": b"Hello from the iPod's own storage, read by Linux.\n",
    "empty.txt": b"",
}
if model:
    tree["Apps/Data/TinyLLM/model.bin"] = open(model, "rb").read()
for src, dest in adds:
    tree[dest] = open(src, "rb").read()
os.makedirs(os.path.join(out, "src"), exist_ok=True)
env = dict(os.environ, MTOOLS_SKIP_CHECK="1")
dirs = sorted({os.path.dirname(p) for p in tree if os.path.dirname(p)})
made = set()
for d in dirs:
    parts = d.split("/")
    for i in range(1, len(parts) + 1):
        sub = "/".join(parts[:i])
        if sub not in made:
            subprocess.run(["mmd", "-i", img, "::/" + sub], check=True, env=env)
            made.add(sub)
sums = []
for i, (p, data) in enumerate(sorted(tree.items())):
    src = os.path.join(out, "src", "f%d" % i)
    with open(src, "wb") as f:
        f.write(data)
    subprocess.run(["mcopy", "-i", img, src, "::/" + p], check=True, env=env)
    sums.append("%s  %s" % (hashlib.sha256(data).hexdigest(), p))
with open(os.path.join(out, "files.sha256"), "w") as f:
    f.write("\n".join(sums) + "\n")
vol = open(img, "rb").read()
nblk = len(vol) // 4096

# ---- flash geometry (iOS manifest v1: 1088 erase blocks, 4 banks, 16 KB pages) ----
DIE_BLOCKS, VBLK_PAGES, PAGES_PER_BLOCK = 1088, 1024, 256
bm = bytearray([0x0f] * DIE_BLOCKS)
for b in rnd.sample(range(DIE_BLOCKS), 40):
    bm[b] = rnd.choice([0x0e, 0x0d, 0x0b, 0x07, 0x05])   # some bad banks
UNMAPPED = DIE_BLOCKS * VBLK_PAGES * 4                   # VPNs are 4 KB units

def vpn_to_phys(vpn):
    vpage, sect = vpn >> 2, vpn & 3
    vblk, rem = divmod(vpage, VBLK_PAGES)
    banks = [b for b in range(4) if bm[vblk] >> b & 1]
    pg = rem // len(banks)
    if pg >= PAGES_PER_BLOCK:
        return None
    bank = banks[rem % len(banks)]
    return (bank >> 1) & 1, ((bank & 1) << 19) | (vblk << 8) | pg, sect

# usable VPN runs: whole virtual blocks, in random order, first block kept
vblks = list(range(4, DIE_BLOCKS))
rnd.shuffle(vblks)
FTL_BASE = int(sys.argv[sys.argv.index("--ftl-base") + 1], 0) if "--ftl-base" in sys.argv else 0x0C040 + 0x100
FRAG = "--frag" in sys.argv       # FTL block of the volume's first block (above)
extents, pages = [], {}           # pages: (ce,row) -> {sect: (meta, data)}
blk, seq = 0, 1
cursor = []                       # free VPNs, consumed in order
for vb in vblks:
    nb = bin(bm[vb]).count("1")
    cursor.append((vb * VBLK_PAGES * 4, min(VBLK_PAGES, nb * PAGES_PER_BLOCK) * 4))
ci, cpos = 0, 0
while FRAG and blk < nblk:      # one run a block: pairs swapped, pages full
    vstart, vlen = cursor[ci]
    if cpos + 2 > vlen:
        ci, cpos = ci + 1, 0
        continue
    for k in range(min(2, nblk - blk)):
        vpn = vstart + cpos + (k ^ 1)
        extents.append((blk, 1, vpn, FTL_BASE + blk))
        ce, row, sect = vpn_to_phys(vpn)
        meta = [0x01, seq, FTL_BASE + blk, 0]
        seq += 1
        pages.setdefault((ce, row), {})[sect] = (meta, vol[blk * 4096:(blk + 1) * 4096])
        blk += 1
    cpos += 2
while blk < nblk:
    run = min(rnd.choice([1, 2, 3, 8, 16, 64, 200]), nblk - blk)
    chunk = vol[blk * 4096:(blk + run) * 4096]
    if chunk.count(0) == len(chunk) and rnd.random() < 0.7:
        if rnd.random() < 0.5:                      # left out of the map
            pass
        else:                                       # mapped as unmapped
            extents.append((blk, run, UNMAPPED, FTL_BASE + blk))
        blk += run
        continue
    vstart, vlen = cursor[ci]
    if cpos + run > vlen:
        ci, cpos = ci + 1, 0
        continue
    vpn0 = vstart + cpos
    cpos += run + rnd.choice([0, 0, 4, 9])          # gaps between runs
    extents.append((blk, run, vpn0, FTL_BASE + blk))
    for i in range(run):
        ce, row, sect = vpn_to_phys(vpn0 + i)
        meta = [0x01, seq, FTL_BASE + blk + i, 0]
        seq += 1
        pages.setdefault((ce, row), {})[sect] = (meta, vol[(blk + i) * 4096:(blk + i + 1) * 4096])
    blk += run

# what the iPod software's translation tables would say (for the iOS app
# test, tests/app_volmap.py): FTL block -> virtual page, before --bad-map
with open(os.path.join(out, "truth.txt"), "w") as f:
    f.write("%d %d %d\n" % (FTL_BASE, nblk, UNMAPPED))
    for e in extents:
        if e[2] != UNMAPPED:
            f.write("%d %d %d\n" % (e[3], e[1], e[2]))
with open(os.path.join(out, "bm.bin"), "wb") as f:
    f.write(bytes(bm))

if bad_map:     # point one mapped run (not block 0) at another run's pages
    real = [i for i, e in enumerate(extents) if e[2] != UNMAPPED and e[0] > 64]
    a, b = rnd.sample(real, 2)
    ea, eb = extents[a], extents[b]
    n = min(ea[1], eb[1])
    extents[a] = (ea[0], n, eb[2], ea[3])
    if ea[1] > n:
        extents.insert(a + 1, (ea[0] + n, ea[1] - n, ea[2] + n, ea[3] + n))
    with open(os.path.join(out, "bad-run.txt"), "w") as f:
        f.write("%d %d\n" % (ea[0], n))

# ---- NanoEmu page store: 0x80-byte header + 4 x 4 KB per page ----
with open(os.path.join(out, "store.bin"), "wb") as f:
    for (ce, row), secs in sorted(pages.items()):
        valid = 0
        metas, data = [], b""
        for s in range(4):
            if s in secs:
                valid |= 1 << s
                metas += secs[s][0]
                data += secs[s][1]
            else:
                metas += [0xffffffff] * 4
                data += b"\xff" * 4096
        hdr = struct.pack("<4I16I", 0x4750374E, ce, row, valid, *metas)
        f.write(hdr.ljust(0x80, b"\0") + data)

# ---- the map (N31N v1, as the iOS app writes it) ----
extents.sort()
ext = b"".join(struct.pack("<4I", *e) for e in extents)
crc = zlib.crc32(bytes(bm) + ext) & 0xffffffff
test = next(e for e in extents if e[2] != UNMAPPED)
hdr = struct.pack("<12I", 0x4E31334E, 1, nblk * 8, len(extents), VBLK_PAGES, 8,
                  DIE_BLOCKS, UNMAPPED, crc, test[2], test[3], 1) + bytes(bm)
with open(os.path.join(out, "map.bin"), "wb") as f:
    f.write(hdr + ext)
print("volume %d MB, %d blocks; %d map runs; %d flash pages; %d bad-bank blocks%s"
      % (VOL_MB, nblk, len(extents), len(pages), sum(1 for x in bm if x != 0x0f),
         "; bad map" if bad_map else ""))
