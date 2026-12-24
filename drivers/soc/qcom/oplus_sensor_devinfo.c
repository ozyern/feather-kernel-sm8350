// SPDX-License-Identifier: GPL-2.0-only
/*
 * OPLUS sensor board information for the sensor DSP.
 *
 * The SLPI firmware is shared between boards. It only probes the parts that
 * are listed in SMEM item 130, which has to be filled from the device tree
 * before the DSP boots. Layout and defaults follow the 5.4 vendor driver:
 * Copyright (C) 2018-2020 Oplus. All rights reserved.
 */
#include <clocksource/arm_arch_timer.h>
#include <linux/compat.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/ioctl.h>
#include <linux/math64.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/soc/qcom/smem.h>
#include <linux/uaccess.h>

#define SMEM_SENSOR		130
#define USE_REGISTRY		0xff

#define REG_NUM			10
#define PARAMETER_NUM		25
#define FEATURE_NUM		10
#define ALGO_PARAMETER_NUM	15
#define ALGO_FEATURE_NUM	5

#define SENSOR_LIGHT		3
#define SENSORS_NUM		11
#define ALGOS_NUM		8

#define DSPS_READ_SLOW_TIMER	_IOR('d', 3, unsigned int *)
#define DSPS_READ_SLOW_TIMER32	_IOR('d', 3, compat_uint_t)

struct sensor_hw {
	u8 name;
	u8 bus;
	u8 direction;
	u8 irq;
	s32 reg[REG_NUM];
	s32 parameter[PARAMETER_NUM];
	s32 feature[FEATURE_NUM];
};

struct sensor_algo {
	s32 id;
	s32 parameter[ALGO_PARAMETER_NUM];
	s32 feature[ALGO_FEATURE_NUM];
};

static_assert(sizeof(struct sensor_hw) == 184);
static_assert(sizeof(struct sensor_algo) == 84);

/* Boot loaders reserve room for two or three sources of each sensor. */
#define VECTOR_SIZE(sources)	(sizeof(s32) + (sources) * sizeof(struct sensor_hw))
#define INFO_SIZE(sources)	(sizeof(s32) + SENSORS_NUM * VECTOR_SIZE(sources) + \
				 ALGOS_NUM * sizeof(struct sensor_algo))

/* A property and the value to use when it is absent. */
struct prop {
	const char *name;
	s32 def;
};

static const struct prop accel_feature[] = { { "use-sois" } };

static const struct prop prox_feature[] = {
	{ "ps-type" }, { "ps_saturation" }, { "is_need_close_pd" },
	{ "ps_factory_cali_max" },
};

static const struct prop prox_parameter[] = {
	{ "low_step" }, { "high_step" }, { "low_limit" }, { "high_limit" },
	{ "dirty_low_step" }, { "dirty_high_step" }, { "ps_dirty_limit" },
	{ "ps_ir_limit" }, { "ps_adjust_min" }, { "ps_adjust_max" },
	{ "sampling_count" }, { "step_max" }, { "step_min" }, { "step_div" },
	{ "anti_shake_delta" }, { "dynamic_cali_max" }, { "raw2offset_radio" },
	{ "offset_max" }, { "offset_range_min" }, { "offset_range_max" },
	{ "force_cali_limit" }, { "cali_jitter_limit" }, { "cal_offset_margin" },
};

static const struct prop light_feature[] = {
	{ "als-type" }, { "is-unit-device" }, { "is-als-dri" }, { "als-factor" },
	{ "is_als_initialed" }, { "als_buffer_length" },
	{ "normalization_value", 1057 }, { "use_lb_algo" }, { "para-matrix" },
	{ "als_ratio_type" },
};

static const struct prop light_parameter[] = {
	{ "coef_a" }, { "coef_b" }, { "coef_c" }, { "coef_d" }, { "coef_e" },
	{ "coef_ratio" }, { "gold-reset-scale", 1001 }, { "lcd_type" },
	{ "linear_comp_scope" }, { "linear_comp_intercept" }, { "temp_lux" },
	{ "coef" }, { "bal_coef" }, { "ir_coef_stage_0" }, { "ir_coef_stage_1" },
	{ "ir_coef_stage_2" }, { "ir_coef_stage_3" }, { "ir_coef_val_0" },
	{ "ir_coef_val_1" }, { "ir_coef_val_2" }, { "ir_coef_val_3" },
	{ "ir_coef_val_4" }, { "lb-dbv-coefs-id" }, { "light-cut" },
};

static const struct prop cct_feature[] = {
	{ "decoupled-driver", 1 }, { "publish-sensors" }, { "is-ch-dri" },
	{ "timer-size" }, { "fac-cali-sensor" },
};

static const struct prop cct_parameter[] = {
	{ "para-matrix" }, { "atime" }, { "first-atime" }, { "fac-cali-atime" },
	{ "first-again" }, { "fac-cali-again" }, { "fd-time" },
	{ "fac-cali-fd-time" }, { "first-fd-gain" }, { "fac-cali-fd-gain" },
};

static const struct prop rear_light_feature[] = { { "als-factor" } };

struct sensor_devinfo {
	struct miscdevice misc;
	struct proc_dir_entry *proc;
	s32 als_type;
	u32 max_lux[4];
	u32 cali_coe;
	u32 row_coe;
	s32 dev_coef[4];
	s32 press_offset;
};

static void read_props(struct device_node *np, const struct prop *props,
		       int num, s32 *out)
{
	int i;

	for (i = 0; i < num; i++)
		if (of_property_read_s32(np, props[i].name, &out[i]))
			out[i] = props[i].def;
}

#define READ_PROPS(np, props, out) do {					\
	static_assert(ARRAY_SIZE(props) <= ARRAY_SIZE(out));		\
	read_props(np, props, ARRAY_SIZE(props), out);			\
} while (0)

static u8 read_u8(struct device_node *np, const char *name, u8 def)
{
	u32 val;

	return of_property_read_u32(np, name, &val) ? def : val;
}

/* The length of an array is in "parameter-number". */
static u32 read_array(struct device_node *np, const char *name, s32 *out, u32 max)
{
	u32 num;

	if (of_property_read_u32(np, "parameter-number", &num) || !num || num > max ||
	    of_property_read_u32_array(np, name, (u32 *)out, num))
		return 0;
	return num;
}

static void parse_hw(struct sensor_devinfo *info, struct device_node *np,
		     struct sensor_hw *hw)
{
	hw->name = read_u8(np, "sensor-name", 0);
	hw->bus = read_u8(np, "bus-number", USE_REGISTRY);
	hw->direction = read_u8(np, "sensor-direction", USE_REGISTRY);
	hw->irq = read_u8(np, "irq-number", USE_REGISTRY);

	if (of_node_name_eq(np, "gsensor")) {
		READ_PROPS(np, accel_feature, hw->feature);
	} else if (of_node_name_eq(np, "msensor")) {
		/* Soft iron matrix of magnitude and sign pairs, scaled by 10000. */
		hw->parameter[0] = 10000;
		hw->parameter[8] = 10000;
		hw->parameter[16] = 10000;
		read_array(np, "soft-mag-parameter", hw->parameter, PARAMETER_NUM - 1);
	} else if (of_node_name_eq(np, "psensor")) {
		READ_PROPS(np, prox_feature, hw->feature);
		/* The value 2 means only on the serial numbers listed next to it. */
		if (hw->feature[2] != 1)
			hw->feature[2] = 0;
		READ_PROPS(np, prox_parameter, hw->parameter);
		hw->reg[0] = read_array(np, "sensor-reg", &hw->reg[1], REG_NUM - 2);
	} else if (of_node_name_eq(np, "lsensor")) {
		READ_PROPS(np, light_feature, hw->feature);
		READ_PROPS(np, light_parameter, hw->parameter);
		if (of_property_present(np, "als-factor"))
			info->row_coe = hw->feature[3];
	} else if (of_node_name_eq(np, "lrsensor")) {
		READ_PROPS(np, rear_light_feature, hw->feature);
	} else if (of_node_name_eq(np, "cctsensor") || of_node_name_eq(np, "cctrsensor")) {
		READ_PROPS(np, cct_feature, hw->feature);
		READ_PROPS(np, cct_parameter, hw->parameter);
	} else if (of_node_name_eq(np, "ssensor") || of_node_name_eq(np, "sdsensor")) {
		read_array(np, "sensor-reg", hw->parameter, PARAMETER_NUM - 1);
	}
}

static void parse_algo(struct device_node *np, struct sensor_algo *algo)
{
	if (of_node_name_prefix(np, "pickup")) {
		of_property_read_s32(np, "is-need-prox", &algo->feature[0]);
		of_property_read_s32(np, "prox-type", &algo->parameter[0]);
	} else if (of_node_name_eq(np, "lux_aod")) {
		of_property_read_s32(np, "thrd-low", &algo->parameter[0]);
		of_property_read_s32(np, "thrd-high", &algo->parameter[1]);
		of_property_read_s32(np, "als-type", &algo->parameter[2]);
	} else if (of_node_name_eq(np, "fp_display")) {
		of_property_read_s32(np, "prox-type", &algo->parameter[0]);
	} else if (of_node_name_eq(np, "mag_fusion")) {
		of_property_read_s32(np, "fusion-type", &algo->feature[0]);
	} else if (of_node_name_eq(np, "oplus_measurement")) {
		of_property_read_s32(np, "acc-range", &algo->parameter[0]);
		of_property_read_s32(np, "gyro-range", &algo->parameter[1]);
	}
}

static int fill_board_info(struct device *dev, struct sensor_devinfo *info)
{
	u32 type, index, sources;
	void *smem, *buf, *vec;
	size_t size;
	int count = 0;
	int ret;

	ret = qcom_smem_alloc(QCOM_SMEM_HOST_ANY, SMEM_SENSOR, INFO_SIZE(3));
	if (ret == -EPROBE_DEFER)
		return ret;
	if (ret && ret != -EEXIST)
		return dev_err_probe(dev, ret, "cannot allocate the SMEM item\n");

	smem = qcom_smem_get(QCOM_SMEM_HOST_ANY, SMEM_SENSOR, &size);
	if (IS_ERR(smem))
		return dev_err_probe(dev, PTR_ERR(smem), "no SMEM item\n");

	if (size == INFO_SIZE(3))
		sources = 3;
	else if (size == INFO_SIZE(2))
		sources = 2;
	else
		return dev_err_probe(dev, -EMSGSIZE, "unknown SMEM layout, %zu bytes\n", size);

	buf = devm_kzalloc(dev, size, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	for_each_child_of_node_scoped(dev->of_node, np) {
		if (of_property_read_u32(np, "sensor-type", &type))
			continue;

		if (of_property_read_bool(np, "is-virtual-sensor")) {
			struct sensor_algo *algo;

			if (type >= ALGOS_NUM)
				continue;
			algo = buf + sizeof(s32) + SENSORS_NUM * VECTOR_SIZE(sources);
			algo[type].id = type;
			parse_algo(np, &algo[type]);
			continue;
		}

		if (type >= SENSORS_NUM ||
		    of_property_read_u32(np, "sensor-index", &index) || index >= sources)
			continue;

		vec = buf + sizeof(s32) + type * VECTOR_SIZE(sources);
		*(s32 *)vec = type;
		parse_hw(info, np, (struct sensor_hw *)(vec + sizeof(s32)) + index);
		if (type == SENSOR_LIGHT && !index)
			info->als_type = ((struct sensor_hw *)(vec + sizeof(s32)))->feature[0];
		count++;
	}

	memcpy(smem, buf, size);
	/* The DSP is started by a write to a register after this point. */
	wmb();
	dev_info(dev, "%d sensors listed for the DSP, %zu bytes\n", count, size);
	return 0;
}

/* Calibration values that the sensor HAL restores from persist. */
static int devinfo_int_show(struct seq_file *m, void *unused)
{
	seq_printf(m, "%d", *(s32 *)m->private);
	return 0;
}

static int devinfo_int_open(struct inode *inode, struct file *file)
{
	return single_open(file, devinfo_int_show, pde_data(inode));
}

static ssize_t devinfo_int_write(struct file *file, const char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	s32 *val = pde_data(file_inode(file));
	char buf[32] = {};
	s32 tmp;

	if (copy_from_user(buf, ubuf, min(count, sizeof(buf) - 1)))
		return -EFAULT;
	if (sscanf(buf, "%d", &tmp) != 1)
		return -EINVAL;
	WRITE_ONCE(*val, tmp);
	return count;
}

static const struct proc_ops devinfo_int_ops = {
	.proc_open	= devinfo_int_open,
	.proc_read	= seq_read,
	.proc_write	= devinfo_int_write,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

static int dev_coef_show(struct seq_file *m, void *unused)
{
	s32 *c = m->private;

	seq_printf(m, "%d %d %d %d", c[0], c[1], c[2], c[3]);
	return 0;
}

static int dev_coef_open(struct inode *inode, struct file *file)
{
	return single_open(file, dev_coef_show, pde_data(inode));
}

static ssize_t dev_coef_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	s32 *c = pde_data(file_inode(file));
	char buf[64] = {};
	s32 v[4];

	if (copy_from_user(buf, ubuf, min(count, sizeof(buf) - 1)))
		return -EFAULT;
	if (sscanf(buf, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) != 4)
		return -EINVAL;
	memcpy(c, v, sizeof(v));
	return count;
}

static const struct proc_ops dev_coef_ops = {
	.proc_open	= dev_coef_open,
	.proc_read	= seq_read,
	.proc_write	= dev_coef_write,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

static void create_proc_files(struct sensor_devinfo *info)
{
	struct proc_dir_entry *dir;

	info->proc = proc_mkdir("sensor", NULL);
	if (!info->proc)
		return;

	dir = proc_mkdir("als_cali", info->proc);
	if (dir) {
		proc_create_data("red_max_lux", 0666, dir, &devinfo_int_ops, &info->max_lux[0]);
		proc_create_data("green_max_lux", 0666, dir, &devinfo_int_ops, &info->max_lux[1]);
		proc_create_data("blue_max_lux", 0666, dir, &devinfo_int_ops, &info->max_lux[2]);
		proc_create_data("white_max_lux", 0666, dir, &devinfo_int_ops, &info->max_lux[3]);
		proc_create_data("cali_coe", 0666, dir, &devinfo_int_ops, &info->cali_coe);
		proc_create_data("row_coe", 0666, dir, &devinfo_int_ops, &info->row_coe);
		proc_create_data("dev_coef", 0666, dir, &dev_coef_ops, info->dev_coef);
		proc_create_data("als_type", 0444, dir, &devinfo_int_ops, &info->als_type);
	}

	dir = proc_mkdir("pressure_cali", info->proc);
	if (dir)
		proc_create_data("offset", 0666, dir, &devinfo_int_ops, &info->press_offset);
}

/* 32768 Hz time base of the DSP, derived from the shared 19.2 MHz counter. */
static long sensors_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	if (cmd != DSPS_READ_SLOW_TIMER && cmd != DSPS_READ_SLOW_TIMER32)
		return -EINVAL;

	return put_user((u32)div_u64(arch_timer_read_counter() << 4, 0x249f),
			(u32 __user *)arg);
}

static const struct file_operations sensors_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = sensors_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static int sensor_devinfo_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct sensor_devinfo *info;
	int i, ret;

	info = devm_kzalloc(dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->row_coe = 1000;
	for (i = 0; i < ARRAY_SIZE(info->dev_coef); i++)
		info->dev_coef[i] = 1000;

	ret = fill_board_info(dev, info);
	if (ret)
		return ret;

	info->misc.minor = MISC_DYNAMIC_MINOR;
	info->misc.name = "sensors";
	info->misc.fops = &sensors_fops;
	ret = misc_register(&info->misc);
	if (ret)
		return ret;

	create_proc_files(info);
	platform_set_drvdata(pdev, info);
	return 0;
}

static const struct of_device_id sensor_devinfo_of_match[] = {
	{ .compatible = "oplus,sensor-devinfo" },
	{}
};

static struct platform_driver sensor_devinfo_driver = {
	.probe = sensor_devinfo_probe,
	.driver = {
		.name = "sensor_devinfo",
		.of_match_table = sensor_devinfo_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(sensor_devinfo_driver);
