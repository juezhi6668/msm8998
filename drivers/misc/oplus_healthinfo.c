// SPDX-License-Identifier: GPL-2.0
/*
 * oplus_healthinfo.c - minimal /proc/oplus_healthinfo provider
 *
 * OPPO's drivers/soc/oplus/healthinfo is closed source (the OSS release only
 * carries a dangling symlink into vendor/oplus/kernel/oplus_performance/).
 * The vendor HAL (vendor-oplus-hardware-performance-V1-service) reads a small
 * set of nodes from /proc/oplus_healthinfo; the only one needed for the CPU
 * usage card is "cpu_loading".
 *
 * Wire format expected by the framework, reverse engineered from
 * android.os.PerformanceManager.getHICpuLoading() consumers in PhoneManager:
 *
 *   RealtimeStatusCard$refreshDataAndUI$1$cpuDeferred$1 does
 *       s.contains("cur_cpuloading:")
 *       -> s.split("cur_cpuloading:")[1].trim().split("[^0-9]")[0].toFloat()
 *   and falls back to
 *       s.split("[^0-9]")[1].toFloat()
 *   when the prefix is absent. Emitting "cur_cpuloading:<pct>" therefore
 *   takes the first, well defined path.
 *
 * The percentage is derived from the same counters fs/proc/stat.c uses,
 * sampled between two consecutive reads.
 */

#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/kernel_stat.h>
#include <linux/cpumask.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/init.h>

#define OPLUS_HEALTHINFO_DIR	"oplus_healthinfo"

/* Ignore reads that arrive faster than this; reuse the previous value. */
#define OPLUS_LOAD_MIN_INTERVAL_MS	200

static struct proc_dir_entry *oplus_healthinfo_dir;

static DEFINE_MUTEX(oplus_load_lock);
static u64 oplus_load_last_total;
static u64 oplus_load_last_idle;
static unsigned long oplus_load_last_jiffies;
static int oplus_load_last_pct;

static void oplus_cpu_snapshot(u64 *total, u64 *idle)
{
	u64 t = 0, i = 0;
	int cpu;

	for_each_possible_cpu(cpu) {
		struct kernel_cpustat kcs = kcpustat_cpu(cpu);

		t += kcs.cpustat[CPUTIME_USER]
		   + kcs.cpustat[CPUTIME_NICE]
		   + kcs.cpustat[CPUTIME_SYSTEM]
		   + kcs.cpustat[CPUTIME_SOFTIRQ]
		   + kcs.cpustat[CPUTIME_IRQ]
		   + kcs.cpustat[CPUTIME_IDLE]
		   + kcs.cpustat[CPUTIME_IOWAIT]
		   + kcs.cpustat[CPUTIME_STEAL];

		i += kcs.cpustat[CPUTIME_IDLE];
	}

	*total = t;
	*idle = i;
}

static int oplus_cpu_loading_show(struct seq_file *m, void *v)
{
	u64 total, idle, dtotal, didle;
	int pct;

	mutex_lock(&oplus_load_lock);

	oplus_cpu_snapshot(&total, &idle);
	dtotal = total - oplus_load_last_total;
	didle = idle - oplus_load_last_idle;

	if (oplus_load_last_total == 0 || dtotal == 0 ||
	    time_before(jiffies, oplus_load_last_jiffies +
			msecs_to_jiffies(OPLUS_LOAD_MIN_INTERVAL_MS))) {
		/* Too soon to be meaningful, report what we said last time. */
		pct = oplus_load_last_pct;
	} else {
		pct = (int)((dtotal - didle) * 100 / dtotal);
		if (pct < 0)
			pct = 0;
		else if (pct > 100)
			pct = 100;

		oplus_load_last_pct = pct;
		oplus_load_last_total = total;
		oplus_load_last_idle = idle;
		oplus_load_last_jiffies = jiffies;
	}

	mutex_unlock(&oplus_load_lock);

	seq_printf(m, "cur_cpuloading:%d\n", pct);
	return 0;
}

static int oplus_cpu_loading_open(struct inode *inode, struct file *file)
{
	return single_open(file, oplus_cpu_loading_show, NULL);
}

static const struct file_operations oplus_cpu_loading_fops = {
	.owner		= THIS_MODULE,
	.open		= oplus_cpu_loading_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int __init oplus_healthinfo_init(void)
{
	oplus_healthinfo_dir = proc_mkdir(OPLUS_HEALTHINFO_DIR, NULL);
	if (!oplus_healthinfo_dir) {
		pr_err("oplus_healthinfo: failed to create /proc/%s\n",
		       OPLUS_HEALTHINFO_DIR);
		return -ENOMEM;
	}

	if (!proc_create("cpu_loading", 0444, oplus_healthinfo_dir,
			 &oplus_cpu_loading_fops)) {
		pr_err("oplus_healthinfo: failed to create cpu_loading\n");
		remove_proc_entry(OPLUS_HEALTHINFO_DIR, NULL);
		oplus_healthinfo_dir = NULL;
		return -ENOMEM;
	}

	/* Seed the baseline so the first read is a real delta. */
	mutex_lock(&oplus_load_lock);
	oplus_cpu_snapshot(&oplus_load_last_total, &oplus_load_last_idle);
	oplus_load_last_jiffies = jiffies;
	oplus_load_last_pct = 0;
	mutex_unlock(&oplus_load_lock);

	pr_info("oplus_healthinfo: /proc/%s/cpu_loading ready\n",
		OPLUS_HEALTHINFO_DIR);
	return 0;
}

static void __exit oplus_healthinfo_exit(void)
{
	if (oplus_healthinfo_dir) {
		remove_proc_entry("cpu_loading", oplus_healthinfo_dir);
		remove_proc_entry(OPLUS_HEALTHINFO_DIR, NULL);
		oplus_healthinfo_dir = NULL;
	}
}

module_init(oplus_healthinfo_init);
module_exit(oplus_healthinfo_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Minimal /proc/oplus_healthinfo provider for the OPPO performance HAL");
