// SPDX-License-Identifier: GPL-2.0-only
/*
 * Read-only access to the iPod nano 7G's flash (PPN NAND), as /dev/nanda.
 *
 * This driver can only read. There is no code in it that programs, erases,
 * resets or changes the settings of the flash, and the build fails if any is
 * added (see "The read list" below and tools/check_nand_ro.py):
 *  - every NAND command goes through nand_cmd(), which only compiles for the
 *    read commands listed in NAND_CMD_READ_OK();
 *  - every FMC "go" (transfer start) goes through fmc_go(), which only
 *    compiles for the read-direction values listed in FMC_GO_READ_OK();
 *  - all other FMC register writes go through fmc_w(), which does not
 *    compile for the command, go, data-out and sequencer registers;
 *  - fmc_store() is the only MMIO write in this file;
 *  - the block device is read-only, refuses to be opened for writing and
 *    fails every request that is not a read.
 *
 * How it finds things: like the iOS kernel on this iPod, it does not read
 * Apple's flash translation layer itself. Before the handoff, the iOS app
 * walks the live translation tables of the iPod software and leaves a map
 * at 0x0be80000 (the "N31N" manifest: runs of 4 KB blocks of the volume ->
 * flash virtual pages, the good-bank map and a CRC-32). This driver checks
 * the map, turns virtual pages into chip, row and sector exactly as the iOS
 * kernel does, reads 16 KB flash pages with the same PPN read sequence, and
 * checks each sector's FTL tag against the block it expects.
 *
 * The register sequences are those of the iOS kernel's read path
 * (xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/n31_nand.c in
 * iOSOniPodNano, MIT: fmc_issue_read, fmc_finish_dma, fmc_read_raw,
 * fmc_poll_ca, fmc_ppn_epilogue, vpn_to_phys, lookup_extent).
 */
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/build_bug.h>
#include <linux/crc32.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/highmem.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>

/* ---- The read list -------------------------------------------------- */

/* PPN commands this driver may send: read ID, page read (+0x37 confirm),
 * status (0x77, 0x7d, 0x79) and data transfer out of the page register. */
#define NAND_CMD_READ_OK(c) \
	((c) == 0x90 || (c) == 0x0a || (c) == 0x37 || (c) == 0x77 || \
	 (c) == 0x7d || (c) == 0x79 || (c) == 0x7a)

/* FMC "go" values (register +0x04) this driver may use: address phase (1),
 * data-in arm (0x22), PIO in (0x1e0), stop (0x20), meta in (0x32), DMA
 * chunk in (0x62, 0x1e2, 0x1a0), status poll (0xca), poll stop (0x30020).
 * None of them has bit 9 (flash <- memory) set. */
#define FMC_GO_READ_OK(v) \
	((v) == 0x01 || (v) == 0x22 || (v) == 0x1e0 || (v) == 0x20 || \
	 (v) == 0x32 || (v) == 0x62 || (v) == 0x1e2 || (v) == 0x1a0 || \
	 (v) == 0xca || (v) == 0x30020)

/* Registers that only fmc_go()/nand_cmd() may write, and ones nobody may:
 * +0x04 go, +0x08 command, +0x80 data FIFO out, +0xc00..+0xdff sequencer
 * (kick, program base, mailbox). */
#define FMC_W_OK(off) \
	((off) != 0x04 && (off) != 0x08 && (off) != 0x80 && (off) < 0xc00)

#define FMC_TM_READ_DMA		0x21010800u
#define FMC_RUN_TM		0x20010000u
#define FMC_CS_PROBE		0x20010001u
#define FMC_POLL_BIT		0x00800000u
#define FMC_STAT_POLL_CLR	0x01800000u
#define FMC_STAT_XFER_BOTH	0x00100008u
#define FMC_WAIT_US		100000u
#define PPN_CTRL_IDLE_MASK	0x62u

#define N31N_MAGIC		0x4e31334eu	/* "N31N" */
#define N31N_VER		1u
#define N31N_VER3		3u	/* compact: 8 bytes a run, see below */
#define N31N_MAX_EXTENTS	70000u
#define N31E_MAGIC		0x4531334eu	/* "N31E": why there is no map */
#define N31N_BM_BYTES		1088u
#define PCACHE_SLOTS		8u

struct n31n_extent {
	u32 img_lba4k, count4k, vpn_start, ftl_lba0;
};

struct n31n_hdr {
	u32 magic, version, total_sectors512, num_extents;
	u32 vblk_pages, sects_per_page, die_blocks, unmapped_vpn;
	u32 crc32, test_vpn, test_ftl_lba, flags;
	u8  good_bank_bm[N31N_BM_BYTES];
};

struct pcache {
	u32 ce, row, age;
	bool valid;
	u32 meta[4][4];
	u8 *data;			/* 16 KB */
};

struct nanda {
	void __iomem *fmc;
	u8 *dma;			/* 16 KB, uncached */
	dma_addr_t dma_phys;
	struct n31n_hdr hdr;
	struct n31n_extent *ext;
	struct pcache pc[PCACHE_SLOTS];
	u32 tick, mode;
	u64 reads, hits, tag_errors;
	struct mutex lock;
	struct blk_mq_tag_set tags;
	struct gendisk *disk;
	int major;
	u8 last_st;
};

/* The only MMIO write in this file. */
static inline void fmc_store(struct nanda *n, u32 off, u32 v)
{
	writel(v, n->fmc + off);
}

static inline u32 fmc_r(struct nanda *n, u32 off)
{
	return readl(n->fmc + off);
}

#define fmc_w(n, off, v) ({						\
	BUILD_BUG_ON_MSG(!__builtin_constant_p(off) || !FMC_W_OK(off),	\
			 "nano7 nand: register not writable here");	\
	fmc_store(n, off, v);						\
})

#define fmc_go(n, v) ({							\
	BUILD_BUG_ON_MSG(!__builtin_constant_p(v) || !FMC_GO_READ_OK(v), \
			 "nano7 nand: not a read transfer");		\
	fmc_store(n, 0x04, v);						\
})

#define nand_cmd(n, c) ({						\
	BUILD_BUG_ON_MSG(!__builtin_constant_p(c) || !NAND_CMD_READ_OK(c), \
			 "nano7 nand: not a read command");		\
	__nand_cmd(n, c);						\
})

/* ---- FMC bus primitives (n31_nand.c) --------------------------------- */

/*
 * Tight polls with a real time limit. readl_poll_timeout_atomic() with no
 * delay counts its limit as one nanosecond a loop, and a loop here is an
 * uncached register read: "100 ms" was about 10^11 loops, hours. With this
 * kernel's no-preemption build and one CPU, a status bit that never came
 * would stop everything else for good: the panel refresh, the hold-Home
 * check (a frozen screen with Home doing nothing, as on an iPod, 2 Dec;
 * not shown to be the cause). The clock is read every 64 loops; a timeout
 * is named in the kernel log and the read fails (-EIO) instead.
 */
static unsigned int nanda_timeouts;

static int fmc_poll(struct nanda *n, u32 off, u32 mask, u32 val, bool any, u32 us)
{
	ktime_t end = ktime_add_us(ktime_get(), us);
	unsigned int i = 0;
	u32 v;

	for (;;) {
		v = readl(n->fmc + off);
		if (any ? (v & mask) != 0 : (v & mask) == val)
			return 0;
		if (!(++i & 63) && ktime_after(ktime_get(), end)) {
			v = readl(n->fmc + off);	/* once more, after the limit */
			if (any ? (v & mask) != 0 : (v & mask) == val)
				return 0;
			nanda_timeouts++;
			pr_warn_ratelimited("nanda: FMC +%02x: no %s %08x after %u us (reads %08x; %u timeouts so far)\n",
					    off, any ? "bit of" : "match for", any ? mask : val, us, v,
					    nanda_timeouts);
			return -ETIMEDOUT;
		}
		cpu_relax();
	}
}

static int wait_any(struct nanda *n, u32 off, u32 mask, u32 us)
{
	return fmc_poll(n, off, mask, 0, true, us);
}

static int wait_eq(struct nanda *n, u32 off, u32 mask, u32 val, u32 us)
{
	return fmc_poll(n, off, mask, val, false, us);
}

static int fmc_wt(struct nanda *n, u32 m)
{
	int r = wait_any(n, 0x48, m, FMC_WAIT_US);

	if (r && m != FMC_POLL_BIT)
		return -EIO;
	if (m == FMC_POLL_BIT)
		fmc_go(n, 0x20);
	fmc_w(n, 0x48, m);
	mb();
	return r ? -EIO : 0;
}

static int __nand_cmd(struct nanda *n, u32 c)
{
	fmc_store(n, 0x08, c);	/* c is checked by nand_cmd() */
	mb();
	return fmc_wt(n, 2);
}

static int fmc_addr_lo(struct nanda *n, unsigned int cnt, u32 a0)
{
	fmc_w(n, 0x0c, a0);
	fmc_w(n, 0x2c, cnt - 1);
	fmc_go(n, 0x01);
	mb();
	return fmc_wt(n, 4);
}

static int fmc_addr8(struct nanda *n, u32 a0, u32 a1)
{
	fmc_w(n, 0x10, a1);
	return fmc_addr_lo(n, 8, a0);
}

static void fmc_sel(struct nanda *n, unsigned int ce, u32 tm)
{
	fmc_w(n, 0x00, tm | ((1u << ce) << 1) | 1u);
	mb();
}

static void fmc_desel(struct nanda *n)
{
	fmc_w(n, 0x00, 1u);
	mb();
}

static void fmc_quiesce(struct nanda *n)
{
	fmc_desel(n);
	fmc_go(n, 0x20);
	fmc_w(n, 0x48, 0xffffffffu);
	fmc_w(n, 0x14, 0);
	fmc_w(n, 0x24, 0);
	fmc_w(n, 0x28, 0);
	mb();
	udelay(1000);
}

static int fmc_data_in(struct nanda *n, u32 *buf, unsigned int len)
{
	unsigned int i, stall;
	int r;

	fmc_w(n, 0x30, len - 1);
	fmc_w(n, 0x14, 1);
	fmc_w(n, 0x24, 0);
	fmc_go(n, 0x22);
	mb();
	r = fmc_wt(n, 8);
	if (r)
		return r;
	fmc_w(n, 0x30, 3);
	fmc_w(n, 0x14, 0x100);
	fmc_w(n, 0x00, fmc_r(n, 0x00) & 0xfefffbffu);
	fmc_w(n, 0x28, 0);
	fmc_go(n, 0x1e0);
	mb();
	for (i = 0, stall = 0; i < len / 4; ) {
		u32 w = fmc_r(n, 0x80);

		if ((fmc_r(n, 0x28) & 0xff) == ((i * 4 + 4) & 0xff)) {
			buf[i++] = w;
			stall = 0;
		} else if (++stall > 8192) {
			r = -EIO;
			break;
		}
	}
	fmc_w(n, 0x48, 0x00100000u);
	fmc_go(n, 0x20);
	mb();
	return r;
}

static int fmc_poll_ca(struct nanda *n, u8 *st)
{
	int r;

	fmc_w(n, 0x48, FMC_POLL_BIT);
	fmc_go(n, 0xca);
	mb();
	r = wait_any(n, 0x48, FMC_POLL_BIT, FMC_WAIT_US);
	*st = fmc_r(n, 0x4c) & 0xff;
	fmc_go(n, 0x30020);
	fmc_w(n, 0x48, FMC_STAT_POLL_CLR);
	mb();
	n->last_st = *st;
	return r ? -EIO : 0;
}

static int fmc_wait_all(struct nanda *n, u32 mask)
{
	int r = wait_eq(n, 0x48, mask, mask, FMC_WAIT_US);

	fmc_w(n, 0x48, mask);
	mb();
	return r ? -EIO : 0;
}

static void fmc_ppn_epilogue(struct nanda *n)
{
	unsigned int tries;
	u8 st;

	if (!nand_cmd(n, 0x77) && !nand_cmd(n, 0x79)) {
		for (tries = 0; tries < 256; tries++) {
			if (fmc_poll_ca(n, &st))
				break;
			if ((st & PPN_CTRL_IDLE_MASK) == PPN_CTRL_IDLE_MASK)
				break;
			udelay(2);
		}
	}
	fmc_w(n, 0x00, FMC_CS_PROBE);
	mb();
}

/* Non-destructive READ ID at run timing, as the first step of the iOS
 * kernel's fmc_probe_ce(). (The iOS kernel then falls back to a reset and a
 * power-state SET FEATURES; this driver has neither and gives up.) */
static int fmc_probe_ce(struct nanda *n, unsigned int ce, u32 id[2])
{
	id[0] = id[1] = 0;
	fmc_sel(n, ce, FMC_RUN_TM);
	if (!nand_cmd(n, 0x90) && !fmc_addr_lo(n, 1, 0))
		fmc_data_in(n, id, 8);
	fmc_desel(n);
	return (id[0] & 0xffffff) == 0x4e5050 ? 0 : -ENODEV;	/* "PPN" */
}

/* ---- Page reads (n31_nand.c fmc_issue_read / fmc_finish_dma) --------- */

static int fmc_issue_read(struct nanda *n, unsigned int ce, u32 row)
{
	int r;

	fmc_w(n, 0x00, FMC_TM_READ_DMA | ((1u << ce) << 1) | 1u);
	fmc_w(n, 0x48, 0x0ff00ffeu);
	mb();
	r = nand_cmd(n, 0x0a);
	if (!r)
		r = fmc_addr8(n, 0x00004040u, row);
	if (!r)
		r = nand_cmd(n, 0x37);
	fmc_w(n, 0x00, FMC_CS_PROBE);
	mb();
	return r;
}

static void fmc_meta(struct nanda *n, u32 m[4])
{
	m[0] = fmc_r(n, 0x60);
	m[1] = fmc_r(n, 0x64);
	m[2] = fmc_r(n, 0x68);
	m[3] = fmc_r(n, 0x6c);
}

static int fmc_finish_dma(struct nanda *n, unsigned int ce, u32 meta[4][4],
			  u8 *out)
{
	unsigned int s;
	int r, st_fail = 0;
	u8 st = 0;

	fmc_w(n, 0x00, FMC_TM_READ_DMA | ((1u << ce) << 1) | 1u);
	fmc_w(n, 0x48, 0x0ff00ffeu);
	mb();
	r = nand_cmd(n, 0x77);
	if (!r)
		r = nand_cmd(n, 0x7d);
	if (!r)
		r = fmc_poll_ca(n, &st);
	if (!r && (st & 0x10))
		st_fail = 1;
	if (!r && !st_fail)
		r = nand_cmd(n, 0x7a);
	if (!r && !st_fail) {
		fmc_w(n, 0x48, FMC_STAT_XFER_BOTH);
		fmc_w(n, 0x30, 0x0f);
		fmc_w(n, 0x58, 0x20);
		fmc_go(n, 0x32);
		mb();
		r = fmc_wt(n, 8);
		if (!r) {
			fmc_w(n, 0x30, 0x3ff);
			fmc_w(n, 0x58, 0x01);
			fmc_go(n, 0x62);
			fmc_w(n, 0x40, 0x1102);
			mb();
			r = wait_eq(n, 0x40, 2, 0, FMC_WAIT_US) ? -EIO : 0;
		}
		if (!r) {
			fmc_meta(n, meta[0]);
			fmc_w(n, 0x34, ((u32)n->dma_phys) | 0x80000000u);
			fmc_w(n, 0x38, 7);
			mb();
			r = fmc_wt(n, 8);
		}
		for (s = 0; !r && s < 4; s++) {
			fmc_w(n, 0x14, 0x102); fmc_w(n, 0x18, 1); fmc_go(n, 0x1e2);
			mb();
			r = fmc_wait_all(n, FMC_STAT_XFER_BOTH);
			if (r)
				break;
			fmc_w(n, 0x14, 0x201); fmc_w(n, 0x18, 2); fmc_go(n, 0x1e2);
			mb();
			r = fmc_wait_all(n, FMC_STAT_XFER_BOTH);
			if (r)
				break;
			fmc_w(n, 0x14, 0x102); fmc_w(n, 0x18, 1); fmc_go(n, 0x1e2);
			mb();
			r = fmc_wait_all(n, FMC_STAT_XFER_BOTH);
			if (r)
				break;
			if (s < 3) {
				fmc_w(n, 0x30, 0x0f);
				fmc_w(n, 0x58, 0x20);
				fmc_go(n, 0x32);
				mb();
				r = fmc_wt(n, 8);
				if (r)
					break;
				fmc_w(n, 0x14, 0x201);
				fmc_w(n, 0x18, 2);
				fmc_w(n, 0x30, 0x3ff);
				fmc_go(n, 0x1e2);
				fmc_w(n, 0x40, 0x1102);
				mb();
				r = wait_eq(n, 0x40, 2, 0, FMC_WAIT_US) ? -EIO : 0;
				if (r)
					break;
				fmc_meta(n, meta[s + 1]);
				r = wait_any(n, 0x48, 0x00100000u, FMC_WAIT_US) ? -EIO : 0;
				if (r)
					break;
				fmc_w(n, 0x34, ((u32)n->dma_phys + (s + 1) * 4096) |
				      0x80000000u);
				fmc_w(n, 0x38, 7);
				mb();
				r = fmc_wait_all(n, FMC_STAT_XFER_BOTH);
			} else {
				fmc_w(n, 0x14, 0x200);
				fmc_w(n, 0x18, 2);
				fmc_w(n, 0x30, 0x3ff);
				fmc_go(n, 0x1a0);
				mb();
				r = fmc_wait_all(n, 0x00100000u);
			}
		}
	}
	fmc_ppn_epilogue(n);
	if (r)
		return -EIO;
	if (st_fail)
		return -EBADMSG;
	mb();
	memcpy(out, n->dma, 16384);
	return 0;
}

/* mode 4: DMA, 4 sectors; mode 1: PIO, 4 sectors (8-byte address) */
static int fmc_read_page(struct nanda *n, unsigned int mode, unsigned int ce,
			 u32 row, u32 meta[4][4], u8 *out)
{
	unsigned int s, k;
	int r, st_fail = 0;
	u8 st = 0;

	if (mode == 4) {
		r = fmc_issue_read(n, ce, row);
		if (r) {
			fmc_ppn_epilogue(n);
			return -EIO;
		}
		return fmc_finish_dma(n, ce, meta, out);
	}
	fmc_w(n, 0x38, 7);
	fmc_sel(n, ce, FMC_TM_READ_DMA);
	fmc_w(n, 0x48, 0x0ff00ffeu);
	fmc_w(n, 0x81c, 1);
	mb();
	r = nand_cmd(n, 0x0a);
	if (!r)
		r = fmc_addr8(n, 0x00004040u, row);
	if (!r)
		r = nand_cmd(n, 0x37);
	if (!r)
		r = nand_cmd(n, 0x77);
	if (!r)
		r = nand_cmd(n, 0x7d);
	if (!r)
		r = fmc_poll_ca(n, &st);
	if (!r && (st & 0x10))
		st_fail = 1;
	if (!r && !st_fail)
		r = nand_cmd(n, 0x7a);
	for (s = 0; !r && !st_fail && s < 4; s++) {
		r = fmc_data_in(n, meta[s], 16);
		for (k = 0; !r && k < 4; k++)
			r = fmc_data_in(n, (u32 *)(out + s * 4096 + k * 1024),
					1024);
	}
	fmc_ppn_epilogue(n);
	if (r)
		return -EIO;
	return st_fail ? -EBADMSG : 0;
}

/* ---- Map: volume block -> virtual page -> chip, row, sector ---------- */

static int vpn_to_phys(struct nanda *n, u32 vpn, unsigned int *ce, u32 *row,
		       unsigned int *sect)
{
	u32 vpage = vpn >> 2, vblk, rem;
	unsigned int b, nb = 0;
	u8 bm, banks[4];

	vblk = vpage / n->hdr.vblk_pages;
	rem = vpage % n->hdr.vblk_pages;
	if (vblk >= n->hdr.die_blocks || vblk >= N31N_BM_BYTES)
		return -EINVAL;
	bm = n->hdr.good_bank_bm[vblk];
	for (b = 0; b < 4; b++)
		if (bm & (1u << b))
			banks[nb++] = b;
	if (!nb)
		return -EINVAL;
	b = banks[rem % nb];
	*ce = (b >> 1) & 1;
	*row = ((b & 1) << 19) | (vblk << 8) | (rem / nb);
	*sect = vpn & 3;
	return 0;
}

static int lookup_extent(struct nanda *n, u32 blk, u32 *vpn, u32 *lba)
{
	u32 lo = 0, hi = n->hdr.num_extents;

	while (lo < hi) {
		u32 mid = lo + ((hi - lo) >> 1);
		const struct n31n_extent *e = &n->ext[mid];

		if (blk < e->img_lba4k) {
			hi = mid;
		} else if (blk >= e->img_lba4k + e->count4k) {
			lo = mid + 1;
		} else {
			u32 ofs = blk - e->img_lba4k;

			*vpn = e->vpn_start < n->hdr.unmapped_vpn ?
			       e->vpn_start + ofs : n->hdr.unmapped_vpn;
			*lba = e->ftl_lba0 + ofs;
			return 0;
		}
	}
	return -ENOENT;
}

static const u8 zero4k[4096];

/* One 4 KB block of the volume; blocks not in the map read as zeros. */
static int read_block(struct nanda *n, u32 blk, const u8 **out)
{
	struct pcache *slot = NULL;
	unsigned int ce, sect, i;
	u32 vpn, lba, row;
	int r;

	if (lookup_extent(n, blk, &vpn, &lba) || vpn >= n->hdr.unmapped_vpn) {
		*out = zero4k;
		return 0;
	}
	if (vpn_to_phys(n, vpn, &ce, &row, &sect))
		return -EIO;
	for (i = 0; i < PCACHE_SLOTS; i++) {
		if (n->pc[i].valid && n->pc[i].ce == ce && n->pc[i].row == row) {
			slot = &n->pc[i];
			n->hits++;
			break;
		}
	}
	if (!slot) {
		slot = &n->pc[0];
		for (i = 1; i < PCACHE_SLOTS; i++)
			if (!n->pc[i].valid || n->pc[i].age < slot->age)
				slot = &n->pc[i];
		slot->valid = false;
		r = fmc_read_page(n, n->mode, ce, row, slot->meta, slot->data);
		n->reads++;
		if (r) {
			fmc_quiesce(n);
			return -EIO;
		}
		slot->ce = ce;
		slot->row = row;
		slot->valid = true;
	}
	slot->age = ++n->tick;
	if ((n->hdr.flags & 1) && slot->meta[sect][2] != lba) {
		if (n->tag_errors++ < 8)
			pr_warn("nanda: block %u: flash tag 0x%x, expected 0x%x\n",
				blk, slot->meta[sect][2], lba);
		slot->valid = false;
		return -EIO;
	}
	*out = slot->data + sect * 4096;
	return 0;
}

/* ---- Block device ---------------------------------------------------- */

static blk_status_t nanda_queue_rq(struct blk_mq_hw_ctx *hctx,
				   const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct nanda *n = hctx->queue->queuedata;
	sector_t pos = blk_rq_pos(rq);
	struct req_iterator iter;
	blk_status_t sts = BLK_STS_OK;
	struct bio_vec bv;

	blk_mq_start_request(rq);
	if (req_op(rq) != REQ_OP_READ) {
		blk_mq_end_request(rq, BLK_STS_IOERR);	/* read-only */
		return BLK_STS_OK;
	}
	mutex_lock(&n->lock);
	rq_for_each_segment(bv, rq, iter) {
		u8 *buf = bvec_kmap_local(&bv);
		unsigned int done = 0;

		while (done < bv.bv_len) {
			unsigned int off = (pos & 7) * 512;
			unsigned int len = min(bv.bv_len - done, 4096 - off);
			const u8 *src;

			if (pos >= n->hdr.total_sectors512 ||
			    read_block(n, pos >> 3, &src)) {
				sts = BLK_STS_IOERR;
				break;
			}
			memcpy(buf + done, src + off, len);
			done += len;
			pos += len >> 9;
		}
		kunmap_local(buf);
		if (sts)
			break;
	}
	mutex_unlock(&n->lock);
	blk_mq_end_request(rq, sts);
	return BLK_STS_OK;
}

static int nanda_open(struct gendisk *disk, blk_mode_t mode)
{
	return (mode & BLK_OPEN_WRITE) ? -EROFS : 0;
}

static const struct blk_mq_ops nanda_mq_ops = {
	.queue_rq = nanda_queue_rq,
};

static const struct block_device_operations nanda_fops = {
	.owner = THIS_MODULE,
	.open = nanda_open,
};

static ssize_t nand_stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct nanda *n = dev_to_disk(dev)->private_data;

	return sysfs_emit(buf, "mode %u page_reads %llu cache_hits %llu tag_errors %llu extents %u\n",
			  n->mode, n->reads, n->hits, n->tag_errors,
			  n->hdr.num_extents);
}
static DEVICE_ATTR_RO(nand_stats);

static struct attribute *nanda_attrs[] = { &dev_attr_nand_stats.attr, NULL };
static const struct attribute_group nanda_group = { .attrs = nanda_attrs };
static const struct attribute_group *nanda_groups[] = { &nanda_group, NULL };

/* ---- Probe ----------------------------------------------------------- */

/* What the iOS app leaves when it could not make a map ("N31E"). */
struct n31e_record {
	u32 magic, version, step, detail;
	u32 die_blocks, num_ces, dies_per_ce, num_banks;
	u32 bm_stride, sects_per_page, page_bits, block_bits;
	u32 row_addr_bytes, full_addr_bytes, ftl_base, disk_lba0;
};

static void nanda_why(struct device *dev, const void __iomem *map)
{
	static const char *const steps[] = {
		"?", "the volume's first block could not be read",
		"the volume is not FAT32 or HFS+ (or has a bad size)",
		"the iPod software's tables could not be walked",
		"the volume has no written block",
		"the volume is in too many pieces even for the compact map",
		"?", "?", "?",
		"this flash layout is not one Linux can read yet",
	};
	struct n31e_record e;

	memcpy_fromio(&e, map, sizeof(e));
	if (e.magic != N31E_MAGIC) {
		dev_info(dev, "no storage map from the iOS app (magic 0x%08x): start Linux from the iOS app's list\n",
			 e.magic);
		return;
	}
	dev_info(dev, "no storage map: the iOS app stopped at step %u (%s), detail %u\n",
		 e.step, e.step < ARRAY_SIZE(steps) ? steps[e.step] : "?", e.detail);
	dev_info(dev, "flash: %u CE x %u die x %u banks, %u blocks, page bits %u, block bits %u, %u sectors/page, address %u/%u bytes; volume at FTL 0x%x, disk at 0x%x\n",
		 e.num_ces, e.dies_per_ce, e.num_banks, e.die_blocks, e.page_bits,
		 e.block_bits, e.sects_per_page, e.row_addr_bytes,
		 e.full_addr_bytes, e.ftl_base, e.disk_lba0);
}

/*
 * Maps: v1 is the header, the good-bank map and 16-byte runs
 * {img_lba4k, count4k, vpn_start, ftl_lba0}. v3 (a volume in more pieces
 * than v1 holds) is the same header and good-bank map, then {ftl_base, 3
 * reserved}, then 8-byte runs {vpn_start, count4k} that follow each other
 * from block 0; both CRCs cover everything after the 48-byte header.
 */
static int nanda_load_map(struct device *dev, struct nanda *n,
			  const void __iomem *map, size_t size)
{
	size_t ext_bytes, body;
	u32 crc, i, blk;
	u8 *tmp;

	memcpy_fromio(&n->hdr, map, sizeof(n->hdr));
	if (n->hdr.magic != N31N_MAGIC ||
	    (n->hdr.version != N31N_VER && n->hdr.version != N31N_VER3)) {
		nanda_why(dev, map);
		return -ENODEV;
	}
	if (!n->hdr.num_extents || n->hdr.num_extents > N31N_MAX_EXTENTS ||
	    !n->hdr.total_sectors512 || !n->hdr.vblk_pages ||
	    n->hdr.unmapped_vpn == 0) {
		dev_err(dev, "storage map has bad counts (%u runs)\n", n->hdr.num_extents);
		return -EINVAL;
	}
	if (n->hdr.version == N31N_VER)
		body = N31N_BM_BYTES + (size_t)n->hdr.num_extents * 16;
	else
		body = N31N_BM_BYTES + 16 + (size_t)n->hdr.num_extents * 8;
	if (offsetof(struct n31n_hdr, good_bank_bm) + body > size) {
		dev_err(dev, "storage map too big (%u runs)\n", n->hdr.num_extents);
		return -EINVAL;
	}
	tmp = vmalloc(body);
	if (!tmp)
		return -ENOMEM;
	memcpy_fromio(tmp, map + offsetof(struct n31n_hdr, good_bank_bm), body);
	crc = ~crc32_le(~0u, tmp, body);
	if (crc != n->hdr.crc32) {
		vfree(tmp);
		dev_err(dev, "storage map damaged (CRC 0x%08x, expected 0x%08x)\n",
			crc, n->hdr.crc32);
		return -EINVAL;
	}
	ext_bytes = n->hdr.num_extents * sizeof(struct n31n_extent);
	n->ext = vmalloc(ext_bytes);	/* kept: the driver cannot be unbound */
	if (!n->ext) {
		vfree(tmp);
		return -ENOMEM;
	}
	if (n->hdr.version == N31N_VER) {
		memcpy(n->ext, tmp + N31N_BM_BYTES, ext_bytes);
	} else {
		const u32 *x = (const u32 *)(tmp + N31N_BM_BYTES);
		const u32 *r = x + 4;
		u32 ftl_base = x[0];

		for (i = 0, blk = 0; i < n->hdr.num_extents; i++) {
			n->ext[i].img_lba4k = blk;
			n->ext[i].count4k = r[2 * i + 1];
			n->ext[i].vpn_start = r[2 * i];
			n->ext[i].ftl_lba0 = ftl_base + blk;
			blk += r[2 * i + 1];
		}
	}
	vfree(tmp);
	dev_info(dev, "storage map v%u: %u runs, %u MB\n", n->hdr.version,
		 n->hdr.num_extents, n->hdr.total_sectors512 >> 11);
	return 0;
}

static int nanda_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct queue_limits lim = {
		.logical_block_size = 512,
		.physical_block_size = 4096,
		.max_hw_sectors = 256,
		.features = 0,
	};
	void __iomem *map;
	struct resource *res;
	static const unsigned int modes[2] = { 4, 1 };
	struct nanda *n;
	u32 id[2], vpn, lba, row;
	unsigned int ce, sect, i;
	const u8 *blk0;
	int r;

	n = devm_kzalloc(dev, sizeof(*n), GFP_KERNEL);
	if (!n)
		return -ENOMEM;
	mutex_init(&n->lock);
	n->fmc = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(n->fmc))
		return PTR_ERR(n->fmc);
	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!res)
		return -EINVAL;
	map = devm_ioremap(dev, res->start, resource_size(res));
	if (!map)
		return -ENOMEM;
	r = nanda_load_map(dev, n, map, resource_size(res));
	if (r)
		return r;

	n->dma = dmam_alloc_coherent(dev, 16384, &n->dma_phys, GFP_KERNEL);
	if (!n->dma)
		return -ENOMEM;
	for (i = 0; i < PCACHE_SLOTS; i++) {
		n->pc[i].data = devm_kmalloc(dev, 16384, GFP_KERNEL);
		if (!n->pc[i].data)
			return -ENOMEM;
	}

	if (fmc_r(n, 0x00) != FMC_CS_PROBE)
		fmc_w(n, 0x00, FMC_CS_PROBE);
	fmc_w(n, 0x38, 7);
	for (ce = 0; ce < 2; ce++) {
		r = fmc_probe_ce(n, ce, id);
		dev_info(dev, "flash chip %u: %s (id %08x %08x)\n", ce,
			 r ? "no answer" : "PPN", id[0], id[1]);
		if (r)
			return -ENODEV;
	}

	/* Pick the read mode as the iOS kernel does: DMA first, then PIO; a
	 * mode counts only if the test page carries the expected FTL tag. */
	vpn = n->hdr.test_vpn ? n->hdr.test_vpn : n->ext[0].vpn_start;
	lba = n->hdr.test_vpn ? n->hdr.test_ftl_lba : n->ext[0].ftl_lba0;
	if (vpn_to_phys(n, vpn, &ce, &row, &sect))
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(modes) && !n->mode; i++) {
		r = fmc_read_page(n, modes[i], ce, row, n->pc[0].meta,
				  n->pc[0].data);
		dev_info(dev, "read mode %u: rc %d, tag 0x%x (expected 0x%x)\n",
			 modes[i], r, n->pc[0].meta[sect][2], lba);
		if (!r && n->pc[0].meta[sect][2] == lba)
			n->mode = modes[i];
		else
			fmc_quiesce(n);
	}
	if (!n->mode) {
		dev_err(dev, "no read mode gave the expected flash tag: storage not used\n");
		return -EIO;
	}
	r = read_block(n, 0, &blk0);
	if (r)
		return r;
	dev_info(dev, "volume start: %s\n",
		 blk0[510] == 0x55 && blk0[511] == 0xaa ? "FAT boot sector" :
		 "unknown");

	n->tags.ops = &nanda_mq_ops;
	n->tags.nr_hw_queues = 1;
	n->tags.queue_depth = 4;
	n->tags.numa_node = NUMA_NO_NODE;
	n->tags.flags = BLK_MQ_F_BLOCKING;
	r = blk_mq_alloc_tag_set(&n->tags);
	if (r)
		return r;
	n->disk = blk_mq_alloc_disk(&n->tags, &lim, n);
	if (IS_ERR(n->disk)) {
		blk_mq_free_tag_set(&n->tags);
		return PTR_ERR(n->disk);
	}
	n->major = register_blkdev(0, "nanda");
	n->disk->major = n->major;
	n->disk->first_minor = 0;
	n->disk->minors = 1;
	n->disk->fops = &nanda_fops;
	n->disk->private_data = n;
	snprintf(n->disk->disk_name, sizeof(n->disk->disk_name), "nanda");
	set_capacity(n->disk, n->hdr.total_sectors512);
	set_disk_ro(n->disk, true);
	r = device_add_disk(dev, n->disk, nanda_groups);
	if (r) {
		put_disk(n->disk);
		blk_mq_free_tag_set(&n->tags);
		return r;
	}
	dev_info(dev, "/dev/nanda: %u MB, read-only, %u map runs\n",
		 n->hdr.total_sectors512 >> 11, n->hdr.num_extents);
	return 0;
}

static const struct of_device_id nanda_of_match[] = {
	{ .compatible = "apple,s5l8740-nand-ro" },
	{ }
};

static struct platform_driver nanda_driver = {
	.probe = nanda_probe,
	.driver = {
		.name = "nano7-nand-ro",
		.of_match_table = nanda_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(nanda_driver);
