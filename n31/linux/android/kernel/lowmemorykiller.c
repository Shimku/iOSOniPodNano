// SPDX-License-Identifier: GPL-2.0-only
/*
 * Android's low memory killer, as drivers/staging/android/lowmemorykiller.c
 * was (Google, GPL-2.0) before Linux 4.12 removed it, on this kernel's
 * shrinker API. Android 1.6 to 4.3 has no other way to close background
 * apps: ActivityManager gives every process a class (oom_adj) and expects
 * this driver to kill, when memory runs low, the process of the highest
 * class at or above the level reached, the biggest first. Without it the
 * apps piled up until the kernel's own OOM killer took whatever it took
 * (NanoEmu, 4 Dec: 2.3 with ten apps opened, ueventd killed, the next five
 * apps never came up).
 *
 * The levels are this iPod's, not Android's: Android's own (init.rc, and
 * 4.0's ActivityManager) are for phones of 256 MB and more and would close
 * the home screen whenever less than 20 MB is free, which here is always.
 * So the parameters can be read but not written; Android's attempt to write
 * them just fails, as it did without the driver.
 * minfree: pages; adj: oom_adj classes (0 the app in front, 15 the oldest
 * hidden app), compared with each process's oom_score_adj scaled the way
 * the kernel scales oom_adj.
 */
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/moduleparam.h>
#include <linux/oom.h>
#include <linux/rcupdate.h>
#include <linux/sched/mm.h>
#include <linux/sched/signal.h>
#include <linux/shrinker.h>
#include <linux/swap.h>
#include <linux/vmstat.h>

/* oom_adj 0 (front), 1 (visible), 2 (perceptible), 6 (home in 2.x), 7, 15 (hidden) */
static int lowmem_adj[6] = { 0, 1, 2, 6, 7, 15 };
static int lowmem_adj_size = 6;
/* 1.5, 2, 2.5, 3, 4, 5 MB in 4 KB pages */
static int lowmem_minfree[6] = { 384, 512, 640, 768, 1024, 1280 };
static int lowmem_minfree_size = 6;
module_param_array_named(adj, lowmem_adj, int, &lowmem_adj_size, 0444);
module_param_array_named(minfree, lowmem_minfree, int, &lowmem_minfree_size, 0444);

static pid_t pending_pid;
static unsigned long pending_until;
static unsigned int kills;
module_param(kills, uint, 0444);

static short adj_to_score(int adj)
{
	if (adj >= OOM_ADJUST_MAX)
		return OOM_SCORE_ADJ_MAX;
	return (short)(adj * OOM_SCORE_ADJ_MAX / -OOM_DISABLE);
}

static unsigned long lowmem_count(struct shrinker *s, struct shrink_control *sc)
{
	return global_node_page_state(NR_ACTIVE_ANON) + global_node_page_state(NR_ACTIVE_FILE) +
	       global_node_page_state(NR_INACTIVE_ANON) + global_node_page_state(NR_INACTIVE_FILE);
}

static unsigned long lowmem_scan(struct shrinker *s, struct shrink_control *sc)
{
	struct task_struct *tsk, *selected = NULL;
	long other_free = (long)global_zone_page_state(NR_FREE_PAGES) - (long)totalreserve_pages;
	long other_file = (long)global_node_page_state(NR_FILE_PAGES) -
			  (long)global_node_page_state(NR_SHMEM) - (long)total_swapcache_pages();
	short min_score = OOM_SCORE_ADJ_MAX + 1, sel_score = 0;
	unsigned long sel_size = 0;
	int n = min(lowmem_adj_size, lowmem_minfree_size), i, minfree = 0;
	char comm[TASK_COMM_LEN];
	pid_t pid;

	for (i = 0; i < n; i++) {
		if (other_free < lowmem_minfree[i] && other_file < lowmem_minfree[i]) {
			min_score = adj_to_score(lowmem_adj[i]);
			minfree = lowmem_minfree[i];
			break;
		}
	}
	if (min_score > OOM_SCORE_ADJ_MAX)
		return SHRINK_STOP;

	rcu_read_lock();
	/* the last one killed is still going: give it a second */
	if (pending_pid && time_before_eq(jiffies, pending_until)) {
		struct task_struct *p = find_task_by_pid_ns(pending_pid, &init_pid_ns);

		if (p && p->mm) {
			rcu_read_unlock();
			return SHRINK_STOP;
		}
	}
	for_each_process(tsk) {
		struct task_struct *p;
		unsigned long size;
		short score;

		if (tsk->flags & PF_KTHREAD)
			continue;
		p = find_lock_task_mm(tsk);
		if (!p)
			continue;
		score = p->signal->oom_score_adj;
		if (score < min_score) {
			task_unlock(p);
			continue;
		}
		size = get_mm_rss(p->mm);
		task_unlock(p);
		if (!size)
			continue;
		if (selected && (score < sel_score || (score == sel_score && size <= sel_size)))
			continue;
		selected = p;
		sel_score = score;
		sel_size = size;
	}
	if (!selected) {
		rcu_read_unlock();
		return SHRINK_STOP;
	}
	pid = task_pid_nr(selected);
	get_task_comm(comm, selected);
	send_sig(SIGKILL, selected, 0);
	pending_pid = pid;
	pending_until = jiffies + HZ;
	kills++;
	rcu_read_unlock();
	pr_info("lowmemorykiller: killed '%s' (%d), score %hd, %lu kB (free %ld kB, cache %ld kB, below %d kB)\n",
		comm, pid, sel_score, sel_size * (PAGE_SIZE / 1024), other_free * (long)(PAGE_SIZE / 1024),
		other_file * (long)(PAGE_SIZE / 1024), minfree * (int)(PAGE_SIZE / 1024));
	return sel_size;
}

static int __init lowmem_init(void)
{
	struct shrinker *s = shrinker_alloc(0, "lowmemorykiller");

	if (!s)
		return -ENOMEM;
	s->count_objects = lowmem_count;
	s->scan_objects = lowmem_scan;
	s->seeks = DEFAULT_SEEKS * 16;
	shrinker_register(s);
	return 0;
}
device_initcall(lowmem_init);
