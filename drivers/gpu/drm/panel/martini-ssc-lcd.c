// SPDX-License-Identifier: GPL-2.0-only
/* ColorOS SSC panel event ABI for the OnePlus 9RT. */
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "martini-ssc-lcd.h"

/* sensors.ssc.so polls, seeks to zero, then reads up to ten 4-byte records. */
struct martini_lcd_event {
	u8 type;
	u8 reserved;
	__le16 value;
};

static_assert(sizeof(struct martini_lcd_event) == 4);

enum martini_lcd_event_type {
	MARTINI_LCD_BRIGHTNESS = 2,
	MARTINI_LCD_POWER = 4,
};

enum martini_lcd_dpms {
	MARTINI_LCD_ON = 0,
	MARTINI_LCD_LP1 = 1,
	MARTINI_LCD_LP2 = 2,
	MARTINI_LCD_OFF = 5,
};

struct martini_lcd_reader {
	struct list_head link;
	DECLARE_KFIFO(events, struct martini_lcd_event, 32);
};

static DEFINE_MUTEX(martini_lcd_lock);
static LIST_HEAD(martini_lcd_readers);
static DECLARE_WAIT_QUEUE_HEAD(martini_lcd_wait);
static int martini_lcd_brightness = -1;
static int martini_lcd_power = MARTINI_LCD_OFF;
static bool martini_lcd_attached;

static void martini_lcd_queue(struct martini_lcd_reader *reader, u8 type, u16 value)
{
	struct martini_lcd_event event = { .type = type, .value = cpu_to_le16(value) };

	kfifo_put(&reader->events, event);
}

static void martini_lcd_snapshot(struct martini_lcd_reader *reader)
{
	martini_lcd_queue(reader, MARTINI_LCD_POWER, martini_lcd_power);
	if (martini_lcd_brightness >= 0)
		martini_lcd_queue(reader, MARTINI_LCD_BRIGHTNESS, martini_lcd_brightness);
}

static void martini_lcd_notify(enum martini_lcd_event_type type, u16 value)
{
	struct martini_lcd_reader *reader;
	int *last = type == MARTINI_LCD_POWER ? &martini_lcd_power : &martini_lcd_brightness;

	guard(mutex)(&martini_lcd_lock);
	if (*last == value)
		return;
	*last = value;
	list_for_each_entry(reader, &martini_lcd_readers, link) {
		if (kfifo_is_full(&reader->events)) {
			kfifo_reset(&reader->events);
			martini_lcd_snapshot(reader);
		} else {
			martini_lcd_queue(reader, type, value);
		}
	}
	wake_up_interruptible_poll(&martini_lcd_wait, EPOLLIN | EPOLLRDNORM);
}

void martini_lcd_brightness_changed(u16 value)
{
	martini_lcd_notify(MARTINI_LCD_BRIGHTNESS, value);
}

/* ColorOS sends Oplus power states to DRM. The sensor HAL takes SDE DPMS. */
void martini_lcd_power_status(int status)
{
	static const u8 dpms[] = {
		[0] = MARTINI_LCD_OFF,
		[1] = MARTINI_LCD_LP1,
		[2] = MARTINI_LCD_ON,
		[3] = MARTINI_LCD_LP2,
	};

	if (status >= 0 && status < ARRAY_SIZE(dpms))
		martini_lcd_notify(MARTINI_LCD_POWER, dpms[status]);
}

static int martini_lcd_open(struct inode *inode, struct file *file)
{
	struct martini_lcd_reader *reader;

	guard(mutex)(&martini_lcd_lock);
	if (!martini_lcd_attached)
		return -ENODEV;
	reader = kzalloc(sizeof(*reader), GFP_KERNEL);
	if (!reader)
		return -ENOMEM;
	INIT_KFIFO(reader->events);
	martini_lcd_snapshot(reader);
	list_add_tail(&reader->link, &martini_lcd_readers);
	file->private_data = reader;
	return 0;
}

static int martini_lcd_release(struct inode *inode, struct file *file)
{
	struct martini_lcd_reader *reader = file->private_data;

	guard(mutex)(&martini_lcd_lock);
	list_del(&reader->link);
	kfree(reader);
	return 0;
}

static __poll_t martini_lcd_poll(struct file *file, poll_table *wait)
{
	struct martini_lcd_reader *reader = file->private_data;

	poll_wait(file, &martini_lcd_wait, wait);
	guard(mutex)(&martini_lcd_lock);
	if (!martini_lcd_attached)
		return EPOLLHUP;
	return kfifo_is_empty(&reader->events) ? 0 : EPOLLIN | EPOLLRDNORM;
}

static ssize_t martini_lcd_read(struct file *file, char __user *buf, size_t len,
				loff_t *pos)
{
	struct martini_lcd_reader *reader = file->private_data;
	struct martini_lcd_event events[32];
	unsigned int count;
	size_t bytes;

	if (len && len < sizeof(*events))
		return -EINVAL;
	scoped_guard(mutex, &martini_lcd_lock) {
		count = kfifo_out(&reader->events, events,
				  min_t(size_t, len / sizeof(*events), ARRAY_SIZE(events)));
	}
	bytes = count * sizeof(*events);
	if (copy_to_user(buf, events, bytes))
		return -EFAULT;
	return bytes;
}

static const struct file_operations martini_lcd_fops = {
	.owner = THIS_MODULE,
	.open = martini_lcd_open,
	.release = martini_lcd_release,
	.read = martini_lcd_read,
	.poll = martini_lcd_poll,
	.llseek = default_llseek,
};

static struct miscdevice martini_lcd_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ssc_interactive",
	.mode = 0660,
	.fops = &martini_lcd_fops,
};

static void martini_lcd_unregister(void *data)
{
	misc_deregister(&martini_lcd_device);
	guard(mutex)(&martini_lcd_lock);
	martini_lcd_attached = false;
	martini_lcd_brightness = -1;
	martini_lcd_power = MARTINI_LCD_OFF;
	wake_up_interruptible_poll(&martini_lcd_wait, EPOLLHUP);
}

void martini_lcd_register(struct device *dev)
{
	int ret;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return;
	ret = misc_register(&martini_lcd_device);
	if (!ret) {
		scoped_guard(mutex, &martini_lcd_lock)
			martini_lcd_attached = true;
		ret = devm_add_action_or_reset(dev, martini_lcd_unregister, NULL);
	}
	if (ret)
		dev_warn(dev, "SSC LCD event registration failed: %d\n", ret);
}
