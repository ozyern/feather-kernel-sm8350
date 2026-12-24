/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Mirror printk into the firmware's ramoops reservation from setup_arch() on.
 * The 5.4 vendor kernel's pmsg zone starts here, so after a warm reset the log
 * is available there as /sys/fs/pstore/pmsg-ramoops-0.
 */
#ifdef CONFIG_SM8350_BRINGUP
#include <linux/arm-smccc.h>
#include <linux/console.h>
#include <linux/io.h>
#include <linux/sizes.h>
#include <linux/string.h>

#define SM8350_RAMLOG_PHYS	0xe9a80000UL
#define SM8350_RAMLOG_EARLY	(SZ_256K - SZ_4K) /* early_ioremap() limit */
#define SM8350_RAMLOG_SIZE	SZ_2M
#define SM8350_RAMLOG_HDR	12
#define SM8350_RAMLOG_SIG	0x43474244 /* struct persistent_ram_buffer */

static void __iomem *sm8350_ramlog;
static u32 sm8350_ramlog_size = SM8350_RAMLOG_EARLY;
static u32 sm8350_ramlog_len = 16; /* after the head.S marker */

/* Keep the oldest messages: the start of a failed boot matters most. */
static void sm8350_ramlog_write(struct console *con, const char *s, unsigned int n)
{
	u32 room = sm8350_ramlog_size - SM8350_RAMLOG_HDR - sm8350_ramlog_len;

	n = min(n, room);
	/* Skip refused 5.4 modules and SELinux audits, they flood the log. */
	if (!n || strnstr(s, ".this_module section size", n) || strnstr(s, " avc: ", n))
		return;
	memcpy_toio(sm8350_ramlog + SM8350_RAMLOG_HDR + sm8350_ramlog_len, s, n);
	sm8350_ramlog_len += n;
	writel(SM8350_RAMLOG_SIG, sm8350_ramlog);
	writel(0, sm8350_ramlog + 4);
	writel(sm8350_ramlog_len, sm8350_ramlog + 8);
	mb();
}

static struct console sm8350_ramlog_console = {
	.name	= "ramlog",
	.write	= sm8350_ramlog_write,
	.flags	= CON_PRINTBUFFER | CON_ANYTIME | CON_ENABLED,
	.index	= -1,
};

static void __init sm8350_ramlog_init(void)
{
	sm8350_ramlog = early_ioremap(SM8350_RAMLOG_PHYS, SM8350_RAMLOG_EARLY);
	if (sm8350_ramlog)
		register_console(&sm8350_ramlog_console);
}

/*
 * head.S armed the hypervisor watchdog. Keep it fed until the limit given by
 * sm8350_reboot_after=<seconds>, or turn it off when no limit is set.
 */
#include <linux/reboot.h>
#include <linux/sched/debug.h>
#include <linux/timer.h>

#define SM8350_WDT_CONTROL	0x86000005
#define SM8350_WDT_PET		0x86000007
#define SM8350_PET_SECS		10

static unsigned int sm8350_reboot_after;

static int __init sm8350_reboot_after_setup(char *arg)
{
	return kstrtouint(arg, 0, &sm8350_reboot_after);
}
early_param("sm8350_reboot_after", sm8350_reboot_after_setup);

static void sm8350_bringup_tick(struct timer_list *t)
{
	static unsigned int elapsed;
	struct arm_smccc_res res;

	if (elapsed >= sm8350_reboot_after) {
		sm8350_ramlog_len = 0;
		pr_emerg("SM8350: bring-up time limit reached, restarting\n");
		show_state();
		emergency_restart();
	}
	arm_smccc_1_1_smc(SM8350_WDT_PET, 0, &res);
	elapsed += SM8350_PET_SECS;
	mod_timer(t, jiffies + SM8350_PET_SECS * HZ);
}
static DEFINE_TIMER(sm8350_bringup_timer, sm8350_bringup_tick);

/* A restart that hangs ends 20 seconds later, with all tasks in the log. */
static int sm8350_bringup_reboot(struct notifier_block *nb, unsigned long action, void *data)
{
	sm8350_ramlog_len = 0;
	pr_emerg("SM8350: restart requested\n");
	if (sm8350_reboot_after)
		sm8350_reboot_after = SM8350_PET_SECS;
	return NOTIFY_DONE;
}

static struct notifier_block sm8350_bringup_reboot_nb = {
	.notifier_call = sm8350_bringup_reboot,
	.priority = INT_MAX,
};

static int __init sm8350_bringup_init(void)
{
	struct arm_smccc_res res;
	void __iomem *early = sm8350_ramlog, *full;

	full = early ? ioremap(SM8350_RAMLOG_PHYS, SM8350_RAMLOG_SIZE) : NULL;
	if (full) {
		console_lock();
		sm8350_ramlog = full;
		sm8350_ramlog_size = SM8350_RAMLOG_SIZE;
		console_unlock();
		early_iounmap(early, SM8350_RAMLOG_EARLY);
	}

	register_reboot_notifier(&sm8350_bringup_reboot_nb);
	if (sm8350_reboot_after)
		mod_timer(&sm8350_bringup_timer, jiffies + HZ);
	else
		arm_smccc_1_1_smc(SM8350_WDT_CONTROL, 2, &res);
	return 0;
}
early_initcall(sm8350_bringup_init);
#else
static inline void sm8350_ramlog_init(void) { }
#endif
