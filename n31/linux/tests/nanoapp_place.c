/* A copy of nanort_place() from the iOS NanoApp (NanoApps apps/ios/ios.c,
 * branches cursor/nanort-boot-split and cursor/linux-boot; the Linux row
 * uses the same function). Keep the two the same. */
/* Where to put a nanort bundle of ksize bytes while this app still runs.
 * First choice: one free block (1 MiB steps) clear of the app (with its
 * margins), of everything the stub writes (regions, its 16 KiB page table)
 * and leaving nanort the biggest free block. If no single block fits (a big
 * bundle with the app in the middle of memory): the final place only has to
 * avoid what the stub writes; its head (at least min_head bytes, everything
 * the stub copies) goes there up to the app, and the rest to any free 1 MiB
 * step clear of the app, the head and the stub's writes. nanort moves the
 * rest next to the head once this app is gone (nr_bundle_gather).
 * Returns 0 if nothing fits; *head == ksize and *rest_pa == 0 for one piece. */
static int nanort_place(uint32_t ksize, uint32_t min_head, const struct xbot_region *rg, uint32_t nreg,
                        uint32_t top_pa, uint32_t app_lo, uint32_t app_hi,
                        uint32_t *stage, uint32_t *head, uint32_t *rest_pa)
{
    uint32_t img_end = NANORT_LO_PA;
    for (uint32_t i = 0; i < nreg; i++) {
        uint32_t end = rg[i].dst_pa + rg[i].copy_len + rg[i].zero_len;
        if (rg[i].dst_pa < NANORT_HI_PA && end > img_end) img_end = end;
    }
    for (int pass = 0; pass < 2; pass++) {
        uint32_t best = 0u, best_room = 0u, best_head = 0u, best_rest = 0u;
        for (uint32_t cand = NANORT_LO_PA; cand + ksize <= NANORT_HI_PA && cand >= NANORT_LO_PA; cand += 0x00100000u) {
            if (ranges_overlap(cand, ksize, top_pa, 0x4000u)) continue;
            int clash = 0;
            for (uint32_t i = 0; i < nreg && !clash; i++)
                if (ranges_overlap(cand, ksize, rg[i].dst_pa, rg[i].copy_len + rg[i].zero_len))
                    clash = 1;
            if (clash) continue;
            uint32_t h = ksize, rp = 0u;
            if (ranges_overlap(cand, ksize, app_lo, app_hi - app_lo)) {
                if (pass == 0 || cand >= app_lo) continue;
                h = (app_lo - cand) & ~0xfffu;
                if (h < min_head || h >= ksize) continue;
                uint32_t rest = ksize - h;
                for (uint32_t t = NANORT_LO_PA; t + rest <= NANORT_HI_PA && t >= NANORT_LO_PA; t += 0x00100000u) {
                    if (ranges_overlap(t, rest, app_lo, app_hi - app_lo) ||
                        ranges_overlap(t, rest, cand, h) ||
                        ranges_overlap(t, rest, top_pa, 0x4000u)) continue;
                    int c2 = 0;
                    for (uint32_t i = 0; i < nreg && !c2; i++)
                        if (ranges_overlap(t, rest, rg[i].dst_pa, rg[i].copy_len + rg[i].zero_len))
                            c2 = 1;
                    if (!c2) { rp = t; break; }
                }
                if (!rp) continue;
            }
            uint32_t below = (cand > img_end) ? cand - img_end : 0u;
            uint32_t above = NANORT_HI_PA - (cand + ksize);
            uint32_t room = (below > above) ? below : above;
            if (best == 0u || room > best_room) {
                best = cand; best_room = room; best_head = h; best_rest = rp;
            }
        }
        if (best) {
            *stage = best; *head = best_head; *rest_pa = best_rest;
            return 1;
        }
    }
    return 0;
}
