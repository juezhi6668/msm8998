/*
 * drivers/soc/qcom/serial_num.c
 *
 * 暴露 /proc/serial_num，给 libmt（vendor.xiaomi.hardware.mtdservice）读设备序列号用的。
 *
 * 来源：MiCode/Xiaomi_Kernel_OpenSource sagit-p-oss 分支
 *       drivers/soc/qcom/serial_num.c，即 commit afe34a9767f6ecb224fcdf609fec291560ffdc49
 *       "drivers: soc: Import xiaomi serial num driver"。
 *
 * 本机适配说明（重要）：
 *   原驱动依赖设备树节点 qcom,sn-fuse 的 "sn-base"/"fuse-state" 寄存器地址，
 *   而这条 4.4.302 内核的 dts（arch/arm64/boot/dts/qcom/xiaomi/sagit-msm8998-mtp.dtsi）
 *   里并没有这个节点，小米也没有开源对应地址映射，硬填地址有读飞风险。
 *   这里改为调用内核已 EXPORT_SYMBOL 的 socinfo_get_serial_number()，
 *   它和 /sys/devices/soc0/serial_number 同源：实测 1928358225 = 0x72f06951，
 *   与官方 Android 9 上 /proc/serial_num 的输出完全一致。
 *   因此不需要任何设备树节点，开机即可用。
 *
 * 输出格式与官方驱动保持逐字一致：seq_printf("0x%x\n", sn)
 *   -> "0x72f06951\n"，libmt 用 __open_2 + read 8 字节得到 "0x72f069"，与 A9 上行为一致。
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/export.h>
#include <linux/init.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/sched.h>
#include <asm/uaccess.h>

/* drivers/soc/qcom/socinfo.c 里定义了并 EXPORT_SYMBOL 了它，这条分支没有公开头文件 */
extern uint32_t socinfo_get_serial_number(void);

static int sn_read(struct seq_file *m, void *v)
{
	seq_printf(m, "0x%x\n", socinfo_get_serial_number());
	return 0;
}

static int sn_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, sn_read, NULL);
}

static const struct file_operations sn_fops = {
	.open		= sn_proc_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

/* 官方驱动还会建 /proc/fuse_state（libmt 并不读它），保留这个接口但输出 0 */
static int fuse_read(struct seq_file *m, void *v)
{
	seq_printf(m, "0x0,0x0,0x0\n");
	return 0;
}

static int fuse_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, fuse_read, NULL);
}

static const struct file_operations fuse_fops = {
	.open		= fuse_proc_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int __init sn_fuse_init(void)
{
	proc_create("serial_num", 0444, NULL, &sn_fops);
	proc_create("fuse_state", 0444, NULL, &fuse_fops);
	pr_info("SN interface initialized (socinfo)\n");
	return 0;
}

static void __exit sn_fuse_exit(void)
{
	remove_proc_entry("serial_num", NULL);
	remove_proc_entry("fuse_state", NULL);
}

device_initcall(sn_fuse_init);
module_exit(sn_fuse_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Xiaomi serial num interface (socinfo backed)");
