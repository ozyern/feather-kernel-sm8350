// SPDX-License-Identifier: GPL-2.0-only
/*
 * Calibration device of the stock Qualcomm audio HAL.
 *
 * The HAL refuses to load its sound trigger module, and system_server waits
 * for that module forever, when /dev/msm_audio_cal is missing. The QDSP6
 * drivers have no consumer for the calibration blocks yet. Requests are
 * checked the way the downstream driver does and otherwise succeed, which is
 * what that driver does for a type without a registered client.
 *
 * Interface: Copyright (c) 2014, 2016-2021, The Linux Foundation.
 */
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/uaccess.h>

#define CAL_IOCTL_FIRST		200	/* AUDIO_ALLOCATE_CALIBRATION */
#define CAL_IOCTL_LAST		205	/* AUDIO_POST_CALIBRATION */
#define CAL_MAX_SIZE		512
#define CAL_MAX_TYPES		64

struct audio_cal_request {
	__s32 data_size;
	__s32 version;
	__s32 cal_type;
	__s32 cal_type_size;
	__s32 type_version;
	__s32 buffer_number;
	__s32 cal_size;
	__s32 mem_handle;
	__u32 cma_mem;
};

#define CAL_HEADER_SIZE	((int)offsetof(struct audio_cal_request, type_version))

static long audio_cal_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct audio_cal_request req;

	if (_IOC_TYPE(cmd) != 'a' || _IOC_NR(cmd) < CAL_IOCTL_FIRST ||
	    _IOC_NR(cmd) > CAL_IOCTL_LAST)
		return -ENOTTY;
	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -EFAULT;
	if (req.data_size < (int)sizeof(req) || req.data_size > CAL_MAX_SIZE ||
	    req.cal_type < 0 || req.cal_type >= CAL_MAX_TYPES ||
	    req.cal_type_size < (int)(sizeof(req) - CAL_HEADER_SIZE) ||
	    req.cal_type_size > req.data_size - CAL_HEADER_SIZE || req.buffer_number < 0)
		return -EINVAL;
	return 0;
}

static const struct file_operations audio_cal_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = audio_cal_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice audio_cal_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "msm_audio_cal",
	.fops = &audio_cal_fops,
};

static int __init audio_cal_init(void)
{
	if (!of_machine_is_compatible("oplus,sm8350"))
		return 0;
	return misc_register(&audio_cal_misc);
}
device_initcall(audio_cal_init);

MODULE_DESCRIPTION("Calibration device of the stock Qualcomm audio HAL");
MODULE_LICENSE("GPL");
