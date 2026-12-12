// SPDX-License-Identifier: GPL-2.0-only
/*
 * NANDSWAP —— OPPO「内存扩展」的轻量实现（msm-4.4 移植版）
 *
 * 接口严格对齐 ColorOS 用户态（/product/bin/init.oplus.nandswap.sh）：
 *
 *   /proc/nandswap/            目录
 *     ├── fn_enable   rw  功能开关，脚本 swapon 成功后写 1
 *     ├── dev_life    rw  设备寿命保护，0=严格 1=宽松
 *     ├── swap_limit  w   扩展区可用上限（页）
 *     ├── life_protect ro 寿命保护当前状态
 *     ├── stat_info   ro  统计信息
 *     └── swap_ctl    rw  通用控制口（同 fn_enable 语义）
 *
 * 识别方式：用户态执行
 *     swapon /dev/block/loopN -p 2020
 * 内核在 sys_swapon() 里看优先级是否等于 SWAP_NANDSWAP_PRIO(2020)，
 * 命中就打 SWP_NANDSWAP 标记并注册成 nandswap_si。
 * 这与 OPPO 的注释一致：
 *   "2020 is just a magic number, must be consistent with the
 *    definition SWAP_NANDSWAP_PRIO in include/linux/swap.h"
 */

#define pr_fmt(fmt) "nandswap: " fmt

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/swap.h>
#include <linux/nandswap.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

struct swap_info_struct *nandswap_si;

/* fn_enable：脚本在 swapon 成功后写 1 */
static bool nandswap_fn_enabled;
/* dev_life：0 = 寿命保护严格，1 = 宽松 */
static unsigned long nandswap_dev_life;
/* swap_limit：扩展区可用上限（页），0 表示不限制 */
static unsigned long nandswap_swap_limit;

static struct proc_dir_entry *nandswap_dir;

/* ---------------- 通用小工具 ---------------- */

static int nandswap_read_uint(const char __user *ubuf, size_t count,
			      unsigned long *val)
{
	char buf[32];

	if (count >= sizeof(buf))
		count = sizeof(buf) - 1;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	buf[count] = '\0';

	return kstrtoul(strim(buf), 0, val);
}

static int nandswap_uint_show(struct seq_file *m, void *v)
{
	unsigned long *target = m->private;

	seq_printf(m, "%lu\n", *target);
	return 0;
}

static int nandswap_uint_open(struct inode *inode, struct file *file)
{
	return single_open(file, nandswap_uint_show, PDE_DATA(inode));
}

static ssize_t nandswap_uint_write(struct file *file,
				   const char __user *ubuf,
				   size_t count, loff_t *ppos)
{
	unsigned long *target = PDE_DATA(file_inode(file));
	unsigned long val;
	int ret;

	ret = nandswap_read_uint(ubuf, count, &val);
	if (ret)
		return ret;

	*target = val;
	return count;
}

static const struct file_operations nandswap_uint_fops = {
	.open		= nandswap_uint_open,
	.read		= seq_read,
	.write		= nandswap_uint_write,
	.llseek		= seq_lseek,
	.release	= single_release,
};

/* ---------------- fn_enable / swap_ctl ---------------- */

static int nandswap_fn_enable_show(struct seq_file *m, void *v)
{
	seq_printf(m, "%d\n", nandswap_fn_enabled ? 1 : 0);
	return 0;
}

static int nandswap_fn_enable_open(struct inode *inode, struct file *file)
{
	return single_open(file, nandswap_fn_enable_show, NULL);
}

static ssize_t nandswap_fn_enable_write(struct file *file,
					const char __user *ubuf,
					size_t count, loff_t *ppos)
{
	unsigned long val;
	int ret;

	ret = nandswap_read_uint(ubuf, count, &val);
	if (ret)
		return ret;

	nandswap_fn_enabled = !!val;

	if (nandswap_fn_enabled)
		pr_info("enabled by userspace (backend prio %d)\n",
			SWAP_NANDSWAP_PRIO);
	else
		pr_info("disabled by userspace\n");

	return count;
}

static const struct file_operations nandswap_fn_enable_fops = {
	.open		= nandswap_fn_enable_open,
	.read		= seq_read,
	.write		= nandswap_fn_enable_write,
	.llseek		= seq_lseek,
	.release	= single_release,
};

/* ---------------- 只读信息节点 ---------------- */

static int nandswap_stat_show(struct seq_file *m, void *v)
{
	struct swap_info_struct *si = nandswap_si;

	seq_printf(m, "fn_enable:  %d\n", nandswap_fn_enabled ? 1 : 0);
	seq_printf(m, "dev_life:   %lu\n", nandswap_dev_life);
	seq_printf(m, "swap_limit: %lu\n", nandswap_swap_limit);

	if (!si) {
		seq_puts(m, "state:      inactive\n");
		return 0;
	}

	seq_puts(m, "state:      active\n");
	seq_printf(m, "type:       %d\n", si->type);
	seq_printf(m, "prio:       %d\n", si->prio);
	seq_printf(m, "pages:      %lu\n", (unsigned long)si->pages);
	seq_printf(m, "inuse:      %lu\n", (unsigned long)si->inuse_pages);
	seq_printf(m, "free:       %lu\n",
		   (unsigned long)(si->pages - si->inuse_pages));
	seq_printf(m, "swap_full:  %d\n", vm_swap_full(si) ? 1 : 0);

	return 0;
}

static int nandswap_stat_open(struct inode *inode, struct file *file)
{
	return single_open(file, nandswap_stat_show, NULL);
}

static const struct file_operations nandswap_stat_fops = {
	.open		= nandswap_stat_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int nandswap_life_protect_show(struct seq_file *m, void *v)
{
	/*
	 * 寿命保护是否生效：dev_life=0 表示严格模式（默认开启保护）。
	 * 上层只做展示，不影响换出逻辑。
	 */
	seq_printf(m, "%d\n", nandswap_dev_life ? 0 : 1);
	return 0;
}

static int nandswap_life_protect_open(struct inode *inode, struct file *file)
{
	return single_open(file, nandswap_life_protect_show, NULL);
}

static const struct file_operations nandswap_life_protect_fops = {
	.open		= nandswap_life_protect_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

/* ---------------- 注册 / 注销 ---------------- */

void nandswap_register(struct swap_info_struct *si)
{
	nandswap_si = si;
	pr_info("registered swap type %d as NANDSWAP: prio %d, %lu pages (%lu MB)\n",
		si->type, si->prio, (unsigned long)si->pages,
		(unsigned long)si->pages >> (20 - PAGE_SHIFT));
}

void nandswap_unregister(struct swap_info_struct *si)
{
	if (nandswap_si == si) {
		nandswap_si = NULL;
		pr_info("unregistered NANDSWAP\n");
	}
}

/* ---------------- 初始化 ---------------- */

static int __init nandswap_init(void)
{
	nandswap_dir = proc_mkdir("nandswap", NULL);
	if (!nandswap_dir) {
		pr_err("failed to create /proc/nandswap\n");
		return -ENOMEM;
	}

	proc_create("fn_enable", 0660, nandswap_dir, &nandswap_fn_enable_fops);
	proc_create("swap_ctl", 0660, nandswap_dir, &nandswap_fn_enable_fops);
	proc_create_data("dev_life", 0660, nandswap_dir, &nandswap_uint_fops,
			 &nandswap_dev_life);
	proc_create_data("swap_limit", 0220, nandswap_dir, &nandswap_uint_fops,
			 &nandswap_swap_limit);
	proc_create("stat_info", 0440, nandswap_dir, &nandswap_stat_fops);
	proc_create("life_protect", 0440, nandswap_dir,
		    &nandswap_life_protect_fops);

	pr_info("ready, /proc/nandswap/ created (magic prio %d)\n",
		SWAP_NANDSWAP_PRIO);
	return 0;
}

static void __exit nandswap_exit(void)
{
	if (nandswap_dir)
		proc_remove(nandswap_dir);
}

module_init(nandswap_init);
module_exit(nandswap_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("OPPO style NANDSWAP memory extension for msm-4.4");
