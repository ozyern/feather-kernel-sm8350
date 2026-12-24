// SPDX-License-Identifier: GPL-2.0-only
/*
 * Goodix G3S optical under-display fingerprint driver + /proc/fp_id
 * Ported to Linux 6.18 (gpiod + netlink + proc_ops) for OnePlus 9RT (martini).
 */

#include <linux/cdev.h>
#include <linux/compat.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/ioctl.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/proc_fs.h>
#include <linux/regulator/consumer.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <drm/oplus_panel.h>
#include <net/netlink.h>
#include <net/sock.h>

#define GF_DEV_NAME			"goodix_fp"
#define GF_CLASS_NAME			"goodix_fp"
#define GF_INPUT_NAME			"qwerty"
#define FP_ID_STR			"G_OPTICAL_G3S"

#define GF_IOC_MAGIC			'g'
#define GF_IOC_INIT			_IOR(GF_IOC_MAGIC, 0, u8)
#define GF_IOC_EXIT			_IO(GF_IOC_MAGIC, 1)
#define GF_IOC_RESET			_IO(GF_IOC_MAGIC, 2)
#define GF_IOC_ENABLE_IRQ		_IO(GF_IOC_MAGIC, 3)
#define GF_IOC_DISABLE_IRQ		_IO(GF_IOC_MAGIC, 4)
#define GF_IOC_ENABLE_SPI_CLK		_IOW(GF_IOC_MAGIC, 5, u32)
#define GF_IOC_DISABLE_SPI_CLK		_IO(GF_IOC_MAGIC, 6)
#define GF_IOC_ENABLE_POWER		_IO(GF_IOC_MAGIC, 7)
#define GF_IOC_DISABLE_POWER		_IO(GF_IOC_MAGIC, 8)
#define GF_IOC_INPUT_KEY_EVENT		_IOW(GF_IOC_MAGIC, 9, struct gf_key)
#define GF_IOC_ENTER_SLEEP_MODE		_IO(GF_IOC_MAGIC, 10)
#define GF_IOC_GET_FW_INFO		_IOR(GF_IOC_MAGIC, 11, u8)
#define GF_IOC_REMOVE			_IO(GF_IOC_MAGIC, 12)
#define GF_IOC_CHIP_INFO		_IOW(GF_IOC_MAGIC, 13, struct gf_ioc_chip_info)
#define GF_IOC_NAV_EVENT		_IOW(GF_IOC_MAGIC, 14, u32)
#define GF_IOC_POWER_RESET		_IO(GF_IOC_MAGIC, 17)
#define GF_IOC_WAKELOCK_TIMEOUT_ENABLE	_IO(GF_IOC_MAGIC, 18)
#define GF_IOC_WAKELOCK_TIMEOUT_DISABLE	_IO(GF_IOC_MAGIC, 19)
#define GF_IOC_CLEAN_TOUCH_FLAG		_IO(GF_IOC_MAGIC, 20)
#define GF_IOC_AUTO_SEND_TOUCHDOWN	_IO(GF_IOC_MAGIC, 21)
#define GF_IOC_AUTO_SEND_TOUCHUP	_IO(GF_IOC_MAGIC, 22)

#define NETLINK_TEST			25
#define MAX_MSGSIZE			32
#define WAKELOCK_HOLD_TIME_MS		1000
#define SENDCMD_WAKELOCK_HOLD_TIME_MS	1000

enum gf_netlink_cmd {
	GF_NET_EVENT_TEST = 0,
	GF_NET_EVENT_IRQ = 1,
	GF_NET_EVENT_SCR_OFF,
	GF_NET_EVENT_SCR_ON,
	GF_NET_EVENT_TP_TOUCHDOWN,
	GF_NET_EVENT_TP_TOUCHUP,
	GF_NET_EVENT_UI_READY,
	GF_NET_EVENT_MAX,
};

enum gf_key_event {
	GF_KEY_NONE = 0,
	GF_KEY_HOME,
	GF_KEY_POWER,
	GF_KEY_MENU,
	GF_KEY_BACK,
	GF_KEY_CAMERA,
};

struct gf_key {
	enum gf_key_event key;
	u32 value;
};

struct gf_ioc_chip_info {
	u8 vendor_id;
	u8 mode;
	u8 operation;
	u8 reserved[5];
};

struct fp_underscreen_info {
	u8 touch_state;
	u8 area_rate;
	u16 x;
	u16 y;
};

struct netlink_msg_info {
	u8 netlink_cmd;
	struct fp_underscreen_info tp_info;
};

struct gf_dev {
	struct device *dev;
	dev_t devno;
	struct cdev cdev;
	struct class *cls;
	struct device *chrdev;
	struct input_dev *input;
	struct regulator *vdd;
	struct gpio_desc *power_gpiod;
	struct gpio_desc *reset_gpiod;
	struct wakeup_source *fp_ws;
	struct wakeup_source *cmd_ws;
	struct mutex lock;
	int irq;
	bool irq_enabled;
	bool irq_requested;
	bool vdd_enabled;
	bool device_available;
	unsigned int users;
	u8 last_touch_mode;
};

static struct gf_dev *g_gf;
static struct sock *g_nl_sk;
static u32 g_nl_pid;
static struct fp_underscreen_info g_fp_tpinfo;
static struct proc_dir_entry *g_fp_id_entry;
static struct proc_dir_entry *g_fp_common_dir;
static struct kobject *g_oplus_display_kobj;
static u32 g_fppress_state;
static u32 g_dimlayer_bl_en;
static u32 g_dimlayer_hbm;
static u32 g_hbm_state;
static u32 g_seed_mode;
static u32 g_aod_light_mode;
static int g_power_status = 2;

static void gf_sendnlmsg(u8 cmd);
static void gf_notify_touch(struct gf_dev *gf_dev, u8 state);
extern int ams662zs01_set_seed(u32 mode);
extern int ams662zs01_set_aod_light_mode(u32 mode);

static bool g_fod_hbm_active;

static void gf_fod_hbm_work(struct work_struct *work)
{
	struct gf_dev *gf_dev = READ_ONCE(g_gf);
	bool pressed, enabled;
	int ret;

	if (!gf_dev)
		return;
	pressed = READ_ONCE(gf_dev->last_touch_mode);
	enabled = pressed && READ_ONCE(g_dimlayer_hbm);
	if (enabled == g_fod_hbm_active)
		return;
	ret = oplus_panel_set_hbm(enabled);
	if (ret)
		return;
	g_fod_hbm_active = enabled;
	if (enabled && READ_ONCE(gf_dev->last_touch_mode))
		gf_sendnlmsg(GF_NET_EVENT_UI_READY);
}

static DECLARE_WORK(g_fod_hbm_work, gf_fod_hbm_work);

static ssize_t notify_fppress_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_fppress_state);
}

static ssize_t notify_fppress_store(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;

	g_fppress_state = val;
	if (g_gf) {
		if (val) {
			gf_notify_touch(g_gf, 1);
		} else {
			gf_notify_touch(g_gf, 0);
		}
	}
	return count;
}

static ssize_t dimlayer_bl_en_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_dimlayer_bl_en);
}

static ssize_t dimlayer_bl_en_store(struct kobject *kobj,
				    struct kobj_attribute *attr,
				    const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;
	g_dimlayer_bl_en = val;
	return count;
}

static ssize_t dimlayer_hbm_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_dimlayer_hbm);
}

static ssize_t dimlayer_hbm_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;
	g_dimlayer_hbm = val;
	/* This node enables FOD composition. Touch events start illumination. */
	schedule_work(&g_fod_hbm_work);
	return count;
}

static ssize_t hbm_show(struct kobject *kobj,
			struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_hbm_state);
}

static ssize_t hbm_store(struct kobject *kobj,
			 struct kobj_attribute *attr,
			 const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;
	g_hbm_state = val;
	oplus_panel_set_hbm(val != 0);
	return count;
}

static ssize_t seed_show(struct kobject *kobj,
			 struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_seed_mode);
}

static ssize_t seed_store(struct kobject *kobj,
			  struct kobj_attribute *attr,
			  const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;
	g_seed_mode = val;
	ams662zs01_set_seed(val);
	return count;
}

static ssize_t max_brightness_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "4095\n");
}

static ssize_t aod_light_mode_set_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%u\n", g_aod_light_mode);
}

static ssize_t aod_light_mode_set_store(struct kobject *kobj,
					struct kobj_attribute *attr,
					const char *buf, size_t count)
{
	u32 val = 0;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;
	g_aod_light_mode = val;
	ams662zs01_set_aod_light_mode(val);
	return count;
}

static ssize_t power_status_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "kernel power :%d   request power :%d\n",
			  g_power_status, g_power_status);
}

static ssize_t power_status_store(struct kobject *kobj,
				  struct kobj_attribute *attr,
				  const char *buf, size_t count)
{
	int val = 0;

	if (kstrtoint(buf, 0, &val) || val < 0 || val > 6)
		return -EINVAL;
	g_power_status = val;
	oplus_panel_set_power_status(val);
	return count;
}

static struct kobj_attribute notify_fppress_attr = __ATTR_RW(notify_fppress);
static struct kobj_attribute dimlayer_bl_en_attr = __ATTR_RW(dimlayer_bl_en);
static struct kobj_attribute dimlayer_hbm_attr = __ATTR_RW(dimlayer_hbm);
static struct kobj_attribute hbm_attr = __ATTR_RW(hbm);
static struct kobj_attribute seed_attr = __ATTR_RW(seed);
static struct kobj_attribute aod_light_mode_set_attr = __ATTR_RW(aod_light_mode_set);
static struct kobj_attribute power_status_attr = __ATTR_RW(power_status);
static struct kobj_attribute max_brightness_attr = __ATTR_RO(max_brightness);

static struct attribute *oplus_display_attrs[] = {
	&notify_fppress_attr.attr,
	&dimlayer_bl_en_attr.attr,
	&dimlayer_hbm_attr.attr,
	&hbm_attr.attr,
	&seed_attr.attr,
	&aod_light_mode_set_attr.attr,
	&power_status_attr.attr,
	&max_brightness_attr.attr,
	NULL,
};

static const struct attribute_group oplus_display_attr_group = {
	.attrs = oplus_display_attrs,
};

static int fp_id_show(struct seq_file *s, void *v)
{
	seq_puts(s, FP_ID_STR);
	return 0;
}

static int fp_id_open(struct inode *inode, struct file *file)
{
	return single_open(file, fp_id_show, NULL);
}

static const struct proc_ops fp_id_proc_ops = {
	.proc_open = fp_id_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static void gf_sendnlmsg(u8 cmd)
{
	struct sk_buff *skb;
	struct nlmsghdr *nlh;
	struct netlink_msg_info msg = { 0 };
	int len = NLMSG_SPACE(MAX_MSGSIZE);

	if (!g_nl_sk || !g_nl_pid)
		return;

	skb = alloc_skb(len, GFP_ATOMIC);
	if (!skb)
		return;

	nlh = nlmsg_put(skb, 0, 0, 0, MAX_MSGSIZE, 0);
	if (!nlh) {
		kfree_skb(skb);
		return;
	}

	NETLINK_CB(skb).portid = 0;
	NETLINK_CB(skb).dst_group = 0;

	msg.netlink_cmd = cmd;
	if (cmd == GF_NET_EVENT_TP_TOUCHDOWN || cmd == GF_NET_EVENT_TP_TOUCHUP) {
		msg.tp_info = g_fp_tpinfo;
		memcpy(NLMSG_DATA(nlh), &msg, sizeof(msg));
	} else {
		memcpy(NLMSG_DATA(nlh), &cmd, sizeof(cmd));
	}

	netlink_unicast(g_nl_sk, skb, g_nl_pid, MSG_DONTWAIT);
}

static void gf_nl_data_ready(struct sk_buff *__skb)
{
	struct nlmsghdr *nlh;

	if (!__skb || __skb->len < NLMSG_SPACE(0))
		return;

	nlh = nlmsg_hdr(__skb);
	if (nlh)
		g_nl_pid = nlh->nlmsg_pid;
}

static int gf_power_on(struct gf_dev *gf_dev)
{
	int rc = 0;

	if (gf_dev->vdd && !gf_dev->vdd_enabled) {
		regulator_set_voltage(gf_dev->vdd, 3000000, 3000000);
		regulator_set_load(gf_dev->vdd, 150000);
		rc = regulator_enable(gf_dev->vdd);
		if (rc)
			dev_err(gf_dev->dev, "vdd enable failed: %d\n", rc);
		else
			gf_dev->vdd_enabled = true;
	}
	if (gf_dev->power_gpiod)
		gpiod_set_value_cansleep(gf_dev->power_gpiod, 1);

	usleep_range(10000, 11000);
	if (gf_dev->reset_gpiod)
		gpiod_set_value_cansleep(gf_dev->reset_gpiod, 0); /* deassert reset */
	return rc;
}

static int gf_power_off(struct gf_dev *gf_dev)
{
	if (gf_dev->reset_gpiod)
		gpiod_set_value_cansleep(gf_dev->reset_gpiod, 1); /* assert reset */
	if (gf_dev->power_gpiod)
		gpiod_set_value_cansleep(gf_dev->power_gpiod, 0);
	if (gf_dev->vdd && gf_dev->vdd_enabled) {
		regulator_disable(gf_dev->vdd);
		gf_dev->vdd_enabled = false;
	}
	return 0;
}

static void gf_hw_reset(struct gf_dev *gf_dev, unsigned int delay_ms)
{
	if (!gf_dev->reset_gpiod)
		return;
	gpiod_set_value_cansleep(gf_dev->reset_gpiod, 1);
	usleep_range(3000, 3500);
	gpiod_set_value_cansleep(gf_dev->reset_gpiod, 0);
	if (delay_ms)
		msleep(delay_ms);
}

static void gf_enable_irq(struct gf_dev *gf_dev)
{
	if (gf_dev->irq_requested && !gf_dev->irq_enabled) {
		enable_irq(gf_dev->irq);
		gf_dev->irq_enabled = true;
	}
}

static void gf_disable_irq(struct gf_dev *gf_dev)
{
	if (gf_dev->irq_requested && gf_dev->irq_enabled) {
		disable_irq_nosync(gf_dev->irq);
		gf_dev->irq_enabled = false;
	}
}

static irqreturn_t gf_irq_handler(int irq, void *handle)
{
	struct gf_dev *gf_dev = handle;

	if (gf_dev->fp_ws)
		__pm_wakeup_event(gf_dev->fp_ws, WAKELOCK_HOLD_TIME_MS);
	gf_sendnlmsg(GF_NET_EVENT_IRQ);
	return IRQ_HANDLED;
}

static void gf_notify_touch(struct gf_dev *gf_dev, u8 state)
{
	if (state == gf_dev->last_touch_mode)
		return;
	g_fp_tpinfo.touch_state = state;
	gf_dev->last_touch_mode = state;
	if (gf_dev->fp_ws)
		__pm_wakeup_event(gf_dev->fp_ws, WAKELOCK_HOLD_TIME_MS);
	gf_sendnlmsg(state ? GF_NET_EVENT_TP_TOUCHDOWN : GF_NET_EVENT_TP_TOUCHUP);
	schedule_work(&g_fod_hbm_work);
}

/* Forward Synaptics S3908 touch events in the FOD sensor zone to Goodix HAL */
static bool g_tp_handler_registered;

static void gf_tp_event(struct input_handle *handle, unsigned int type,
			unsigned int code, int value)
{
	struct input_dev *dev = handle->dev;
	struct gf_dev *gf_dev = READ_ONCE(g_gf);
	struct input_mt *mt = dev->mt;
	int slot, x, y, max_x, max_y;
	bool down = false;

	if (type != EV_SYN || code != SYN_REPORT || !gf_dev ||
	    !READ_ONCE(gf_dev->users) || !mt)
		return;
	max_x = input_abs_get_max(dev, ABS_MT_POSITION_X) + 1;
	max_y = input_abs_get_max(dev, ABS_MT_POSITION_Y) + 1;
	if (max_x <= 0 || max_y <= 0)
		return;

	for (slot = 0; slot < mt->num_slots; slot++) {
		if (input_mt_get_value(&mt->slots[slot], ABS_MT_TRACKING_ID) < 0)
			continue;
		x = input_mt_get_value(&mt->slots[slot], ABS_MT_POSITION_X);
		y = input_mt_get_value(&mt->slots[slot], ABS_MT_POSITION_Y);
		x = clamp_val(x * 1080 / max_x, 0, 1079);
		y = clamp_val(y * 2400 / max_y, 0, 2399);
		if (x >= 340 && x <= 740 && y >= 1800 && y <= 2300) {
			g_fp_tpinfo.x = x;
			g_fp_tpinfo.y = y;
			down = true;
			break;
		}
	}
	g_fp_tpinfo.area_rate = down ? 100 : 0;
	gf_notify_touch(gf_dev, down);
}

static int gf_tp_connect(struct input_handler *handler, struct input_dev *dev,
			 const struct input_device_id *id)
{
	struct input_handle *handle;
	int err;

	if (!dev->name || !strstr(dev->name, "Synaptics"))
		return -ENODEV;

	handle = kzalloc(sizeof(*handle), GFP_KERNEL);
	if (!handle)
		return -ENOMEM;

	handle->dev = dev;
	handle->handler = handler;
	handle->name = "goodix_fp_tp";

	err = input_register_handle(handle);
	if (err)
		goto err_free;

	err = input_open_device(handle);
	if (err)
		goto err_unreg;

	pr_info("goodix_optical_fp: hooked touchscreen '%s' for FOD zone\n", dev->name);
	return 0;

err_unreg:
	input_unregister_handle(handle);
err_free:
	kfree(handle);
	return err;
}

static void gf_tp_disconnect(struct input_handle *handle)
{
	input_close_device(handle);
	input_unregister_handle(handle);
	kfree(handle);
}

static const struct input_device_id gf_tp_ids[] = {
	{
		.flags = INPUT_DEVICE_ID_MATCH_EVBIT | INPUT_DEVICE_ID_MATCH_ABSBIT,
		.evbit = { BIT_MASK(EV_ABS) },
		.absbit = { [BIT_WORD(ABS_MT_POSITION_X)] = BIT_MASK(ABS_MT_POSITION_X) },
	},
	{ }
};

static struct input_handler gf_tp_handler = {
	.event = gf_tp_event,
	.connect = gf_tp_connect,
	.disconnect = gf_tp_disconnect,
	.name = "goodix_fp_tp_handler",
	.id_table = gf_tp_ids,
};

static void gf_kernel_key_input(struct gf_dev *gf_dev, struct gf_key *gf_key)
{
	u32 code;

	if (!gf_dev->input)
		return;

	switch (gf_key->key) {
	case GF_KEY_HOME:
		code = KEY_HOME;
		break;
	case GF_KEY_POWER:
		code = KEY_POWER;
		break;
	case GF_KEY_CAMERA:
		code = KEY_CAMERA;
		break;
	default:
		code = gf_key->key;
		break;
	}

	if ((gf_key->key == GF_KEY_POWER || gf_key->key == GF_KEY_CAMERA) &&
	    gf_key->value == 1) {
		input_report_key(gf_dev->input, code, 1);
		input_sync(gf_dev->input);
		input_report_key(gf_dev->input, code, 0);
		input_sync(gf_dev->input);
	} else if (gf_key->key == GF_KEY_HOME) {
		input_report_key(gf_dev->input, code, gf_key->value);
		input_sync(gf_dev->input);
	}
}

static int gf_open(struct inode *inode, struct file *filp)
{
	struct gf_dev *gf_dev = container_of(inode->i_cdev, struct gf_dev, cdev);
	int ret = 0;

	mutex_lock(&gf_dev->lock);
	filp->private_data = gf_dev;
	nonseekable_open(inode, filp);
	if (gf_dev->users == 0 && gf_dev->irq > 0 && !gf_dev->irq_requested) {
		ret = request_threaded_irq(gf_dev->irq, NULL, gf_irq_handler,
					   IRQF_TRIGGER_RISING | IRQF_ONESHOT,
					   "goodix_fp", gf_dev);
		if (!ret) {
			enable_irq_wake(gf_dev->irq);
			gf_dev->irq_requested = true;
			gf_dev->irq_enabled = true;
		}
	}
	if (!ret)
		gf_dev->users++;
	mutex_unlock(&gf_dev->lock);
	return ret;
}

static int gf_release(struct inode *inode, struct file *filp)
{
	struct gf_dev *gf_dev = filp->private_data;

	if (!gf_dev)
		return 0;

	mutex_lock(&gf_dev->lock);
	if (gf_dev->users > 0)
		gf_dev->users--;
	if (gf_dev->users == 0) {
		if (gf_dev->irq_requested) {
			if (gf_dev->irq_enabled)
				disable_irq(gf_dev->irq);
			disable_irq_wake(gf_dev->irq);
			free_irq(gf_dev->irq, gf_dev);
			gf_dev->irq_requested = false;
			gf_dev->irq_enabled = false;
		}
		gf_power_off(gf_dev);
		gf_dev->device_available = false;
	}
	mutex_unlock(&gf_dev->lock);
	return 0;
}

static long gf_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct gf_dev *gf_dev = filp->private_data;
	u8 netlink_route = NETLINK_TEST;
	struct gf_ioc_chip_info info;
	struct gf_key gf_key;
	long retval = 0;

	if (!gf_dev || _IOC_TYPE(cmd) != GF_IOC_MAGIC)
		return -ENODEV;

	if (!gf_dev->device_available &&
	    cmd != GF_IOC_ENABLE_POWER &&
	    cmd != GF_IOC_DISABLE_POWER &&
	    cmd != GF_IOC_POWER_RESET &&
	    cmd != GF_IOC_INIT)
		return -ENODEV;

	switch (cmd) {
	case GF_IOC_INIT:
		if (copy_to_user((void __user *)arg, &netlink_route, sizeof(u8)))
			retval = -EFAULT;
		break;
	case GF_IOC_EXIT:
	case GF_IOC_ENABLE_SPI_CLK:
	case GF_IOC_DISABLE_SPI_CLK:
	case GF_IOC_ENTER_SLEEP_MODE:
	case GF_IOC_GET_FW_INFO:
	case GF_IOC_NAV_EVENT:
		break;
	case GF_IOC_DISABLE_IRQ:
		gf_disable_irq(gf_dev);
		break;
	case GF_IOC_ENABLE_IRQ:
		gf_enable_irq(gf_dev);
		break;
	case GF_IOC_RESET:
		gf_hw_reset(gf_dev, 10);
		break;
	case GF_IOC_POWER_RESET:
		gf_power_off(gf_dev);
		msleep(20);
		gf_power_on(gf_dev);
		gf_hw_reset(gf_dev, 10);
		gf_dev->device_available = true;
		break;
	case GF_IOC_ENABLE_POWER:
		if (!gf_dev->device_available)
			gf_power_on(gf_dev);
		gf_dev->device_available = true;
		break;
	case GF_IOC_DISABLE_POWER:
		if (gf_dev->device_available)
			gf_power_off(gf_dev);
		gf_dev->device_available = false;
		break;
	case GF_IOC_INPUT_KEY_EVENT:
		if (copy_from_user(&gf_key, (void __user *)arg, sizeof(gf_key)))
			retval = -EFAULT;
		else
			gf_kernel_key_input(gf_dev, &gf_key);
		break;
	case GF_IOC_CHIP_INFO:
		if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
			retval = -EFAULT;
		break;
	case GF_IOC_WAKELOCK_TIMEOUT_ENABLE:
		if (gf_dev->cmd_ws)
			__pm_wakeup_event(gf_dev->cmd_ws, SENDCMD_WAKELOCK_HOLD_TIME_MS);
		break;
	case GF_IOC_WAKELOCK_TIMEOUT_DISABLE:
		if (gf_dev->cmd_ws)
			__pm_relax(gf_dev->cmd_ws);
		break;
	case GF_IOC_CLEAN_TOUCH_FLAG:
		gf_dev->last_touch_mode = 0;
		break;
	case GF_IOC_AUTO_SEND_TOUCHDOWN:
		gf_notify_touch(gf_dev, 1);
		break;
	case GF_IOC_AUTO_SEND_TOUCHUP:
		gf_notify_touch(gf_dev, 0);
		break;
	case GF_IOC_REMOVE:
		if (gf_dev->irq_requested) {
			if (gf_dev->irq_enabled)
				disable_irq(gf_dev->irq);
			disable_irq_wake(gf_dev->irq);
			free_irq(gf_dev->irq, gf_dev);
			gf_dev->irq_requested = false;
			gf_dev->irq_enabled = false;
		}
		break;
	default:
		break;
	}

	return retval;
}

#ifdef CONFIG_COMPAT
static long gf_compat_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	return gf_ioctl(filp, cmd, (unsigned long)compat_ptr(arg));
}
#endif

static const struct file_operations gf_fops = {
	.owner = THIS_MODULE,
	.open = gf_open,
	.release = gf_release,
	.unlocked_ioctl = gf_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = gf_compat_ioctl,
#endif
};

static int goodix_fp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct gf_dev *gf_dev;
	struct netlink_kernel_cfg cfg = {
		.input = gf_nl_data_ready,
	};
	int rc;

	gf_dev = devm_kzalloc(dev, sizeof(*gf_dev), GFP_KERNEL);
	if (!gf_dev)
		return -ENOMEM;

	gf_dev->dev = dev;
	mutex_init(&gf_dev->lock);

	gf_dev->vdd = devm_regulator_get_optional(dev, "vdd");
	if (IS_ERR(gf_dev->vdd)) {
		if (PTR_ERR(gf_dev->vdd) == -EPROBE_DEFER)
			return -EPROBE_DEFER;
		gf_dev->vdd = NULL;
	}

	gf_dev->power_gpiod = devm_gpiod_get_optional(dev, "power", GPIOD_OUT_LOW);
	if (IS_ERR(gf_dev->power_gpiod))
		return dev_err_probe(dev, PTR_ERR(gf_dev->power_gpiod),
				     "failed to get power gpio\n");

	gf_dev->reset_gpiod = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(gf_dev->reset_gpiod))
		return dev_err_probe(dev, PTR_ERR(gf_dev->reset_gpiod),
				     "failed to get reset gpio\n");

	gf_dev->irq = platform_get_irq_optional(pdev, 0);
	if (gf_dev->irq < 0)
		gf_dev->irq = 0;

	gf_dev->fp_ws = wakeup_source_register(dev, "fp_wakelock");
	gf_dev->cmd_ws = wakeup_source_register(dev, "gf_cmd_wakelock");

	rc = alloc_chrdev_region(&gf_dev->devno, 0, 1, GF_DEV_NAME);
	if (rc < 0)
		return rc;

	gf_dev->cls = class_create(GF_CLASS_NAME);
	if (IS_ERR(gf_dev->cls)) {
		rc = PTR_ERR(gf_dev->cls);
		goto err_class;
	}

	cdev_init(&gf_dev->cdev, &gf_fops);
	rc = cdev_add(&gf_dev->cdev, gf_dev->devno, 1);
	if (rc < 0)
		goto err_cdev;

	gf_dev->chrdev = device_create(gf_dev->cls, dev, gf_dev->devno,
				       gf_dev, GF_DEV_NAME);
	if (IS_ERR(gf_dev->chrdev)) {
		rc = PTR_ERR(gf_dev->chrdev);
		goto err_dev;
	}

	gf_dev->input = devm_input_allocate_device(dev);
	if (gf_dev->input) {
		gf_dev->input->name = GF_INPUT_NAME;
		input_set_capability(gf_dev->input, EV_KEY, KEY_HOME);
		input_set_capability(gf_dev->input, EV_KEY, KEY_POWER);
		input_set_capability(gf_dev->input, EV_KEY, KEY_CAMERA);
		if (input_register_device(gf_dev->input))
			gf_dev->input = NULL;
	}

	if (!g_nl_sk)
		g_nl_sk = netlink_kernel_create(&init_net, NETLINK_TEST, &cfg);

	if (!g_fp_id_entry)
		g_fp_id_entry = proc_create("fp_id", 0444, NULL, &fp_id_proc_ops);
	if (!g_fp_common_dir) {
		g_fp_common_dir = proc_mkdir("oplus_fp_common", NULL);
		if (g_fp_common_dir)
			proc_create("fp_id", 0444, g_fp_common_dir, &fp_id_proc_ops);
	}
	if (!g_oplus_display_kobj) {
		g_oplus_display_kobj = kobject_create_and_add("oplus_display", kernel_kobj);
		if (g_oplus_display_kobj &&
		    sysfs_create_group(g_oplus_display_kobj, &oplus_display_attr_group))
			dev_warn(dev, "oplus_display sysfs group failed\n");
	}

	g_gf = gf_dev;
	if (!g_tp_handler_registered) {
		if (!input_register_handler(&gf_tp_handler))
			g_tp_handler_registered = true;
	}
	platform_set_drvdata(pdev, gf_dev);
	dev_info(dev, "goodix_optical_fp: probed %s (/dev/%s, irq=%d)\n",
		 FP_ID_STR, GF_DEV_NAME, gf_dev->irq);
	return 0;

err_dev:
	cdev_del(&gf_dev->cdev);
err_cdev:
	class_destroy(gf_dev->cls);
err_class:
	unregister_chrdev_region(gf_dev->devno, 1);
	return rc;
}

static void goodix_fp_remove(struct platform_device *pdev)
{
	struct gf_dev *gf_dev = platform_get_drvdata(pdev);

	if (!gf_dev)
		return;
	if (g_tp_handler_registered) {
		input_unregister_handler(&gf_tp_handler);
		g_tp_handler_registered = false;
	}
	cancel_work_sync(&g_fod_hbm_work);
	if (g_nl_sk) {
		netlink_kernel_release(g_nl_sk);
		g_nl_sk = NULL;
	}
	if (g_fp_id_entry) {
		remove_proc_entry("fp_id", NULL);
		g_fp_id_entry = NULL;
	}
	if (g_fp_common_dir) {
		remove_proc_subtree("oplus_fp_common", NULL);
		g_fp_common_dir = NULL;
	}
	device_destroy(gf_dev->cls, gf_dev->devno);
	cdev_del(&gf_dev->cdev);
	class_destroy(gf_dev->cls);
	unregister_chrdev_region(gf_dev->devno, 1);
	wakeup_source_unregister(gf_dev->fp_ws);
	wakeup_source_unregister(gf_dev->cmd_ws);
	g_gf = NULL;
}

static const struct of_device_id goodix_fp_of_match[] = {
	{ .compatible = "goodix,goodix_fp" },
	{}
};
MODULE_DEVICE_TABLE(of, goodix_fp_of_match);

static struct platform_driver goodix_fp_driver = {
	.probe = goodix_fp_probe,
	.remove = goodix_fp_remove,
	.driver = {
		.name = "goodix_fp",
		.of_match_table = goodix_fp_of_match,
	},
};

module_platform_driver(goodix_fp_driver);

MODULE_DESCRIPTION("Goodix G3S Optical Fingerprint Driver for Martini 6.18");
MODULE_LICENSE("GPL");
