// SPDX-License-Identifier: GPL-2.0-only
/*
 * hybridswap 需要的 Android vendor hook tracepoint 定义。
 *
 * msm-4.4 没有 GKI 的 tracepoint 自动生成机制，这里用
 * CREATE_TRACE_POINTS + DEFINE_TRACE 手工建出（与
 * drivers/mihw/millet/millet_hooks.c 的做法一致）。
 *
 * 注意：mm/vmscan.c 虽然也 include 了 <trace/hooks/vmscan.h>，
 * 但那边只产生声明，定义只在本文件里生成一份。
 */
#define CREATE_TRACE_POINTS
#include <trace/hooks/vmscan.h>

DEFINE_TRACE(android_vh_mem_cgroup_alloc);
DEFINE_TRACE(android_vh_mem_cgroup_free);
DEFINE_TRACE(android_vh_mem_cgroup_css_online);
DEFINE_TRACE(android_vh_mem_cgroup_css_offline);
DEFINE_TRACE(android_vh_mem_cgroup_id_remove);
DEFINE_TRACE(android_vh_rmqueue);
DEFINE_TRACE(android_vh_tune_scan_type);
