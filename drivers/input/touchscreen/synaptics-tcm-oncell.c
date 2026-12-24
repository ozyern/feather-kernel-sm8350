// SPDX-License-Identifier: GPL-2.0-only
/* Synaptics S3908 TouchComm on-cell I2C.
 * Protocol reference: Oplus synaptics_tcm_oncell, copyright 2018-2020 Oplus.
 * No flash update, Android input policy, or vendor userspace ABI is required.
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/input/touchscreen.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#include <drm/drm_panel.h>

#include "synaptics-tcm-oncell-protocol.h"

#define CREATE_TRACE_POINTS
#include <trace/events/martini_touch.h>

#define TCM_MARKER 0xa5
#define TCM_PADDING 0x5a
#define TCM_OK 0x01
#define TCM_CONTINUED_READ 0x03
#define TCM_IDENTIFY_REPORT 0x10
#define TCM_TOUCH_REPORT 0x11
#define TCM_IDENTIFY 0x02
#define TCM_APP_INFO 0x20
#define TCM_SET_DYNAMIC_CONFIG 0x24
/* Header, a two contact report in the vendor layout and the padding byte. */
#define TCM_TOUCH_READ_SIZE 36
/* Damaged reports in a row before the controller is reset. */
#define S3908_MAX_BAD_REPORTS 50
#define S3908_RECOVERY_TRIES 5
#define TCM_SET_REPORT_CONFIG 0x26
#define TCM_GET_REPORT_CONFIG 0x25
#define TCM_ENABLE_REPORT 0x05
#define TCM_DISABLE_REPORT 0x06
#define TCM_RUN_APPLICATION 0x14
#define TCM_MODE_APPLICATION 0x01
#define TCM_MODE_BOOTLOADER 0x0b
#define TCM_MODE_TDDI_BOOTLOADER 0x0c
#define TCM_APP_BOOTING 0x01
#define TCM_APP_UPDATING 0x02
#define TCM_MIN_READ_SIZE 9
#define TCM_MAX_READ_SIZE 256
#define TCM_BUFFER_SIZE 4096
#define TCM_MAX_CONFIG 1024


struct s3908 {
	struct i2c_client *client;
	struct input_dev *input;
	struct touchscreen_properties prop;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[2];
	struct mutex lock;
	struct work_struct recovery;
	u8 *rx;
	u8 *tx;
	u8 *scratch;
	unsigned int read_size;
	u8 code;
	u8 command;
	u8 firmware_mode;
	u16 length, max_write, max_x, max_y, max_objects;
	unsigned int min_read, bad_reports;
	bool identified;
	bool stopping;
	bool irq_stopped;
	/* The controller only answers while the panel has power. */
	struct drm_panel_follower follower;
	bool follows_panel;
	/* Report layout confirmed by the firmware when it is not ours. */
	u8 layout[64];
	bool stock_layout;
};


/* Martini native 6.18 Touch-to-Render CPU boost + full ColorOS /proc/touchpanel/ ABI */
#include <linux/cpufreq.h>
#include <linux/pm_qos.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>

static struct s3908 *g_martini_ts;
static struct freq_qos_request martini_tb_req[3];
static bool martini_tb_ready;
static struct delayed_work martini_tb_release_work;
static unsigned long martini_tb_last_jiffies;

static const unsigned int martini_tb_cpus[3] = { 0, 4, 7 };
static const s32 martini_tb_freqs_normal[3] = { 1324800, 1555200, 1804800 };
static const s32 martini_tb_freqs_game[3]   = { 1555200, 1996800, 2380800 };

static struct proc_dir_entry *g_tp_proc_dir;
static u32 g_tp_game_switch = 1;
static u32 g_tp_smooth_level = 3;
static u32 g_tp_sensitive_level = 3;
static u32 g_tp_limit_enable;
static u32 g_tp_direction;
static u32 g_tp_double_tap;
static u32 g_tp_fp_enable = 1;
static u16 g_tp_last_x, g_tp_last_y;

static int s3908_command(struct s3908 *ts, u8 cmd, const u8 *payload, size_t len);

static int martini_s3908_set_dc(struct s3908 *ts, u8 id, u16 val)
{
	u8 payload[3] = { id, val & 0xff, (val >> 8) & 0xff };
	int ret;

	if (!ts || ts->stopping)
		return -ENODEV;
	mutex_lock(&ts->lock);
	ret = s3908_command(ts, TCM_SET_DYNAMIC_CONFIG, payload, sizeof(payload));
	mutex_unlock(&ts->lock);
	return ret;
}

static void martini_tb_init_once(void)
{
	int i;

	if (martini_tb_ready)
		return;
	for (i = 0; i < 3; i++) {
		struct cpufreq_policy *pol = cpufreq_cpu_get(martini_tb_cpus[i]);
		if (pol) {
			freq_qos_add_request(&pol->constraints, &martini_tb_req[i],
					     FREQ_QOS_MIN, FREQ_QOS_MIN_DEFAULT_VALUE);
			cpufreq_cpu_put(pol);
		}
	}
	martini_tb_ready = true;
}

static void martini_tb_release_fn(struct work_struct *work)
{
	int i;

	if (!martini_tb_ready)
		return;
	for (i = 0; i < 3; i++)
		if (martini_tb_req[i].qos)
			freq_qos_update_request(&martini_tb_req[i], FREQ_QOS_MIN_DEFAULT_VALUE);
}

static void martini_tb_kick(void)
{
	unsigned long now = jiffies;
	const s32 *freqs = g_tp_game_switch ? martini_tb_freqs_game : martini_tb_freqs_normal;
	unsigned int hold_ms = g_tp_game_switch ? 180 : (80 + g_tp_smooth_level * 20);
	int i;

	if (!martini_tb_ready) {
		INIT_DELAYED_WORK(&martini_tb_release_work, martini_tb_release_fn);
		martini_tb_init_once();
	}
	if (time_after(now, martini_tb_last_jiffies + msecs_to_jiffies(40))) {
		martini_tb_last_jiffies = now;
		for (i = 0; i < 3; i++)
			if (martini_tb_req[i].qos)
				freq_qos_update_request(&martini_tb_req[i], freqs[i]);
	}
	mod_delayed_work(system_highpri_wq, &martini_tb_release_work, msecs_to_jiffies(hold_ms));
}

#define DEFINE_TP_PROC_U32(fname, var, dc_id_expr, dc_val_expr) \
static int tp_##fname##_show(struct seq_file *m, void *v) \
{ \
	seq_printf(m, "%u\n", var); \
	return 0; \
} \
static int tp_##fname##_open(struct inode *inode, struct file *file) \
{ \
	return single_open(file, tp_##fname##_show, NULL); \
} \
static ssize_t tp_##fname##_write(struct file *file, const char __user *buf, \
				  size_t count, loff_t *ppos) \
{ \
	char kbuf[32]; \
	u32 val = 0; \
	u8 dc_id = (dc_id_expr); \
	if (count >= sizeof(kbuf)) \
		return -EINVAL; \
	if (copy_from_user(kbuf, buf, count)) \
		return -EFAULT; \
	kbuf[count] = '\0'; \
	if (kstrtou32(strim(kbuf), 0, &val)) \
		return -EINVAL; \
	var = val; \
	if (dc_id && g_martini_ts) \
		martini_s3908_set_dc(g_martini_ts, dc_id, (dc_val_expr)); \
	return count; \
} \
static const struct proc_ops tp_##fname##_fops = { \
	.proc_open = tp_##fname##_open, \
	.proc_read = seq_read, \
	.proc_write = tp_##fname##_write, \
	.proc_lseek = seq_lseek, \
	.proc_release = single_release, \
}

DEFINE_TP_PROC_U32(game_switch_enable, g_tp_game_switch, 0xc6, val ? 2 : 1);
DEFINE_TP_PROC_U32(smooth_level, g_tp_smooth_level, 0xc9, (u16)val);
DEFINE_TP_PROC_U32(sensitive_level, g_tp_sensitive_level, 0xca, (u16)val);
DEFINE_TP_PROC_U32(oplus_tp_limit_enable, g_tp_limit_enable, 0x0b, (u16)val);
DEFINE_TP_PROC_U32(oplus_tp_direction, g_tp_direction, 0, 0);
DEFINE_TP_PROC_U32(double_tap_enable, g_tp_double_tap, 0, 0);
DEFINE_TP_PROC_U32(fp_enable, g_tp_fp_enable, 0, 0);

static int tp_coordinate_show(struct seq_file *m, void *v)
{
	seq_printf(m, "0,%u:%u,0:0,0:0,0:0,0:0,0:0\n", g_tp_last_x, g_tp_last_y);
	return 0;
}
static int tp_coordinate_open(struct inode *inode, struct file *file)
{
	return single_open(file, tp_coordinate_show, NULL);
}
static const struct proc_ops tp_coordinate_fops = {
	.proc_open = tp_coordinate_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static void martini_tp_proc_init(struct s3908 *ts)
{
	g_martini_ts = ts;
	if (g_tp_proc_dir)
		return;
	g_tp_proc_dir = proc_mkdir("touchpanel", NULL);
	if (!g_tp_proc_dir)
		return;
	proc_create("game_switch_enable", 0666, g_tp_proc_dir, &tp_game_switch_enable_fops);
	proc_create("smooth_level", 0666, g_tp_proc_dir, &tp_smooth_level_fops);
	proc_create("sensitive_level", 0666, g_tp_proc_dir, &tp_sensitive_level_fops);
	proc_create("oplus_tp_limit_enable", 0666, g_tp_proc_dir, &tp_oplus_tp_limit_enable_fops);
	proc_create("oplus_tp_direction", 0666, g_tp_proc_dir, &tp_oplus_tp_direction_fops);
	proc_create("double_tap_enable", 0666, g_tp_proc_dir, &tp_double_tap_enable_fops);
	proc_create("fp_enable", 0666, g_tp_proc_dir, &tp_fp_enable_fops);
	proc_create("coordinate", 0444, g_tp_proc_dir, &tp_coordinate_fops);
}

static int s3908_recv(struct s3908 *ts)
{
	unsigned int total, offset, chunk;
	int ret;

	ts->code = 0xff;
	ts->length = 0;
	/* Match the stock 5.4 predictive read after the first header. */
	offset = ts->read_size;
	ret = i2c_master_recv(ts->client, ts->rx, offset);
	if (ret != offset)
		return ret < 0 ? ret : -EIO;
	if (ts->rx[0] != TCM_MARKER) {
		dev_info_ratelimited(&ts->client->dev, "bad header %*ph\n",
				     min(offset, 8U), ts->rx);
		trace_s3908_probe_stage("bad-header", -ENOMSG, ts->client->irq,
					ts->command, ts->rx[0], 0, offset);
		return -ENOMSG;
	}
	ts->code = ts->rx[1];
	ts->length = get_unaligned_le16(ts->rx + 2);
	if (ts->code == 0 || ts->code == 2 || ts->code == TCM_CONTINUED_READ) {
		ts->length = 0;
		return -EAGAIN;
	}
	total = ts->length + 5;
	if (total > TCM_BUFFER_SIZE)
		return -EMSGSIZE;
	for (; offset < total; offset += chunk) {
		chunk = min(total - offset, TCM_MAX_READ_SIZE - 2U);
		/* A final padding-only byte does not need a continued transaction. */
		if (chunk == 1) {
			ts->rx[offset] = TCM_PADDING;
			continue;
		}
		ret = i2c_master_recv(ts->client, ts->scratch, chunk + 2);
		if (ret != chunk + 2)
			return ret < 0 ? ret : -EIO;
		if (ts->scratch[0] != TCM_MARKER || ts->scratch[1] != TCM_CONTINUED_READ)
			return -EPROTO;
		memcpy(ts->rx + offset, ts->scratch + 2, chunk);
	}
	if (ts->rx[total - 1] != TCM_PADDING)
		return -EPROTO;
	ts->read_size = clamp(total, max_t(unsigned int, ts->min_read, TCM_MIN_READ_SIZE),
			      (unsigned int)TCM_MAX_READ_SIZE);
	return 0;
}

static int s3908_cache_identify(struct s3908 *ts)
{
	u16 max_write;

	if (ts->length < 24)
		return -EPROTO;
	max_write = get_unaligned_le16(ts->rx + 4 + 22);
	if (max_write && max_write < 3)
		return -EPROTO;
	ts->firmware_mode = ts->rx[5];
	ts->max_write = max_write;
	ts->identified = true;
	return 0;
}

/* Stock S3908 reset consumes the unsolicited identification before get-info.
 * Our IRQ is disabled during setup, so receive that report synchronously.
 */
static int s3908_wait_identify_report(struct s3908 *ts)
{
	unsigned long end = jiffies + msecs_to_jiffies(1000);
	int ret;

	ts->command = 0;
	do {
		ret = s3908_recv(ts);
		/* The I2C target can answer before it queues its reset report. */
		if (ret && ret != -EAGAIN && ret != -ENOMSG && ret != -EPROTO)
			return ret;
		if (!ret && ts->code == TCM_IDENTIFY_REPORT)
			return s3908_cache_identify(ts);
		usleep_range(1000, 2000);
	} while (time_before(jiffies, end));
	return -ETIMEDOUT;
}

/* Commands run only while the threaded IRQ is disabled (probe, recovery,
 * resume). Polling here avoids waiting for an IRQ we have just disabled.
 */
static int s3908_command(struct s3908 *ts, u8 cmd, const u8 *payload, size_t len)
{
	unsigned long end = jiffies + msecs_to_jiffies(1000);
	unsigned int off, size, chunk, limit;
	int ret;

	ts->command = cmd;
	if (len > TCM_MAX_CONFIG)
		return -EMSGSIZE;
	put_unaligned_le16(len, ts->tx);
	if (len)
		memcpy(ts->tx + 2, payload, len);
	size = len + 2;
	limit = ts->max_write ? min_t(unsigned int, ts->max_write, 256) : 256;
	if (limit < 3)
		return -EPROTO;
	for (off = 0; off < size; off += chunk) {
		chunk = min(size - off, limit - 1);
		ts->scratch[0] = off ? 0x01 : cmd;
		memcpy(ts->scratch + 1, ts->tx + off, chunk);
		ret = i2c_master_send(ts->client, ts->scratch, chunk + 1);
		if (ret != chunk + 1)
			return ret < 0 ? ret : -EIO;
	}
	do {
		usleep_range(1000, 2000);
		ret = s3908_recv(ts);
		if (ret == -EAGAIN || ret == -ENOMSG || ret == -EPROTO)
			continue;
		if (ret)
			return ret;
		if (ts->code == TCM_OK)
			return 0;
		/* Identify reports update the cached mode even during a transition.
		 * They are not an ordinary CMD_IDENTIFY response: stock treats a
		 * reset during other commands as a failed command.
		 */
		if (ts->code == TCM_IDENTIFY_REPORT) {
			ret = s3908_cache_identify(ts);
			if (ret)
				return ret;
			if (cmd != TCM_RUN_APPLICATION)
				return -ECONNRESET;
			if (ts->firmware_mode == TCM_MODE_APPLICATION)
				return 0;
			continue;
		}
		if (ts->code < TCM_IDENTIFY_REPORT || ts->code == 0xff)
			return -EREMOTEIO;
		/* Reset-identification and touch reports may precede the response. */
	} while (time_before(jiffies, end));
	return -ETIMEDOUT;
}

static int s3908_identify(struct s3908 *ts)
{
	int ret;

	ret = s3908_command(ts, TCM_IDENTIFY, NULL, 0);
	if (ret)
		return ret;
	return s3908_cache_identify(ts);
}

static int s3908_start_application(struct s3908 *ts)
{
	int ret, i;

	ret = s3908_wait_identify_report(ts);
	/* Match the stock I2C retry delay after a transient read failure. */
	if (ret == -EIO || ret == -ENXIO || ret == -EREMOTEIO) {
		msleep(20);
		ret = s3908_wait_identify_report(ts);
	}
	/* A controller without an unsolicited reset report can still answer the
	 * explicit query after the reset report times out.
	 */
	if (ret == -ETIMEDOUT)
		ret = s3908_identify(ts);
	trace_s3908_probe_stage("identify", ret, ts->client->irq, ts->command, ts->code,
				ts->firmware_mode, ts->length);
	if (ret)
		return ret;
	dev_info(&ts->client->dev, "TCM identified: mode %#x, max write %u\n",
		 ts->firmware_mode, ts->max_write);
	if (ts->firmware_mode == TCM_MODE_APPLICATION)
		return 0;
	if (ts->firmware_mode != TCM_MODE_BOOTLOADER &&
	    ts->firmware_mode != TCM_MODE_TDDI_BOOTLOADER)
		return -ENODEV;

	/* The on-cell controller stores its application in flash. Start that
	 * existing application as the stock reset path does; this command does
	 * not erase or program firmware.
	 */
	ret = s3908_command(ts, TCM_RUN_APPLICATION, NULL, 0);
	if (ret)
		return ret;
	if (ts->firmware_mode == TCM_MODE_APPLICATION)
		return 0;
	/* Some firmware acknowledges the command before the transition. */
	ret = s3908_wait_identify_report(ts);
	if (!ret && ts->firmware_mode == TCM_MODE_APPLICATION)
		return 0;
	if (ret && ret != -ETIMEDOUT)
		return ret;
	for (i = 0; i < 10; i++) {
		ret = s3908_identify(ts);
		if (ret)
			return ret;
		if (ts->firmware_mode == TCM_MODE_APPLICATION)
			return 0;
		if (ts->firmware_mode != TCM_MODE_BOOTLOADER &&
		    ts->firmware_mode != TCM_MODE_TDDI_BOOTLOADER)
			return -ENODEV;
		msleep(100);
	}
	return -ETIMEDOUT;
}

static void s3908_release_contacts(struct s3908 *ts)
{
	if (!ts->input)
		return;
	input_mt_sync_frame(ts->input);
	if (ts->stock_layout)
		input_report_key(ts->input, BTN_TOOL_FINGER, 0);
	input_sync(ts->input);
	martini_tb_kick();
}

static int s3908_configure(struct s3908 *ts)
{
	/* Firmware report interpreter opcodes from the vendor TCM protocol. */
	static const u8 config[] = {
		24, 8, /* active object count */
		1,     /* foreach active object */
		6, 4, 7, 4, 8, 16, 9, 16, /* slot, classification, x, y */
		3, 0,  /* foreach end, report end */
	};
	static const u8 stock_config[] = {
		16, 8, 198, 48,	/* double tap, gesture information */
		1,		/* foreach active object */
		6, 4, 7, 4, 8, 16, 9, 16, 11, 12, 12, 12, 203, 32,
		3, 0,
	};
	u8 *report_config;
	u8 report = TCM_TOUCH_REPORT;
	u16 cfg_size, x, y, objects, status;
	int ret, i;

	ret = s3908_start_application(ts);
	if (ret) {
		dev_err(&ts->client->dev,
			"TCM application start failed: %d, identified %u, mode %#x, command %#x, status %#x, payload %u\n",
			ret, ts->identified, ts->firmware_mode, ts->command,
			ts->code, ts->length);
		return ret;
	}
	for (i = 0; i < 10; i++) {
		ret = s3908_command(ts, TCM_APP_INFO, NULL, 0);
		if (ret)
			return ret;
		if (ts->length < 38)
			return -EPROTO;
		status = get_unaligned_le16(ts->rx + 4 + 2);
		if (!status)
			break;
		if (status != TCM_APP_BOOTING && status != TCM_APP_UPDATING) {
			dev_err(&ts->client->dev, "TCM application status %#x\n", status);
			return -ENODEV;
		}
		msleep(100);
	}
	if (i == 10)
		return -ETIMEDOUT;
	cfg_size = get_unaligned_le16(ts->rx + 4 + 12);
	x = get_unaligned_le16(ts->rx + 4 + 32);
	y = get_unaligned_le16(ts->rx + 4 + 34);
	objects = get_unaligned_le16(ts->rx + 4 + 36);
	if (!x || !y || !objects || objects > S3908_MAX_CONTACTS ||
	    cfg_size < sizeof(config) || cfg_size > TCM_MAX_CONFIG ||
	    get_unaligned_le16(ts->rx + 4 + 14) < 1 + objects * 5)
		return -EPROTO;
	if (ts->input && (x != ts->max_x || y != ts->max_y || objects != ts->max_objects))
		return -EINVAL;
	ts->max_x = x;
	ts->max_y = y;
	ts->max_objects = objects;
	report_config = kzalloc(cfg_size, GFP_KERNEL);
	if (!report_config)
		return -ENOMEM;
	memcpy(report_config, config, sizeof(config));
	ret = s3908_command(ts, TCM_DISABLE_REPORT, &report, 1);
	if (ret) {
		kfree(report_config);
		return ret;
	}
	ret = s3908_command(ts, TCM_SET_REPORT_CONFIG, report_config, cfg_size);
	if (!ret)
		ret = s3908_command(ts, TCM_GET_REPORT_CONFIG, NULL, 0);
	if (ret) {
		kfree(report_config);
		return ret;
	}
	ts->stock_layout = ts->length < sizeof(config) ||
			   memcmp(ts->rx + 4, config, sizeof(config));
	if (ts->stock_layout) {
		/* Some firmware only takes the layout of the vendor driver. */
		memset(report_config, 0, cfg_size);
		memcpy(report_config, stock_config, min_t(u16, cfg_size, sizeof(stock_config)));
		ret = s3908_command(ts, TCM_SET_REPORT_CONFIG, report_config, cfg_size);
		if (!ret)
			ret = s3908_command(ts, TCM_GET_REPORT_CONFIG, NULL, 0);
		if (ret) {
			kfree(report_config);
			return ret;
		}
		memset(ts->layout, 0, sizeof(ts->layout));
		memcpy(ts->layout, ts->rx + 4, min_t(u16, ts->length, sizeof(ts->layout)));
		dev_info(&ts->client->dev, "TCM report layout %*ph\n", 32, ts->layout);
	}
	kfree(report_config);
	ret = s3908_command(ts, TCM_ENABLE_REPORT, &report, 1);
	if (ret)
		return ret;

	/* Martini S3908: disable doze sleep & enable high report rate (600 Hz) */
	{
		static const struct { u8 id; u16 val; const char *name; } dc_cfg[] = {
			{ 0x01, 1, "no_doze" },
			{ 0xc6, 2, "report_rate_600hz" },
			{ 0xcb, 1, "game_mode" },
		};
		int d;

		for (d = 0; d < ARRAY_SIZE(dc_cfg); d++) {
			u8 payload[3] = {
				dc_cfg[d].id,
				dc_cfg[d].val & 0xff,
				(dc_cfg[d].val >> 8) & 0xff,
			};
			int dret = s3908_command(ts, TCM_SET_DYNAMIC_CONFIG,
						 payload, sizeof(payload));
			dev_info(&ts->client->dev, "S3908 DC %s (0x%02x=%u): ret=%d\n",
				 dc_cfg[d].name, dc_cfg[d].id, dc_cfg[d].val, dret);
		}
	}
	martini_tp_proc_init(ts);
	/*
	 * The controller may replace a report between the two reads that a longer
	 * one takes. Read a usual report at once.
	 */
	ts->min_read = TCM_TOUCH_READ_SIZE;
	ts->read_size = TCM_TOUCH_READ_SIZE;
	return 0;
}

static void s3908_reset(struct s3908 *ts)
{
	ts->read_size = TCM_MIN_READ_SIZE;
	ts->min_read = TCM_MIN_READ_SIZE;
	ts->bad_reports = 0;
	ts->max_write = 0;
	ts->firmware_mode = 0;
	ts->identified = false;
	gpiod_set_value_cansleep(ts->reset, 1); /* logical assert, physical low */
	msleep(10);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(80);
}

static int s3908_register_input(struct s3908 *ts)
{
	struct device *dev = &ts->client->dev;
	struct input_dev *input;
	int ret;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	/* Name of the vendor driver, the ROM looks for it. */
	input->name = "touchpanel";
	input->id.bustype = BUS_I2C;
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, ts->max_x, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, ts->max_y, 0, 0);
	if (ts->stock_layout) {
		/* Axes and ranges of the vendor driver, the ROM rejects palms by them. */
		input_set_abs_params(input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
		input_set_abs_params(input, ABS_MT_WIDTH_MAJOR, 0, 0, 0, 0);
		input_set_abs_params(input, ABS_MT_PRESSURE, 0, 0, 0, 0);
		input_set_capability(input, EV_KEY, BTN_TOOL_FINGER);
	}
	touchscreen_parse_properties(input, true, &ts->prop);
	ret = input_mt_init_slots(input, ts->max_objects, INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(input);
	if (ret)
		return ret;
	ts->input = input;
	dev_info(dev, "TCM application ready: %ux%u, %u contacts\n",
		 ts->max_x, ts->max_y, ts->max_objects);
	return 0;
}

static void s3908_recover(struct work_struct *work)
{
	struct s3908 *ts = container_of(work, struct s3908, recovery);
	int ret, i;

	mutex_lock(&ts->lock);
	if (ts->stopping)
		goto out;
	s3908_release_contacts(ts);
	for (i = 0; i < S3908_RECOVERY_TRIES; i++) {
		s3908_reset(ts);
		ret = s3908_configure(ts);
		if (!ret)
			break;
		msleep(50);
	}
	if (!ret && !ts->input)
		ret = s3908_register_input(ts);
	if (ret) {
		dev_err(&ts->client->dev, "TCM recovery failed: %d\n", ret);
		goto out;
	}
	ts->irq_stopped = false;
	enable_irq(ts->client->irq);
out:
	mutex_unlock(&ts->lock);
}

static irqreturn_t s3908_irq(int irq, void *data)
{
	struct s3908 *ts = data;
	struct s3908_contact contacts[S3908_MAX_CONTACTS];
	bool touching = false;
	int ret, i;

	mutex_lock(&ts->lock);
	if (ts->stopping || ts->irq_stopped)
		goto out;
	ret = s3908_recv(ts);
	if (ret == -EAGAIN)
		goto out;
	if (ret)
		goto bad;
	if (ts->code == TCM_IDENTIFY_REPORT)
		goto recover;
	if (ts->code != TCM_TOUCH_REPORT)
		goto out;
	if (ts->stock_layout)
		ret = s3908_decode_layout(ts->layout, sizeof(ts->layout), ts->rx + 4,
					  ts->length, ts->max_objects, ts->max_x,
					  ts->max_y, contacts);
	else
		ret = s3908_decode_contacts(ts->rx + 4, ts->length, ts->max_objects,
					    ts->max_x, ts->max_y, contacts);
	if (ret < 0)
		goto bad;
	ts->bad_reports = 0;
	for (i = 0; i < ret; i++) {
		struct s3908_contact *c = &contacts[i];
		bool active = c->classification == 1 || c->classification == 2;

		input_mt_slot(ts->input, c->slot);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, active);
		if (!active)
			continue;
		touchscreen_report_pos(ts->input, &ts->prop, c->x, c->y, true);
		touching = true;
		if (ts->stock_layout) {
			/* Only the low byte is the size. */
			u8 size = max_t(u8, c->major & 0xff, 1);

			input_report_abs(ts->input, ABS_MT_TOUCH_MAJOR, size);
			input_report_abs(ts->input, ABS_MT_WIDTH_MAJOR, 1);
			input_report_abs(ts->input, ABS_MT_PRESSURE, size);
		}
	}
	input_mt_sync_frame(ts->input);
	if (ts->stock_layout)
		input_report_key(ts->input, BTN_TOOL_FINGER, touching);
	input_sync(ts->input);
	goto out;
bad:
	/* The next report has the full state again, a reset loses the touch. */
	if (++ts->bad_reports < S3908_MAX_BAD_REPORTS) {
		dev_dbg_ratelimited(&ts->client->dev, "skip report: %d, code %#x, %u bytes\n",
				    ret, ts->code, ts->length);
		if (ret != -EPROTO && ret != -ENOMSG)
			usleep_range(1000, 2000);
		goto out;
	}
recover:
	dev_warn_ratelimited(&ts->client->dev, "TCM reset/report error: %d, code %#x\n",
			     ret, ts->code);
	disable_irq_nosync(irq);
	ts->irq_stopped = true;
	if (!ts->stopping)
		queue_work(system_freezable_wq, &ts->recovery);
out:
	mutex_unlock(&ts->lock);
	return IRQ_HANDLED;
}

static void s3908_power_off(void *data)
{
	struct s3908 *ts = data;

	gpiod_set_value_cansleep(ts->reset, 1);
	regulator_bulk_disable(ARRAY_SIZE(ts->supplies), ts->supplies);
}

static int s3908_panel_prepared(struct drm_panel_follower *follower)
{
	struct s3908 *ts = container_of(follower, struct s3908, follower);

	/* Do not hold up the display, and wait for the bus on system resume. */
	mutex_lock(&ts->lock);
	ts->stopping = false;
	if (ts->irq_stopped)
		queue_work(system_freezable_wq, &ts->recovery);
	mutex_unlock(&ts->lock);
	return 0;
}

static int s3908_panel_unpreparing(struct drm_panel_follower *follower)
{
	struct s3908 *ts = container_of(follower, struct s3908, follower);

	mutex_lock(&ts->lock);
	ts->stopping = true;
	if (!ts->irq_stopped) {
		disable_irq_nosync(ts->client->irq);
		ts->irq_stopped = true;
	}
	mutex_unlock(&ts->lock);
	synchronize_irq(ts->client->irq);
	cancel_work_sync(&ts->recovery);
	mutex_lock(&ts->lock);
	/* The work may have finished with the interrupt on. */
	if (!ts->irq_stopped) {
		disable_irq_nosync(ts->client->irq);
		ts->irq_stopped = true;
	}
	s3908_release_contacts(ts);
	gpiod_set_value_cansleep(ts->reset, 1);
	mutex_unlock(&ts->lock);
	return 0;
}

static const struct drm_panel_follower_funcs s3908_follower_funcs = {
	.panel_prepared = s3908_panel_prepared,
	.panel_unpreparing = s3908_panel_unpreparing,
};

static int s3908_follow_panel(struct s3908 *ts)
{
	struct device *dev = &ts->client->dev;
	int ret;

	ts->follows_panel = true;
	ts->stopping = true;
	ts->irq_stopped = true;
	ret = devm_request_threaded_irq(dev, ts->client->irq, NULL, s3908_irq,
					IRQF_ONESHOT | IRQF_NO_AUTOEN,
					dev_name(dev), ts);
	if (ret)
		return dev_err_probe(dev, ret, "touch IRQ\n");
	ts->follower.funcs = &s3908_follower_funcs;
	ret = drm_panel_add_follower(dev, &ts->follower);
	return ret ? dev_err_probe(dev, ret, "touch panel\n") : 0;
}

static int s3908_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct s3908 *ts;
	int ret;

	trace_s3908_probe_stage("enter", 0, client->irq, 0, 0, 0, 0);
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return dev_err_probe(dev, -EOPNOTSUPP, "I2C transfers unavailable\n");
	if (client->irq <= 0)
		return dev_err_probe(dev, -ENODEV, "touch IRQ is missing\n");
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->rx = devm_kmalloc(dev, TCM_BUFFER_SIZE, GFP_KERNEL);
	ts->tx = devm_kmalloc(dev, TCM_MAX_CONFIG + 2, GFP_KERNEL);
	ts->scratch = devm_kmalloc(dev, 256, GFP_KERNEL);
	if (!ts->rx || !ts->tx || !ts->scratch)
		return -ENOMEM;
	ts->client = client;
	mutex_init(&ts->lock);
	INIT_WORK(&ts->recovery, s3908_recover);
	i2c_set_clientdata(client, ts);
	ts->supplies[0].supply = "vdd";
	ts->supplies[1].supply = "vio";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ts->supplies), ts->supplies);
	trace_s3908_probe_stage("get-supplies", ret, client->irq, 0, 0, 0, 0);
	if (ret)
		return dev_err_probe(dev, ret, "touch supplies\n");
	ts->reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	trace_s3908_probe_stage("get-reset", PTR_ERR_OR_ZERO(ts->reset),
				client->irq, 0, 0, 0, 0);
	if (IS_ERR(ts->reset))
		return dev_err_probe(dev, PTR_ERR(ts->reset), "reset GPIO\n");
	/* Stock powers the analogue rail before the I/O rail. Bulk enable may
	 * run independent regulators concurrently, which loses that ordering.
	 */
	ret = regulator_enable(ts->supplies[0].consumer);
	trace_s3908_probe_stage("enable-vdd", ret, client->irq, 0, 0, 0, 0);
	if (ret)
		return dev_err_probe(dev, ret, "enable touch vdd\n");
	ret = regulator_enable(ts->supplies[1].consumer);
	trace_s3908_probe_stage("enable-vio", ret, client->irq, 0, 0, 0, 0);
	if (ret) {
		regulator_disable(ts->supplies[0].consumer);
		return dev_err_probe(dev, ret, "enable touch vio\n");
	}
	ret = devm_add_action_or_reset(dev, s3908_power_off, ts);
	if (ret)
		return ret;
	dev_info(dev, "TCM supplies enabled: vdd %d uV, vio %d uV; reset low 10 ms, high 80 ms\n",
		 regulator_get_voltage(ts->supplies[0].consumer),
		 regulator_get_voltage(ts->supplies[1].consumer));
	if (drm_is_panel_follower(dev))
		return s3908_follow_panel(ts);
	s3908_reset(ts);
	ret = s3908_configure(ts);
	trace_s3908_probe_stage("configure", ret, client->irq, ts->command, ts->code,
				ts->firmware_mode, ts->length);
	if (ret)
		return dev_err_probe(dev, ret,
				     "S3908 initialization: command %#x, status %#x, payload %u\n",
				     ts->command, ts->code, ts->length);
	ret = s3908_register_input(ts);
	if (ret)
		return ret;
	ret = devm_request_threaded_irq(dev, client->irq, NULL, s3908_irq,
					IRQF_ONESHOT, dev_name(dev), ts);
	trace_s3908_probe_stage("request-irq", ret, client->irq, 0, 0, 0, 0);
	if (ret)
		return dev_err_probe(dev, ret, "touch IRQ\n");
	return 0;
}

static void s3908_remove(struct i2c_client *client)
{
	struct s3908 *ts = i2c_get_clientdata(client);

	if (ts->follows_panel)
		drm_panel_remove_follower(&ts->follower);
	mutex_lock(&ts->lock);
	ts->stopping = true;
	mutex_unlock(&ts->lock);
	disable_irq(client->irq);
	cancel_work_sync(&ts->recovery);
}

static int s3908_suspend(struct device *dev)
{
	struct s3908 *ts = dev_get_drvdata(dev);

	if (ts->follows_panel)
		return 0;
	mutex_lock(&ts->lock);
	ts->stopping = true;
	mutex_unlock(&ts->lock);
	disable_irq(ts->client->irq);
	cancel_work_sync(&ts->recovery);
	mutex_lock(&ts->lock);
	s3908_release_contacts(ts);
	gpiod_set_value_cansleep(ts->reset, 1);
	mutex_unlock(&ts->lock);
	return 0;
}

static int s3908_resume(struct device *dev)
{
	struct s3908 *ts = dev_get_drvdata(dev);
	int ret;

	if (ts->follows_panel)
		return 0;
	mutex_lock(&ts->lock);
	s3908_reset(ts);
	ret = s3908_configure(ts);
	if (!ret) {
		if (ts->irq_stopped) {
			ts->irq_stopped = false;
			enable_irq(ts->client->irq);
		}
		ts->stopping = false;
	}
	mutex_unlock(&ts->lock);
	/* Balance the suspend reference even on error; retain the fault reference. */
	if (ret) {
		mutex_lock(&ts->lock);
		if (!ts->irq_stopped) {
			disable_irq_nosync(ts->client->irq);
			ts->irq_stopped = true;
		}
		mutex_unlock(&ts->lock);
	}
	enable_irq(ts->client->irq);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(s3908_pm_ops, s3908_suspend, s3908_resume);
static const struct of_device_id s3908_of_match[] = {
	{ .compatible = "synaptics,s3908" }, { }
};
MODULE_DEVICE_TABLE(of, s3908_of_match);

static struct i2c_driver s3908_driver = {
	.driver = {
		.name = "synaptics-tcm-oncell",
		.of_match_table = s3908_of_match,
		.pm = pm_sleep_ptr(&s3908_pm_ops),
	},
	.probe = s3908_probe,
	.remove = s3908_remove,
};
module_i2c_driver(s3908_driver);
MODULE_DESCRIPTION("Synaptics S3908 TouchComm on-cell I2C touchscreen");
MODULE_LICENSE("GPL");
