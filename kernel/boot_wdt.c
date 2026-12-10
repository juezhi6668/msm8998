/*
 * boot_wdt.c - Boot watchdog that force-reboots into recovery on a stuck boot.
 *
 * A low-overhead kernel thread watches for a healthy userspace boot. If
 * system_server does not stay up (e.g. bpfloader hang, or a boot-animation
 * loop caused by repeated system_server crashes) within a configurable
 * timeout, the watchdog dumps diagnostics plus the full task state to the
 * console (which pstore/ramoops captures) and reboots with
 * kernel_restart("recovery"). On MSM8998 this path uses a warm reset, so the
 * ramoops region survives and the log can be read from /sys/fs/pstore once
 * recovery has booted.
 *
 * Tunable at runtime via /sys/kernel/boot_wdt/:
 *   enable  - 0/1, master switch
 *   timeout - seconds before forcing recovery (default 180)
 *   stable  - seconds system_server must stay up to count as booted (default 20)
 *   status  - current state
 *   feed    - write anything to reset the timeout counter
 *   now     - write anything to dump state and reboot to recovery immediately
 */

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/reboot.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/err.h>
#include <linux/errno.h>

#define BOOT_WDT_POLL_SEC		5
#define BOOT_WDT_DEFAULT_TIMEOUT	180
#define BOOT_WDT_DEFAULT_STABLE		20

static int boot_wdt_enable = 1;
static unsigned int boot_wdt_timeout = BOOT_WDT_DEFAULT_TIMEOUT;
static unsigned int boot_wdt_stable = BOOT_WDT_DEFAULT_STABLE;

static unsigned long boot_wdt_start;
static unsigned int boot_wdt_stable_cnt;
static int boot_wdt_armed = 1;
static int boot_wdt_recovery;

static struct task_struct *boot_wdt_task;
static struct kobject *boot_wdt_kobj;

static bool boot_wdt_is_recovery(void)
{
	struct task_struct *p;
	bool ret = false;

	/* Normal boot cmdline on this device contains no "recovery" token
	 * (verified from ramoops). Recovery / bootloader may pass it in
	 * several forms, so match the bare word to avoid reboot loops. */
	if (saved_command_line && strstr(saved_command_line, "recovery"))
		return true;

	rcu_read_lock();
	for_each_process(p) {
		if (!strcmp(p->comm, "recovery")) {
			ret = true;
			break;
		}
	}
	rcu_read_unlock();
	return ret;
}

static bool boot_wdt_system_up(void)
{
	struct task_struct *p;
	bool ret = false;

	rcu_read_lock();
	for_each_process(p) {
		if (!strcmp(p->comm, "system_server")) {
			ret = true;
			break;
		}
	}
	rcu_read_unlock();
	return ret;
}

static void boot_wdt_dump_and_restart(const char *why)
{
	pr_emerg("BOOT_WDT: %s, rebooting to recovery\n", why);
	pr_emerg("BOOT_WDT: elapsed=%lus timeout=%us stable=%us cmdline=%s\n",
		 (jiffies - boot_wdt_start) / HZ, boot_wdt_timeout,
		 boot_wdt_stable, saved_command_line ?: "");
	pr_emerg("BOOT_WDT: ===== task state dump begin =====\n");
	show_state();
	pr_emerg("BOOT_WDT: ===== task state dump end =====\n");
	kernel_restart("recovery");
}

static int boot_wdt_thread(void *data)
{
	while (!kthread_should_stop()) {
		ssleep(BOOT_WDT_POLL_SEC);

		if (!boot_wdt_enable || !boot_wdt_armed)
			continue;

		if (boot_wdt_is_recovery()) {
			boot_wdt_recovery = 1;
			pr_info("BOOT_WDT: recovery detected, disarming\n");
			boot_wdt_armed = 0;
			continue;
		}

		if (boot_wdt_system_up()) {
			boot_wdt_stable_cnt += BOOT_WDT_POLL_SEC;
			if (boot_wdt_stable_cnt >= boot_wdt_stable) {
				pr_info("BOOT_WDT: system_server stable %us, boot OK\n",
					boot_wdt_stable_cnt);
				boot_wdt_armed = 0;
				continue;
			}
		} else {
			if (boot_wdt_stable_cnt)
				pr_info("BOOT_WDT: system_server gone, reset counter\n");
			boot_wdt_stable_cnt = 0;
		}

		if (time_after(jiffies, boot_wdt_start + boot_wdt_timeout * HZ))
			boot_wdt_dump_and_restart("boot timeout");
	}
	return 0;
}

/* ---- sysfs ---- */

static ssize_t boot_wdt_enable_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", boot_wdt_enable);
}

static ssize_t boot_wdt_enable_store(struct kobject *kobj,
				     struct kobj_attribute *attr,
				     const char *buf, size_t count)
{
	int val;
	if (kstrtoint(buf, 0, &val))
		return -EINVAL;
	boot_wdt_enable = !!val;
	return count;
}

static ssize_t boot_wdt_timeout_show(struct kobject *kobj,
				     struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%u\n", boot_wdt_timeout);
}

static ssize_t boot_wdt_timeout_store(struct kobject *kobj,
				      struct kobj_attribute *attr,
				      const char *buf, size_t count)
{
	unsigned int val;
	if (kstrtouint(buf, 0, &val) || val < BOOT_WDT_POLL_SEC)
		return -EINVAL;
	boot_wdt_timeout = val;
	return count;
}

static ssize_t boot_wdt_stable_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%u\n", boot_wdt_stable);
}

static ssize_t boot_wdt_stable_store(struct kobject *kobj,
				     struct kobj_attribute *attr,
				     const char *buf, size_t count)
{
	unsigned int val;
	if (kstrtouint(buf, 0, &val) || val < BOOT_WDT_POLL_SEC)
		return -EINVAL;
	boot_wdt_stable = val;
	return count;
}

static ssize_t boot_wdt_status_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf,
		"armed=%d enable=%d recovery=%d elapsed=%lus timeout=%us "
		"stable_cnt=%us stable=%u\n",
		boot_wdt_armed, boot_wdt_enable, boot_wdt_recovery,
		(jiffies - boot_wdt_start) / HZ, boot_wdt_timeout,
		boot_wdt_stable_cnt, boot_wdt_stable);
}

static ssize_t boot_wdt_feed_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	boot_wdt_start = jiffies;
	boot_wdt_stable_cnt = 0;
	pr_info("BOOT_WDT: fed, timeout reset\n");
	return count;
}

static ssize_t boot_wdt_now_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	boot_wdt_dump_and_restart("manual trigger");
	return count;
}

static struct kobj_attribute boot_wdt_enable_attr =
	__ATTR(enable, 0644, boot_wdt_enable_show, boot_wdt_enable_store);
static struct kobj_attribute boot_wdt_timeout_attr =
	__ATTR(timeout, 0644, boot_wdt_timeout_show, boot_wdt_timeout_store);
static struct kobj_attribute boot_wdt_stable_attr =
	__ATTR(stable, 0644, boot_wdt_stable_show, boot_wdt_stable_store);
static struct kobj_attribute boot_wdt_status_attr =
	__ATTR(status, 0444, boot_wdt_status_show, NULL);
static struct kobj_attribute boot_wdt_feed_attr =
	__ATTR(feed, 0200, NULL, boot_wdt_feed_store);
static struct kobj_attribute boot_wdt_now_attr =
	__ATTR(now, 0200, NULL, boot_wdt_now_store);

static struct attribute *boot_wdt_attrs[] = {
	&boot_wdt_enable_attr.attr,
	&boot_wdt_timeout_attr.attr,
	&boot_wdt_stable_attr.attr,
	&boot_wdt_status_attr.attr,
	&boot_wdt_feed_attr.attr,
	&boot_wdt_now_attr.attr,
	NULL,
};

static struct attribute_group boot_wdt_attr_group = {
	.attrs = boot_wdt_attrs,
};

static int __init boot_wdt_init(void)
{
	boot_wdt_kobj = kobject_create_and_add("boot_wdt", kernel_kobj);
	if (!boot_wdt_kobj)
		return -ENOMEM;
	if (sysfs_create_group(boot_wdt_kobj, &boot_wdt_attr_group)) {
		kobject_put(boot_wdt_kobj);
		return -ENOMEM;
	}

	boot_wdt_start = jiffies;
	boot_wdt_task = kthread_run(boot_wdt_thread, NULL, "boot_wdt");
	if (IS_ERR(boot_wdt_task)) {
		int ret = PTR_ERR(boot_wdt_task);
		sysfs_remove_group(boot_wdt_kobj, &boot_wdt_attr_group);
		kobject_put(boot_wdt_kobj);
		return ret;
	}

	pr_info("BOOT_WDT: armed timeout=%us stable=%us\n",
		boot_wdt_timeout, boot_wdt_stable);
	return 0;
}
late_initcall(boot_wdt_init);
