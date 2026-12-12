/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * hybridswap 在 msm-4.4 上的兼容垫片。
 */
#ifndef _HYBRIDSWAP_COMPAT_H
#define _HYBRIDSWAP_COMPAT_H

#include <linux/types.h>
#include <linux/version.h>
#include <linux/sched.h>
#include <linux/wait.h>

/* 4.4 的 memcontrol.c 内部定义，未导出到头文件 */
#ifndef MEM_CGROUP_ID_MAX
#define MEM_CGROUP_ID_MAX	USHRT_MAX
#endif

/*
 * OPPO healthinfo 框架提供的前景任务判定。msm-4.4 没有该框架，
 * 退化为“非前台”，只影响 hybridswap 的统计分类，不影响换出逻辑。
 */
#ifndef current_is_fg
static inline bool current_is_fg(void) { return false; }
#endif

/*
 * timer_setup()/from_timer() 是 4.15 才引入的。
 * 4.4 的 setup_timer 回调签名是 void (*)(unsigned long)，把 timer 指针
 * 作为 data 传进去；arm64 上两者都是指针宽度，直接强转即可兼容。
 */
#ifndef timer_setup
#define timer_setup(timer, fn, flags) \
	setup_timer((timer), (void (*)(unsigned long))(fn), (unsigned long)(timer))
#endif
#ifndef from_timer
#define from_timer(var, callback_timer, timer_fieldname) \
	container_of(callback_timer, typeof(*var), timer_fieldname)
#endif

/* 4.4 只有 waitqueue_active() */
#ifndef wq_has_sleeper
#define wq_has_sleeper(wq)	waitqueue_active(wq)
#endif

/* 4.4 只有 time_to_tm(time_t, ...) */
#include <linux/time.h>
static inline int hybridswap_time64_to_tm(long long t, int offset, struct tm *result)
{
	time_to_tm((time_t)t, offset, result);
	return 0;
}
#define time64_to_tm(t, offset, result) hybridswap_time64_to_tm((t), (offset), (result))

/* 4.4 没有 task_state_to_char()，只用于日志输出 */
static inline char hybridswap_task_state_to_char(struct task_struct *task)
{
	switch (task->state) {
	case TASK_RUNNING:	return 'R';
	case TASK_INTERRUPTIBLE:	return 'S';
	case TASK_UNINTERRUPTIBLE:	return 'D';
	case __TASK_STOPPED:	return 'T';
	case EXIT_ZOMBIE:	return 'Z';
	default:		return 'X';
	}
}
#define task_state_to_char(t) hybridswap_task_state_to_char(t)

/* ---------------- block 层：4.4 用 bi_rw，4.8+ 才拆出 REQ_OP_* ---------------- */
#ifndef REQ_OP_READ
#define REQ_OP_READ		READ
#endif
#ifndef REQ_OP_WRITE
#define REQ_OP_WRITE		WRITE
#endif
#ifndef REQ_BACKGROUND
#define REQ_BACKGROUND		0
#endif
#ifndef REQ_SYNC
#define REQ_SYNC		(1 << __REQ_SYNC)
#endif

#define bi_opf			bi_rw
#define bio_set_dev(bio, bdev)	((bio)->bi_bdev = (bdev))
#define bio_set_op_attrs(bio, op, fl)	((bio)->bi_rw = (op) | (fl))

static inline void hybridswap_44_submit_bio(struct bio *bio)
{
	submit_bio(bio->bi_rw, bio);
}
#define submit_bio(b)		hybridswap_44_submit_bio(b)

/* ---------------- 页地址 ---------------- */
#ifndef page_to_virt
#define page_to_virt(page)	page_address(page)
#endif

/* ---------------- vmstat：4.4 只有 global_page_state() ---------------- */
#ifndef global_zone_page_state
#define global_zone_page_state(item)	global_page_state(item)
#endif
#ifndef global_node_page_state
#define global_node_page_state(item)	global_page_state(item)
#endif

/* ---------------- 内存预留页 ---------------- */
/*
 * msm-4.4 的 totalreserve_pages 是全局变量（4.19 才挪进 pglist_data），
 * swapd.c 里的 get_totalreserve_pages() 已按 4.4 语义重写，这里只做声明。
 */
extern unsigned long totalreserve_pages;

/* ---------------- memcg per-node 信息（4.4 无访问器） ---------------- */
#ifndef mem_cgroup_nodeinfo
#define mem_cgroup_nodeinfo(memcg, nid) \
	((struct mem_cgroup_per_node *)((memcg)->nodeinfo[nid]))
#endif

#endif /* _HYBRIDSWAP_COMPAT_H */
