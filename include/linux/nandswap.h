/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * NANDSWAP —— OPPO「内存扩展」语义的轻量实现。
 *
 * OPPO 原版驱动（drivers/soc/oplus/oplus_nandswap/）没有随 OSS 发布，
 * 这里按它在内核公共代码里留下的挂钩点，以及 ColorOS 用户态
 * /product/bin/init.oplus.nandswap.sh 的实际用法反推实现：
 *
 *   - 用户态用 `swapon <dev> -p 2020` 启用扩展区，
 *     内核按优先级识别并打 SWP_NANDSWAP 标记
 *   - 该设备的空闲页从常规 swap 水位中扣除，
 *     避免“扩展出来的内存”稀释 kswapd 的回收判断
 *   - 控制节点在 /proc/nandswap/ 目录下
 */
#ifndef _LINUX_NANDSWAP_H
#define _LINUX_NANDSWAP_H

#include <linux/types.h>

struct swap_info_struct;

#ifdef CONFIG_NANDSWAP

/* 内存扩展设备的固定优先级，远高于 zram 的 100（OPPO 原值） */
#define SWAP_NANDSWAP_PRIO	2020

/* 被标记为 nandswap 的 swap 设备；未启用时为 NULL */
extern struct swap_info_struct *nandswap_si;

extern void nandswap_register(struct swap_info_struct *si);
extern void nandswap_unregister(struct swap_info_struct *si);

static inline bool is_nandswap_si(struct swap_info_struct *si)
{
	return nandswap_si && nandswap_si == si;
}

#else /* !CONFIG_NANDSWAP */

static inline void nandswap_register(struct swap_info_struct *si) { }
static inline void nandswap_unregister(struct swap_info_struct *si) { }
static inline bool is_nandswap_si(struct swap_info_struct *si)
{
	return false;
}

#endif /* CONFIG_NANDSWAP */

#endif /* _LINUX_NANDSWAP_H */
